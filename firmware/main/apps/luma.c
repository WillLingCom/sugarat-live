/* Luma controller. The GUI only reads a snapshot and signals intent.
 * One worker owns Wi-Fi and TLS. Only the audio task touches active I2S. */
#include "luma.h"
#include "luma_audio.h"
#include "luma_fx.h"

extern const uint8_t fx_bank[] asm("_binary_reactions_dat_start");
extern const uint8_t fx_end[] asm("_binary_reactions_dat_end");
#include "luma_setup.h"
#include "sugarat_platform.h"
#include "sugarat_wifi.h"
#include "luma_live.h"
#include "luma_caption.h"
#include "esp_partition.h"
#include "esp_sntp.h"
#include "cJSON.h"
#include <time.h>
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/event_groups.h"
#include "lwip/sockets.h"
#include "lwip/tcp.h"
#include "mbedtls/platform_util.h"
#include "nvs.h"
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

#define TAG "Luma"
#define GOT_IP BIT0
#define LOST_IP BIT1
#define PROBLEM BIT2
#define DRAINED BIT3
#define STOP_IO BIT4
enum { PRIME=6, OUTPUT_SLOTS=150, INPUT_SLOTS=25 };

static portMUX_TYPE lock=portMUX_INITIALIZER_UNLOCKED;
static luma_view_t view;
static bool initialized;
static StaticSemaphore_t caption_guard_storage;
static SemaphoreHandle_t caption_guard;
static cap_history_t *history;
static atomic_bool cancelled, muted;
static luma_mood_t pending_cue;
static uint32_t cue_at;
static luma_fx_t fx;
static void idle_effects(void *arg);

static void cancel_effects_locked(void)
{
    pending_cue=LUMA_NATURAL;
    luma_fx_reset(&fx);
}

void luma_stop_effects(void)
{
    portENTER_CRITICAL(&lock);
    cancel_effects_locked();
    portEXIT_CRITICAL(&lock);
}

void luma_cue(luma_mood_t mood)
{
    if (sugarat_board_audio_get_volume()<=0 || mood==LUMA_NATURAL) return;
    uint32_t now=(uint32_t)(esp_timer_get_time()/1000);
    bool start=false;
    portENTER_CRITICAL(&lock);
    bool listening=view.active && (view.state==LUMA_LISTEN || view.state==LUMA_MUTED);
    if ((!view.active || listening) && luma_fx_push(&fx,mood,now)) {
        if (!view.active && !fx.idle_worker) {
            fx.idle_worker=true;
            start=true;
        }
        if (listening && view.state==LUMA_LISTEN && !atomic_load(&muted)) {
            pending_cue=mood;
            cue_at=now;
        }
    }
    portEXIT_CRITICAL(&lock);
    if (start && xTaskCreate(idle_effects,"luma-fx",4096,NULL,5,NULL)!=pdPASS) {
        portENTER_CRITICAL(&lock);
        fx.idle_worker=false;
        cancel_effects_locked();
        portEXIT_CRITICAL(&lock);
        ESP_LOGW(TAG,"reaction task unavailable");
    }
}
static EventGroupHandle_t events;
static luma_key_t current;
static atomic_bool forget_ram;
static int64_t now_ms(void) { return esp_timer_get_time()/1000; }

/* The network task owns the transcript. No audio or view spin lock is held
 * while processing text. The UI only copies the currently visible rows. */
void luma_caption_publish(unsigned who,const char *delta,uint32_t start,uint32_t end)
{
    xSemaphoreTake(caption_guard,portMAX_DELAY);
    if (history && !luma_cancelled()) cap_append(history,who,delta,start,end);
    xSemaphoreGive(caption_guard);
}

bool luma_caption_read(cap_window_t *win,int delta,bool latest)
{
    if (!xSemaphoreTake(caption_guard,(delta || latest) ? portMAX_DELAY : 0)) return false;
    bool changed=cap_snapshot(history,win,delta,latest);
    xSemaphoreGive(caption_guard);
    return changed;
}

static void set_history(cap_history_t *next)
{
    xSemaphoreTake(caption_guard,portMAX_DELAY);
    cap_history_t *old=history;
    history=next;
    xSemaphoreGive(caption_guard);
    if (old) {
        mbedtls_platform_zeroize(old,sizeof(*old));
        free(old);
    }
}

luma_view_t luma_view(void)
{
    portENTER_CRITICAL(&lock);
    luma_view_t v=view;
    portEXIT_CRITICAL(&lock);
    return v;
}

void luma_note_ws_close(unsigned code)
{
    portENTER_CRITICAL(&lock);
    view.ws_close_code=(uint16_t)code;
    portEXIT_CRITICAL(&lock);
    ESP_LOGI(TAG,"WS close code=%u",code);
}

bool luma_cancelled(void) { return atomic_load(&cancelled); }

static void state(luma_state_t s)
{
    portENTER_CRITICAL(&lock);
    if (!atomic_load(&cancelled)) {
        view.state=s;
        if (s!=LUMA_SPEAK) view.playing=false;
        if (s==LUMA_SPEAK || s==LUMA_MUTED) view.level=0;
    }
    portEXIT_CRITICAL(&lock);
}

void luma_show_portal(const char *url,const char *fingerprint)
{
    portENTER_CRITICAL(&lock);
    if (!atomic_load(&cancelled)) {
        strlcpy(view.url,url,sizeof(view.url));
        strlcpy(view.fingerprint,fingerprint,sizeof(view.fingerprint));
        view.state=LUMA_PORTAL;
    }
    portEXIT_CRITICAL(&lock);
}

void luma_cancel(void)
{
    portENTER_CRITICAL(&lock);
    cancel_effects_locked();
    if (view.active) {
        atomic_store(&cancelled,true);
        view.state=LUMA_STOPPING;
    }
    portEXIT_CRITICAL(&lock);
}

bool luma_mic_muted(void) { return atomic_load(&muted); }

void luma_mute(void)
{
    atomic_store(&muted,!atomic_load(&muted));
}

static bool key_nvs(luma_key_t *entry,bool save)
{
    nvs_handle_t h;
    if (nvs_open("luma_voice",save?NVS_READWRITE:NVS_READONLY,&h)!=ESP_OK) return false;
    bool ok;
    if (save) {
        ok=nvs_set_str(h,"live-key",entry->key)==ESP_OK && nvs_commit(h)==ESP_OK;
    } else {
        size_t n=sizeof(entry->key);
        ok=nvs_get_str(h,"live-key",entry->key,&n)==ESP_OK && n>1 && n<=sizeof(entry->key) &&
           luma_valid_key(entry->key,n-1);
        if (!ok) mbedtls_platform_zeroize(entry,sizeof(*entry));
    }
    nvs_close(h);
    return ok;
}

static void *json_alloc(size_t bytes)
{
    return heap_caps_malloc(bytes,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
}

void luma_init(void)
{
    if (!initialized) {
        caption_guard=xSemaphoreCreateMutexStatic(&caption_guard_storage);
        initialized=true;
        sugarat_nvs_ensure();
        cJSON_Hooks hooks={.malloc_fn=json_alloc,.free_fn=free};
        cJSON_InitHooks(&hooks);
        esp_log_level_set("wifi",ESP_LOG_ERROR);
    }
    if (luma_view().active) return;
    if (!current.key[0]) key_nvs(&current,false);
    view.paired=current.key[0]!=0;
    /* Pairing starts only from API setup or a power press with no key. */
}

void luma_leave(void)
{
    luma_cancel();
    portENTER_CRITICAL(&lock);
    atomic_store(&forget_ram,true);
    if (!view.active) {
        mbedtls_platform_zeroize(&current,sizeof(current));
        view.paired=false;
    }
    portEXIT_CRITICAL(&lock);
}

static void network_changed(sugarat_wifi_t *wifi,const sugarat_wifi_event_t *e,void *arg)
{
    if (e->id==SUGARAT_WIFI_EVENT_CONNECTED || e->id==SUGARAT_WIFI_EVENT_STORAGE_FAILED) {
        xEventGroupClearBits(events,LOST_IP);
        xEventGroupSetBits(events,GOT_IP);
    } else if (e->id==SUGARAT_WIFI_EVENT_DISCONNECTED) {
        xEventGroupClearBits(events,GOT_IP);
        xEventGroupSetBits(events,LOST_IP);
    }
}

static bool join(sugarat_wifi_t **wifi,char ip[16])
{
    state(LUMA_WIFI);
    /* Use only the kit's public API. With neither shared store available
     * there is no reason to power the radio or start a setup hotspot. */
    sugarat_wifi_credentials_t known={0};
    bool saved=sugarat_wifi_shared_get(&known)==ESP_OK;
    mbedtls_platform_zeroize(&known,sizeof(known));
    if (!saved && !esp_partition_find_first(ESP_PARTITION_TYPE_DATA,
                         ESP_PARTITION_SUBTYPE_DATA_NVS,"sc_config")) return false;
    sugarat_wifi_config_t cfg=sugarat_wifi_default_config();
    cfg.on_event=network_changed;
    cfg.connect_seconds=10;
    cfg.reconnect_attempts=1;
    if (luma_cancelled() || sugarat_wifi_create(&cfg,wifi)!=ESP_OK) return false;
    int64_t until=now_ms()+65000;
    while (!luma_cancelled() && now_ms()<until) {
        sugarat_wifi_snapshot_t snapshot={0};
        sugarat_wifi_snapshot(*wifi,&snapshot);
        if (snapshot.phase==SW_CONNECTED && snapshot.ip[0] &&
            (xEventGroupGetBits(events)&GOT_IP)) {
            strlcpy(ip,snapshot.ip,16);
            return true;
        }
        if (!snapshot.restoring && (snapshot.phase==SW_FAILED ||
            (snapshot.phase==SW_IDLE && snapshot.generation))) break;
        vTaskDelay(pdMS_TO_TICKS(100));
    }
    return false;
}

static bool sync_clock(void)
{
    if (time(NULL)>1735689600) return true;
    state(LUMA_CLOCK);
    esp_sntp_setoperatingmode(SNTP_OPMODE_POLL);
    const char *sources[]={"time.cloudflare.com","pool.ntp.org"};
    for (unsigned i=0;i<2 && !luma_cancelled();i++) {
        esp_sntp_setservername(0,sources[i]);
        esp_sntp_init();
        int64_t deadline=now_ms()+6000;
        while (!luma_cancelled() && now_ms()<deadline && time(NULL)<=1735689600)
            vTaskDelay(pdMS_TO_TICKS(100));
        esp_sntp_stop();
        if (time(NULL)>1735689600) return true;
    }
    return false;
}

/* One packet is exactly 20 ms of PCM16LE. A bounded playout reserve
 * tolerates Wi-Fi jitter. Capture and playback alternate to avoid feedback. */
static QueueHandle_t incoming, outgoing;
static StaticQueue_t in_ctrl,out_ctrl;

static void meter(const frame_t *f, luma_state_t s)
{
    unsigned sum=0;
    for (int i=0;i<SAMPLES;i++) sum+=abs(f->pcm[i]);
    unsigned level=sum/(SAMPLES*260U);
    portENTER_CRITICAL(&lock);
    if (!atomic_load(&cancelled)) {
        view.state=s;
        view.level=level>9?9:level;
        view.playing=(s==LUMA_SPEAK);
    }
    portEXIT_CRITICAL(&lock);
}

static bool stopping(void)
{
    return luma_cancelled() || (xEventGroupGetBits(events)&(STOP_IO|LOST_IP));
}

/* In standby a temporary task owns I2S. Once a call starts, only sound()
 * may play effects. A real reply always takes precedence over an effect. */
static bool fx_allowed(luma_fx_request_t request,bool in_call)
{
    portENTER_CRITICAL(&lock);
    bool current_request=fx.generation==request.generation && view.active==in_call;
    portEXIT_CRITICAL(&lock);
    if (!current_request || sugarat_board_audio_get_volume()<=0) return false;
    return !in_call || (!stopping() && !uxQueueMessagesWaiting(incoming));
}

static void play_effect(luma_fx_request_t request,bool in_call)
{
    luma_clip_t clip=luma_clip(fx_bank,(uintptr_t)fx_end-(uintptr_t)fx_bank,request.mood);
    if (!clip.left || !fx_allowed(request,in_call)) return;
    int16_t pcm[240];
    esp_err_t err=luma_audio_play_start();
    if (err==ESP_OK) {
        while (clip.left && fx_allowed(request,in_call)) {
            size_t n=luma_clip_read(&clip,pcm,240);
            err=luma_audio_write(pcm,n);
            if (err!=ESP_OK) break;
        }
        if (err==ESP_OK && !clip.left && fx_allowed(request,in_call)) {
            luma_audio_play_stop();
            ESP_LOGI(TAG,"reaction audio submitted %d",(int)request.mood);
        } else luma_audio_play_abort();
    }
    if (err!=ESP_OK) ESP_LOGW(TAG,"reaction audio unavailable 0x%x",(unsigned)err);
}

static void idle_effects(void *arg)
{
    (void)arg;
    for (;;) {
        portENTER_CRITICAL(&lock);
        luma_fx_request_t request={0};
        if (!view.active) request=luma_fx_pop(&fx,(uint32_t)now_ms());
        if (!request.mood) fx.idle_worker=false;
        portEXIT_CRITICAL(&lock);
        if (!request.mood) break;
        play_effect(request,false);
    }
    vTaskDelete(NULL);
}

static bool idle_busy(void)
{
    portENTER_CRITICAL(&lock);
    bool busy=fx.idle_worker;
    portEXIT_CRITICAL(&lock);
    return busy;
}

static bool recent_speech(const frame_t *frame)
{
    uint64_t energy=0;
    for (int i=0;i<SAMPLES;i++) {
        int sample=frame->pcm[i];
        energy+=(uint32_t)(sample*sample);
    }
    return energy>=250ULL*250*SAMPLES;
}

static bool call_effect(bool *recording,int64_t quiet_since)
{
    portENTER_CRITICAL(&lock);
    luma_fx_request_t request=luma_fx_pop(&fx,(uint32_t)now_ms());
    portEXIT_CRITICAL(&lock);
    if (!request.mood || !fx_allowed(request,true)) return false;
    if (!atomic_load(&muted) && now_ms()-quiet_since<220) return false;
    /* Stop capture before enabling the amplifier. The network worker
     * continues sending silence during playback, without recording Luma. */
    if (*recording) {
        luma_audio_record_stop();
        *recording=false;
    }
    xQueueReset(outgoing);
    play_effect(request,true);
    return true;
}

/* Written only by the audio worker. Inspect after DRAINED, never in the ISR.
 * Keep the error stage even when a concurrent playback enqueue times out. */
static struct {
    luma_state_t stage;
    esp_err_t error;
    unsigned dropped;
} audio_stats;

static void sound(void *arg)
{
    /* One spare frame in the PSRAM queue allocation, not on the task stack. */
    frame_t *discard=arg;
    bool recording=false;
    int64_t quiet_since=now_ms()-220;
    frame_t frame;
    esp_err_t err=ESP_OK;
    luma_state_t stage=LUMA_ENDED;
    while (!stopping()) {
        if (uxQueueMessagesWaiting(incoming)) {
            luma_stop_effects();
            luma_audio_record_stop();
            recording=false;
            state(LUMA_SPEAK);
            /* Do not upload an old turn when the speaker goes quiet. */
            xQueueReset(outgoing);
            int64_t deadline=now_ms()+120;
            while (uxQueueMessagesWaiting(incoming)<PRIME && now_ms()<deadline && !stopping())
                vTaskDelay(1);
            if (stopping()) break;
            stage=LUMA_SPK_START;
            err=luma_audio_play_start();
            if (err!=ESP_OK) break;
            stage=LUMA_SPK_WRITE;
            while (!stopping() && xQueueReceive(incoming,&frame,pdMS_TO_TICKS(100))) {
                if (stopping()) break;
                meter(&frame,LUMA_SPEAK);
                err=luma_audio_write(frame.pcm,SAMPLES);
                if (err!=ESP_OK) break;
            }
            if (err!=ESP_OK) break;
            luma_audio_play_stop();
        } else if (atomic_load(&muted)) {
            if (recording) {
                luma_audio_record_stop();
                recording=false;
                xQueueReset(outgoing);
            }
            state(LUMA_MUTED);
            if (call_effect(&recording,quiet_since)) continue;
            vTaskDelay(pdMS_TO_TICKS(20));
        } else {
            if (!recording) {
                stage=LUMA_MIC_START;
                err=luma_audio_record_start();
                if (err!=ESP_OK) break;
                recording=true;
                state(LUMA_LISTEN);
            }
            stage=LUMA_MIC_READ;
            err=luma_audio_read(frame.pcm,SAMPLES);
            if (err!=ESP_OK) break;
            if (atomic_load(&muted) || stopping() || uxQueueMessagesWaiting(incoming)) continue;
            if (recent_speech(&frame)) quiet_since=now_ms();
            if (call_effect(&recording,quiet_since)) continue;
            meter(&frame,LUMA_LISTEN);
            if (!xQueueSend(outgoing,&frame,0)) {
                /* A slow TLS send must not terminate the call. Only this task
                 * produces mic audio. Evict stale audio, never wait on I2S. */
                if (xQueueReceive(outgoing,discard,0)) audio_stats.dropped++;
                if (!xQueueSend(outgoing,&frame,0)) audio_stats.dropped++;
            }
        }
    }
    if (err!=ESP_OK && !stopping()) {
        audio_stats.stage=stage;
        audio_stats.error=err;
        xEventGroupSetBits(events,PROBLEM);
    }
    luma_audio_record_stop();
    luma_audio_play_stop();
    mbedtls_platform_zeroize(&frame,sizeof(frame));
    xEventGroupSetBits(events,DRAINED);
    vTaskDelete(NULL);
}

bool luma_play_frame(const frame_t *frame)
{
    /* Let the speaker drain a frame on a brief burst. Don't wait indefinitely
     * on a failed audio task or a cancelled session. */
    if (stopping() || (xEventGroupGetBits(events)&PROBLEM)) return false;
    return xQueueSend(incoming,frame,pdMS_TO_TICKS(60))==pdTRUE;
}

static luma_state_t stream(luma_live_t *live)
{
    /* luma_begin has invalidated the idle request and blocked new ones.
     * Wait off the UI thread for a pending DMA write and channel release. */
    while (idle_busy() && !luma_cancelled()) vTaskDelay(1);
    if (luma_cancelled()) return LUMA_ENDED;
    const size_t bytes=sizeof(frame_t)*(INPUT_SLOTS+OUTPUT_SLOTS+1);
    uint8_t *storage=heap_caps_malloc(bytes,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    if (!storage) return LUMA_AUDIO_MEMORY;
    memset(&audio_stats,0,sizeof(audio_stats));
    incoming=xQueueCreateStatic(OUTPUT_SLOTS,sizeof(frame_t),storage,&in_ctrl);
    outgoing=xQueueCreateStatic(INPUT_SLOTS,sizeof(frame_t),storage+OUTPUT_SLOTS*sizeof(frame_t),&out_ctrl);
    luma_state_t result=LUMA_AUDIO_MEMORY;
    if (!incoming || !outgoing) goto cleanup;
    result=LUMA_AUDIO_TASK;
    if (xTaskCreate(sound,"luma-audio",4608,storage+bytes-sizeof(frame_t),6,NULL)!=pdPASS) goto cleanup;
    /* Transcript RAM is optional. Preserve voice if PSRAM is tight. */
    set_history(heap_caps_calloc(1,sizeof(cap_history_t),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));
    int64_t next=now_ms()+20,until=next+300000;
    frame_t frame;
    result=LUMA_ENDED;
    while (!luma_cancelled() && now_ms()<until && !luma_live_silent(live)) {
        EventBits_t flags=xEventGroupGetBits(events);
        if (flags&PROBLEM) break; /* collect exact cause after DRAINED */
        if (flags&LOST_IP) { result=LUMA_WIFI_ERROR; break; }
        int64_t now=now_ms();
        luma_view_t snapshot=luma_view();
        luma_pose_t pose=luma_live_pose(live,(uint32_t)now,snapshot.playing,atomic_load(&muted));
        portENTER_CRITICAL(&lock);
        if (snapshot.playing==view.playing && !atomic_load(&cancelled)) view.pose=pose;
        luma_mood_t cue=pending_cue;
        uint32_t age=(uint32_t)now-cue_at;
        pending_cue=LUMA_NATURAL;
        portEXIT_CRITICAL(&lock);
        if (cue && age<=450 && !atomic_load(&muted) && !luma_cancelled() &&
            !uxQueueMessagesWaiting(incoming) && luma_view().state==LUMA_LISTEN &&
            sugarat_board_audio_get_volume()>0 && !luma_live_react(live,cue)) {
            result=luma_live_failure(live);
            break;
        }
        if (now>=next) {
            bool mic=xQueueReceive(outgoing,&frame,0) && !atomic_load(&muted) &&
                     !uxQueueMessagesWaiting(incoming) && luma_view().state==LUMA_LISTEN;
            if (luma_cancelled()) break;
            if (!luma_live_input(live,mic?&frame:NULL)) { result=luma_live_failure(live); break; }
            /* A send can span many sample periods. Do not schedule a burst
             * from a timestamp taken before the blocked TLS call. */
            int64_t sent_at=now_ms();
            next+=20;
            if (next<sent_at-100) next=sent_at+20;
        }
        int wait=(int)(next-now_ms());
        luma_state_t event=luma_live_receive(live,wait>0?wait:0);
        if (event!=LUMA_CLOUD) { result=event; break; }
    }
    xEventGroupSetBits(events,STOP_IO);
    set_history(NULL);
    xEventGroupWaitBits(events,DRAINED,pdFALSE,pdTRUE,portMAX_DELAY);
    if (audio_stats.error!=ESP_OK) {
        result=audio_stats.error==ESP_ERR_NO_MEM ? LUMA_AUDIO_MEMORY : audio_stats.stage;
        ESP_LOGW(TAG,"audio stage=%d err=0x%x",audio_stats.stage,(unsigned)audio_stats.error);
    } else if (result==LUMA_PLAYBACK_STALL && (xEventGroupGetBits(events)&LOST_IP)) {
        result=LUMA_WIFI_ERROR;
    }
    if (audio_stats.dropped) ESP_LOGW(TAG,"mic dropped=%u",audio_stats.dropped);
    mbedtls_platform_zeroize(&frame,sizeof(frame));
cleanup:
    if (incoming) vQueueDelete(incoming);
    if (outgoing) vQueueDelete(outgoing);
    incoming=outgoing=NULL;
    mbedtls_platform_zeroize(storage,bytes);
    free(storage);
    return result;
}

static void finish(luma_state_t s)
{
    portENTER_CRITICAL(&lock);
    if (atomic_load(&forget_ram)) mbedtls_platform_zeroize(&current,sizeof(current));
    view.state=atomic_load(&cancelled) && s!=LUMA_STORAGE_ERROR?LUMA_IDLE:s;
    view.paired=current.key[0]!=0;
    cancel_effects_locked();
    view.active=false;
    view.playing=false;
    view.pose=(luma_pose_t){0};
    view.level=0;
    memset(view.url,0,sizeof(view.url));
    memset(view.fingerprint,0,sizeof(view.fingerprint));
    portEXIT_CRITICAL(&lock);
    ESP_LOGI(TAG,"standby, result=%d",s);
}

static void controller(void *arg)
{
    bool setup=(uintptr_t)arg!=0;
    sugarat_wifi_t *wifi=NULL;
    luma_live_t *live=NULL;
    char ip[16]={0};
    luma_state_t result=LUMA_WIFI_ERROR;
    if (!events) events=xEventGroupCreate();
    if (!events) goto done;
    xEventGroupClearBits(events,GOT_IP|LOST_IP|PROBLEM|DRAINED|STOP_IO);
    if (!join(&wifi,ip) || luma_cancelled()) goto done;
    if (setup) {
        state(LUMA_STARTING);
        luma_key_t candidate={0};
        result=luma_setup(ip,&candidate);
        if (result==LUMA_PENDING && !luma_cancelled()) {
            mbedtls_platform_zeroize(&current,sizeof(current));
            current=candidate;
        }
        mbedtls_platform_zeroize(&candidate,sizeof(candidate));
        goto done;
    }
    if (!sync_clock()) { result=LUMA_CLOCK_ERROR; goto done; }
    if (luma_cancelled()) goto done;
    state(LUMA_CLOUD);
    esp_wifi_set_ps(WIFI_PS_NONE);
    result=luma_live_open(current.key,&live);
    if (live && !luma_cancelled()) {
        /* Only a verified session can replace a previously saved key. */
        bool save_error=current.remember && !key_nvs(&current,true);
        if (!save_error) current.remember=false;
        result=stream(live);
        if (save_error && (result==LUMA_ENDED || luma_cancelled())) result=LUMA_STORAGE_ERROR;
    }
done:
    /* Retain the pending key for retry on transport, access and quota errors.
     * Never remove a previously saved key on a failed connection. */
    if (result==LUMA_KEY_ERROR && !luma_cancelled())
        mbedtls_platform_zeroize(&current,sizeof(current));
    if ((result==LUMA_CONNECT_ERROR || result==LUMA_DNS_ERROR ||
         result==LUMA_STREAM_ERROR || result==LUMA_SESSION_CLOSED ||
         result==LUMA_SEND_TIMEOUT || result==LUMA_SEND_FAILED ||
         result==LUMA_READ_FAILED || result==LUMA_LINK_CLOSED ||
         result==LUMA_CONNECT_TIMEOUT || result==LUMA_SESSION_TIMEOUT) &&
        events && (xEventGroupGetBits(events)&LOST_IP)) result=LUMA_WIFI_ERROR;
    if (live) state(LUMA_STOPPING);
    luma_live_close(live);
    if (wifi) sugarat_wifi_destroy(wifi);
    finish(result);
    vTaskDelete(NULL);
}

void luma_begin(bool setup)
{
    if (luma_view().active) return;
    atomic_store(&cancelled,false);
    atomic_store(&forget_ram,false);
    atomic_store(&muted,false);
    portENTER_CRITICAL(&lock);
    cancel_effects_locked();
    view.ws_close_code=0;
    view.active=true;
    view.state=LUMA_WIFI;
    portEXIT_CRITICAL(&lock);
    ESP_LOGI(TAG,"%s requested",setup?"key setup":"call");
    if (xTaskCreate(controller,"luma-link",14336,(void*)(uintptr_t)setup,5,NULL)!=pdPASS)
        finish(LUMA_SETUP_ERROR);
}
