/* Compiled by audio_worker.mjs with the firmware worker and host fakes. */
#include "luma_live.h"
#include "luma_fx.h"
#include "bank.inc"
#define portENTER_CRITICAL(x) ((void)0)
#define portEXIT_CRITICAL(x) ((void)0)
#define ESP_LOGI(...) ((void)0)
static luma_view_t view;
static int vol=60,spawned,fail_create,fx_samples,aborted,interrupt_mode;
static bool mic_open,spk_open;
static int sugarat_board_audio_get_volume(void){return vol;}
static int xTaskCreate(void (*task)(void *), const char *name,int stack,void *arg,int priority,void *out){
    if(fail_create)return 0;
    ++spawned;
    return 1;
}
#include <assert.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
typedef int esp_err_t;
typedef unsigned EventBits_t;
typedef struct {
    unsigned n,head,capacity;
    frame_t frames[180];
} StaticQueue_t,*QueueHandle_t;
enum { ESP_OK=0, ESP_ERR_TIMEOUT=1, ESP_ERR_NO_MEM=2, ESP_FAIL=-1,
       PROBLEM=4, DRAINED=8, STOP_IO=16, LOST_IP=2, pdTRUE=1, pdFALSE=0, pdPASS=1 };
#define pdMS_TO_TICKS(ms) (ms)
#define mbedtls_platform_zeroize(p,s) memset(p,0,s)
#define ESP_LOGW(...) ((void)0)
#define ESP_LOGE(...) ((void)0)
#define xEventGroupGetBits(e) flags
#define xEventGroupSetBits(e,f) (flags|=(f))
#define uxQueueMessagesWaiting(q) ((q)->n)
#define xQueueReset(q) ((q)->n=(q)->head=0)
static int flags,elapsed,captured,limit,played,io_failure,drain_after;
static atomic_bool muted;
static int mute_on_frame;
static luma_state_t current_state;
static int64_t now_ms(void){return elapsed;}
int64_t esp_timer_get_time(void){return (int64_t)elapsed*1000;}
static void vTaskDelay(int ms){elapsed+=ms;}
static void vTaskDelete(void *unused){}
static bool xQueueReceive(QueueHandle_t q,frame_t *f,int wait){
    if (!q->n) { elapsed+=wait;return false; }
    *f=q->frames[q->head];
    q->head=(q->head+1)%q->capacity;
    --q->n;
    return true;
}
static bool xQueueSend(QueueHandle_t q,const frame_t *f,int wait){
    if(q->n==q->capacity && wait){
        if(drain_after && drain_after<=wait) {
            frame_t discarded;
            xQueueReceive(q,&discarded,0);
            elapsed+=drain_after;
        } else elapsed+=wait;
    }
    if(q->n==q->capacity) return false;
    q->frames[(q->head+q->n++)%q->capacity]=*f;
    /* Signal stop only after the last sampled frame has actually been
     * queued. Cancelling during a read intentionally drops that sample. */
    if (captured>=limit) flags|=STOP_IO;
    return true;
}
static void state(luma_state_t s){current_state=s;}
static void meter(const frame_t *f,luma_state_t s){state(s);}
static int luma_audio_record_start(void){
    assert(!spk_open && !mic_open);
    mic_open=io_failure!=1;
    return mic_open?ESP_OK:ESP_ERR_NO_MEM;
}
static int luma_audio_read(int16_t *p,size_t n){
    if(io_failure==2)return ESP_ERR_TIMEOUT;
    elapsed+=20;
    for(size_t i=0;i<n;i++)p[i]=captured+1;
    ++captured;
    if(captured==mute_on_frame) muted=true;
    return ESP_OK;
}
static void luma_audio_record_stop(void){mic_open=false;}
static int luma_audio_play_start(void){
    assert(!mic_open && !spk_open);
    spk_open=io_failure!=3;
    return spk_open?ESP_OK:ESP_FAIL;
}
static int luma_audio_write(const int16_t *p,size_t n){
    assert(spk_open && !mic_open);
    if(io_failure==4)return ESP_ERR_TIMEOUT;
    if(n<=240){
        fx_samples+=(int)n;
        elapsed+=10;
        int action=interrupt_mode;
        interrupt_mode=0;
        if(action==1)vol=0;
        if(action==2)luma_stop_effects();
        if(action==3){frame_t reply={0};assert(luma_play_frame(&reply));}
        if(action==4){luma_stop_effects();view.active=true;}
        if(action==5)luma_cue(LUMA_ANGRY);
        return ESP_OK;
    }
    elapsed+=20;
    played++;
    return ESP_OK;
}
static void luma_audio_play_stop(void){spk_open=false;}
static void luma_audio_play_abort(void){aborted++;spk_open=false;}
bool luma_cancelled(void){return elapsed>=3000;}
#include "worker.inc"

enum { ESP_ERR_INVALID_SIZE=3, TIMEOUT_MS=120, mic=1, speaker=2 };
static int calls,mode;
static uint8_t buf[960];
static esp_err_t simulate_i2s(int channel,void *p,size_t n,size_t *done,int timeout){
    assert(timeout==TIMEOUT_MS && calls<2);
    assert(channel==speaker || channel==mic);
    unsigned offset=(calls && mode==1)?320:0;
    assert(p==buf+offset && n==sizeof(buf)-offset);
    calls++;
    if(mode==2)return ESP_ERR_TIMEOUT;
    if(mode==3)return ESP_FAIL;
    if(mode==4)return ESP_OK;
    if(mode==5){*done=n+1;return ESP_OK;}
    if(calls==1){
        *done=mode==1?320:0;
        return ESP_ERR_TIMEOUT;
    }
    *done=n;
    return ESP_OK;
}
#define i2s_channel_read(ch,p,n,d,t) (assert(ch==mic), simulate_i2s(ch,p,n,d,t))
#define i2s_channel_write(ch,p,n,d,t) (assert(ch==speaker), simulate_i2s(ch,p,n,d,t))
#include "transfer.inc"
static void test_transfers(void){
    const int expected[]={ESP_OK,ESP_OK,ESP_ERR_TIMEOUT,ESP_FAIL,ESP_ERR_INVALID_SIZE,ESP_ERR_INVALID_SIZE};
    for(int input=0;input<2;input++){
        for(mode=0;mode<6;mode++){
            calls=0;
            assert(transfer_block(input,buf,sizeof(buf))==expected[mode]);
            assert(calls==(mode<3?2:1));
        }
    }
    puts("PASS 12 I2S cases: transient, partial, persistent timeout and hard failures.");
}
static void reset(void) {
    assert(!mic_open && !spk_open);
    flags=elapsed=captured=played=drain_after=io_failure=0;
    spawned=fail_create=fx_samples=interrupt_mode=aborted=0;
    vol=60;
    view=(luma_view_t){0};fx=(luma_fx_t){0};
    pending_cue=LUMA_NATURAL;
    muted=false;
    limit=32;
    incoming=&in_ctrl;outgoing=&out_ctrl;
    xQueueReset(incoming);xQueueReset(outgoing);
    incoming->capacity=OUTPUT_SLOTS;outgoing->capacity=INPUT_SLOTS;
    memset(&audio_stats,0,sizeof(audio_stats));
}
static void test_fx(void){
    const luma_mood_t moods[]={LUMA_HAPPY,LUMA_PET,LUMA_DIZZY,LUMA_ANGRY};
    int length[4];
    for(int i=0;i<4;i++){
        reset();
        luma_clip_t clip=luma_clip(fx_bank,sizeof fx_bank,moods[i]);
        length[i]=(int)clip.left;
        assert(length[i]>6000 && length[i]<18000);
        assert(!luma_clip(fx_bank,10,moods[i]).left);
        int peak=0;
        while(clip.left){
            int16_t p[240];
            size_t n=luma_clip_read(&clip,p,240);
            for(size_t j=0;j<n;j++){
                int value=p[j]<0?-p[j]:p[j];
                if(value>peak)peak=value;
            }
        }
        assert(peak>10000 && peak<25000);
        luma_cue(moods[i]);luma_cue(moods[i]);
        assert(spawned==1 && idle_busy() && !pending_cue);
        idle_effects(NULL);
        assert(!idle_busy() && !aborted && !captured && fx_samples==length[i]);
    }
    reset();vol=0;luma_cue(LUMA_PET);assert(!spawned && !idle_busy());
    reset();fail_create=1;luma_cue(LUMA_DIZZY);assert(!idle_busy() && !fx.pending);
    reset();luma_cue(LUMA_DIZZY);elapsed+=301;idle_effects(NULL);assert(!fx_samples);
    for(int action=1;action<=5;action++){
        if(action==3)continue;
        reset();luma_cue(LUMA_HAPPY);interrupt_mode=action;idle_effects(NULL);
        assert(!idle_busy() && aborted==1 && fx_samples==240+(action==5?length[3]:0));
    }
    reset();luma_cue(LUMA_HAPPY);elapsed+=120;luma_cue(LUMA_HAPPY);
    elapsed+=125;luma_cue(LUMA_ANGRY);idle_effects(NULL);
    assert(spawned==1 && fx_samples==length[3]);
    reset();luma_cue(LUMA_PET);io_failure=4;idle_effects(NULL);
    assert(!idle_busy() && !spk_open && aborted==1 && !flags);
    reset();luma_fx_push(&fx,LUMA_HAPPY,UINT32_MAX-90);
    assert(luma_fx_pop(&fx,30).mood==LUMA_HAPPY);
    frame_t discard={0};
    reset();view.active=true;view.state=LUMA_SPEAK;luma_cue(LUMA_HAPPY);
    assert(!spawned && !fx.pending && !pending_cue);
    view.state=LUMA_LISTEN;luma_cue(LUMA_DIZZY);
    assert(!spawned && pending_cue==LUMA_DIZZY);
    interrupt_mode=3;
    limit=3;sound(&discard);
    assert(aborted==1 && fx_samples==240 && played==1 && captured==3 && !(flags&PROBLEM));
    reset();view.active=true;view.state=LUMA_MUTED;muted=true;
    luma_cue(LUMA_PET);assert(!pending_cue && !spawned);
    sound(&discard);assert(fx_samples==length[1] && !captured && !spk_open);
    reset();view.active=true;view.state=LUMA_LISTEN;
    luma_cue(LUMA_HAPPY);
    bool recording=false;
    assert(!call_effect(&recording,now_ms()) && !fx_samples && !fx.pending);
    memset(&discard,17,sizeof discard);assert(recent_speech(&discard));
    puts("PASS four decoded reactions, overlap, superseding taps, mute, cancel, call handoff, reply preemption, stale cues and recovery");
}
int main(void){
    test_transfers();
    test_fx();
    frame_t discard={0}, sample={0};
    reset();
    sound(&discard);
    printf("stalled uplink: %d frames captured (%d ms), %u queued, fault=%d\n",
        captured,elapsed,outgoing->n,!!(flags&PROBLEM));
    assert(!(flags&PROBLEM) && captured==32 && outgoing->n==INPUT_SLOTS);
    assert((flags&DRAINED) && audio_stats.dropped==32-INPUT_SLOTS);
    for(int i=33-INPUT_SLOTS;i<=32;i++){
        assert(xQueueReceive(outgoing,&sample,0));
        for(int j=0;j<SAMPLES;j++)assert(sample.pcm[j]==i);
    }
    reset();
    for(int i=0;i<OUTPUT_SLOTS;i++)assert(luma_play_frame(&sample));
    drain_after=10;
    assert(luma_play_frame(&sample) && elapsed==10);
    drain_after=0;
    assert(!luma_play_frame(&sample) && elapsed==70);
    flags=STOP_IO;
    assert(!luma_play_frame(&sample) && elapsed==70);
    reset();
    assert(xQueueSend(outgoing,&sample,0));
    assert(luma_play_frame(&sample));
    limit=2;
    sound(&discard);
    assert(played==1 && captured==2 && outgoing->n==2 && !(flags&PROBLEM));
    reset();
    mute_on_frame=4;
    sound(&discard);
    assert(captured==4 && outgoing->n==0 && current_state==LUMA_MUTED);
    mute_on_frame=0;
    const luma_state_t stages[]={LUMA_IDLE,LUMA_MIC_START,LUMA_MIC_READ,LUMA_SPK_START,LUMA_SPK_WRITE};
    for(int i=1;i<=4;i++){
        reset();
        io_failure=i;
        if(i>=3) assert(luma_play_frame(&sample));
        sound(&discard);
        assert(flags&PROBLEM);
        assert(flags&DRAINED);
        assert(audio_stats.stage==stages[i] && audio_stats.error!=ESP_OK);
        assert(!luma_play_frame(&sample));
    }
    puts("PASS queue saturation, fresh audio, bounded playback wait, mute, speaker transition, four I/O errors and cancellation.");
}
