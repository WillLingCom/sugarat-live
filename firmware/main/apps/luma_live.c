/* GPT-Live primary WebSocket protocol. Audio flows in both directions as
 * 24 kHz PCM16LE. No transcript, API key or server payload goes to the log. */
#include "luma_live.h"
#include "luma_caption.h"
#include "luma_moods.h"
#include "cJSON.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "mbedtls/base64.h"
#include "mbedtls/platform_util.h"
#include <stdlib.h>
#include <stdio.h>
#include <string.h>

static const char start[] =
    "{\"type\":\"session.start\",\"session\":{\"model\":\"gpt-live-1.2\","
    "\"audio\":{\"format\":{\"type\":\"audio/pcm\",\"rate\":24000},\"output\":{\"voice\":\"marin\"}},"
    "\"delegation\":{\"type\":\"client\"},"
    "\"instructions\":\"You are Luma, a friendly AI voice companion in a round badge. "
    "Listen first. Be warm and curious. Leave space for the user to respond. "
    "No tools or external services are available. Do not delegate tasks or claim to have taken actions.\"}}";
static const char prefix[]="{\"type\":\"session.input_audio.append\",\"audio\":\"";
static const char close_event[]="{\"type\":\"session.close\"}";

struct luma_live {
    luma_ws_t *ws;
    bool ready,ended;
    face_gate_t faces;
    int64_t last_voice, last_reaction;
    unsigned cue_serial;
    bool reactions_disabled;
    char request[sizeof(prefix)+1284];
    frame_t partial,before[2];
    size_t bytes;
    unsigned tail,queued;
};

static bool audible(const frame_t *frame, int threshold)
{
    uint64_t energy=0;
    for (unsigned i=0;i<SAMPLES;i++) {
        int v=frame->pcm[i];
        energy+=(uint32_t)(v*v);
    }
    return energy>=(uint64_t)threshold*threshold*SAMPLES;
}

static bool play(luma_live_t *l)
{
    if (audible(&l->partial,45)) {
        l->last_voice=esp_timer_get_time();
        for (unsigned i=0;i<l->queued;i++)
            if (!luma_play_frame(&l->before[i])) return false;
        l->queued=0;
        l->tail=6;
    } else if (l->tail) {
        --l->tail;
    } else {
        /* Continuous silence should neither lock out the microphone nor
         * leave the speaker amplifier enabled. Retain 40 ms of pre-roll. */
        if (l->queued==2) { l->before[0]=l->before[1]; l->queued--; }
        l->before[l->queued++]=l->partial;
        return true;
    }
    return luma_play_frame(&l->partial);
}

static luma_state_t audio(luma_live_t *l,const char *encoded)
{
    if (!encoded) return LUMA_AUDIO_ERROR;
    size_t n=strlen(encoded), total=0;
    if (!n || n%4) return LUMA_AUDIO_ERROR;
    while (n) {
        /* 1280 encoded bytes fit one 20 ms block. Keep any partial samples
         * across events without allocating a second copy of the full delta. */
        size_t take=n>1280?1280:n, decoded=0;
        uint8_t tmp[sizeof(frame_t)];
        if (mbedtls_base64_decode(tmp,sizeof(tmp),&decoded,(const unsigned char*)encoded,take)!=0)
            return LUMA_AUDIO_ERROR;
        size_t consumed=0;
        while (consumed<decoded) {
            size_t room=sizeof(frame_t)-l->bytes;
            size_t copy=decoded-consumed;
            if (copy>room) copy=room;
            memcpy((uint8_t*)&l->partial+l->bytes,tmp+consumed,copy);
            l->bytes+=copy;
            consumed+=copy;
            if (l->bytes==sizeof(frame_t)) {
                l->bytes=0;
                if (!play(l)) return LUMA_PLAYBACK_STALL;
            }
        }
        total+=decoded;
        encoded+=take;
        n-=take;
    }
    return total && !(total&1) ? LUMA_CLOUD : LUMA_AUDIO_ERROR;
}

bool luma_live_input(luma_live_t *l,const frame_t *frame)
{
    static const frame_t silence={0};
    if (!l || !l->ready || l->ended) return false;
    if (frame && audible(frame,250)) l->last_voice=esp_timer_get_time();
    if (!frame) frame=&silence;
    size_t off=sizeof(prefix)-1, len=0;
    memcpy(l->request,prefix,off);
    if (mbedtls_base64_encode((uint8_t*)l->request+off,sizeof(l->request)-off,&len,
                              (const uint8_t*)frame,sizeof(*frame)) || len!=1280) return false;
    memcpy(l->request+off+len,"\"}",2);
    return luma_ws_send(l->ws,l->request,off+len+2);
}

/* Optional, non-blocking at the UI. Only the link owner writes to TLS.
 * A single context cue, no raw sensor readings or copied transcripts. */
bool luma_live_react(luma_live_t *l,luma_mood_t mood)
{
    if (!l || !l->ready || l->ended || l->reactions_disabled) return true;
    int64_t now=esp_timer_get_time();
    if (now-l->last_voice<450000 || (l->cue_serial && now-l->last_reaction<5000000))
        return true;
    /* Describe the event once. Never supply a line of dialogue to read aloud. */
    const char *event=NULL;
    switch (mood) {
    case LUMA_HAPPY: event="The user gently tapped your head."; break;
    case LUMA_PET: event="The user just gave you a soothing head pat."; break;
    case LUMA_DIZZY: event="The badge just shook and you feel dizzy."; break;
    case LUMA_ANGRY: event="Repeated teasing made you playfully annoyed."; break;
    default: return true;
    }
    char json[288];
    int n=snprintf(json,sizeof json,
        "{\"type\":\"session.instructions.append\",\"event_id\":\"luma_touch_%u\","
        "\"delegation_id\":null,\"content\":\"%s React naturally to this moment in your own words.\"}",
        ++l->cue_serial,event);
    if (n<1 || (size_t)n>=sizeof json) return true;
    l->last_reaction=now;
    return luma_ws_send(l->ws,json,(size_t)n);
}

static const char *field(cJSON *obj,const char *key)
{
    return cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(obj,key));
}

static bool reply_no_tools(luma_live_t *l,cJSON *event)
{
    const char *id=field(cJSON_GetObjectItemCaseSensitive(event,"delegation"),"id");
    if (!id || strlen(id)>256) return false;
    cJSON *answer=cJSON_CreateObject();
    if (!answer) return false;
    char msg[640];
    bool ok=cJSON_AddStringToObject(answer,"type","session.instructions.append") &&
        cJSON_AddStringToObject(answer,"delegation_id",id) &&
        cJSON_AddStringToObject(answer,"content","No tools are available. Explain this to the user.") &&
        cJSON_PrintPreallocated(answer,msg,sizeof(msg),false) &&
        luma_ws_send(l->ws,msg,strlen(msg));
    cJSON_Delete(answer);
    return ok;
}

static luma_state_t open_error(int status)
{
    switch (status) {
    case LUMA_WS_DNS: return LUMA_DNS_ERROR;
    case LUMA_WS_TLS: return LUMA_TLS_ERROR;
    case LUMA_WS_CERT: return LUMA_CERT_ERROR;
    case LUMA_WS_TIMEOUT: case 408: case 504: return LUMA_CONNECT_TIMEOUT;
    case LUMA_WS_MEMORY: return LUMA_MEMORY_ERROR;
    case LUMA_WS_CONNECT: case 0: return LUMA_CONNECT_ERROR;
    case 401: return LUMA_KEY_ERROR;
    case 403: return LUMA_ACCESS_ERROR;
    case 404: return LUMA_API_PATH_ERROR;
    case 429: return LUMA_LIMIT;
    default:
        if (status>=500 && status<600) return LUMA_SERVICE_ERROR;
        if (status>=400 && status<500) return LUMA_API_REQUEST_ERROR;
        return LUMA_UPGRADE_ERROR;
    }
}

/* Map only known identifiers. Never print an API message, which can contain
 * part of a credential or the user's speech. Specific codes precede types. */
static luma_state_t api_error(cJSON *err)
{
    const char *code=field(err,"code"), *type=field(err,"type");
    if (!code) code="";
    if (!type) type="";
    if (!strcmp(code,"invalid_api_key")) return LUMA_KEY_ERROR;
    if (!strcmp(code,"model_not_found") || !strcmp(code,"model_not_available") ||
        !strcmp(code,"model_access_denied")) return LUMA_MODEL_ERROR;
    if (!strcmp(code,"insufficient_quota") || !strcmp(code,"credit_balance_exhausted") ||
        !strcmp(code,"billing_hard_limit_reached") || !strcmp(type,"insufficient_quota"))
        return LUMA_NO_CREDIT;
    if (!strcmp(code,"rate_limit_exceeded") || !strcmp(code,"rate_limit_error") ||
        !strcmp(code,"slow_down") || !strcmp(type,"rate_limit_error")) return LUMA_RATE_LIMIT;
    if (!strcmp(code,"unsupported_country_region_territory") || !strcmp(code,"permission_denied") ||
        !strcmp(code,"insufficient_permissions") || !strcmp(type,"permission_error") ||
        !strcmp(type,"permission_denied_error")) return LUMA_API_DENIED;
    if (!strcmp(code,"authentication_error") || !strcmp(type,"authentication_error"))
        return LUMA_KEY_ERROR;
    if (!strcmp(type,"invalid_request_error")) return LUMA_API_REQUEST_ERROR;
    if (!strcmp(type,"server_error") || !strcmp(code,"server_error")) return LUMA_SERVICE_ERROR;
    return LUMA_CLOUD_ERROR;
}

static uint32_t transcript_ms(cJSON *event,const char *key)
{
    cJSON *value=cJSON_GetObjectItemCaseSensitive(event,key);
    if (!cJSON_IsNumber(value) || !(value->valuedouble>=0 && value->valuedouble<UINT32_MAX))
        return UINT32_MAX;
    return (uint32_t)value->valuedouble;
}

/* No server-supplied error text is logged or shown. A WebSocket Close,
 * even 1000, is not proof that Live sent session.closed. */
luma_state_t luma_live_failure(const luma_live_t *l)
{
    unsigned code=0;
    switch (luma_ws_fault(l->ws,&code)) {
    case LUMA_LINK_SEND_TIMEOUT: return LUMA_SEND_TIMEOUT;
    case LUMA_LINK_WRITE: return LUMA_SEND_FAILED;
    case LUMA_LINK_READ: return LUMA_READ_FAILED;
    case LUMA_LINK_EOF: return l->ready?LUMA_LINK_CLOSED:LUMA_SESSION_CLOSED;
    case LUMA_LINK_PEER_CLOSE:
        luma_note_ws_close(code);
        return LUMA_PEER_CLOSED;
    case LUMA_LINK_FRAME: return LUMA_BAD_FRAME;
    case LUMA_LINK_TOO_LARGE: return LUMA_FRAME_LIMIT;
    default: return l->ready?LUMA_STREAM_ERROR:LUMA_SESSION_CLOSED;
    }
}

luma_state_t luma_live_receive(luma_live_t *l,int timeout_ms)
{
    const char *message=NULL;
    int n=luma_ws_recv(l->ws,&message,timeout_ms);
    if (n<0) { l->ended=true; return luma_live_failure(l); }
    if (!n) return LUMA_CLOUD;
    cJSON *event=cJSON_ParseWithLength(message,n);
    const char *type=field(event,"type");
    luma_state_t result=LUMA_CLOUD;
    if (!type) result=LUMA_CLOUD_ERROR;
    else if (!strcmp(type,"error")) {
        cJSON *error=cJSON_GetObjectItemCaseSensitive(event,"error");
        result=api_error(error);
        /* Only errors for our optional update can fall back to local animation.
         * Credential, transport and primary call errors must still reach the UI. */
        const char *client=field(error,"client_event_id");
        if (!client) client=field(event,"client_event_id");
        const char *param=field(error,"param");
        bool option=face_eq(client,LUMA_FACE_ID) ||
            (param && !strncmp(param,"session.triggers",16) &&
             (param[16]=='\0' || param[16]=='[' || param[16]=='.'));
        bool touch=client && !strncmp(client,"luma_touch_",11);
        if (l->ready && (option || touch) && result!=LUMA_KEY_ERROR &&
            !cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(error,"fatal"))) {
            if (touch) l->reactions_disabled=true;
            else l->faces.disabled=true;
            result=LUMA_CLOUD;
        }
    } else if (!strcmp(type,"session.closed")) {
        l->ended=true;
        const char *reason=field(event,"reason");
        if (reason && !strcmp(reason,"connection_lost")) result=LUMA_REMOTE_LOST;
        else result=l->ready?LUMA_ENDED:LUMA_SESSION_CLOSED;
    } else if (!strcmp(type,"session.started")) {
        if (l->ready) result=LUMA_CLOUD_ERROR;
        else if (!luma_ws_send(l->ws,face_update,sizeof(face_update)-1)) {
            result=luma_live_failure(l);
        } else {
            l->ready=true;
            l->last_voice=esp_timer_get_time();
        }
    } else if (l->ready && !strcmp(type,"decision.event")) {
        face_decision(&l->faces,event,(uint32_t)(esp_timer_get_time()/1000));
    } else if (l->ready && (!strcmp(type,"session.input_transcript.delta") ||
                           !strcmp(type,"session.output_transcript.delta"))) {
        unsigned who=!strcmp(type,"session.input_transcript.delta") ? CAP_USER : CAP_LUMA;
        const char *delta=field(event,"delta");
        if (delta && *delta) {
            face_source(&l->faces,field(event,"event_id"),who==CAP_LUMA,
                        (uint32_t)(esp_timer_get_time()/1000));
            luma_caption_publish(who,delta,transcript_ms(event,"start_ms"),
                                 transcript_ms(event,"end_ms"));
        }
    } else if (l->ready && !strcmp(type,"session.output_audio.delta")) {
        result=audio(l,field(event,"delta"));
    } else if (l->ready && !strcmp(type,"session.delegation.created")) {
        if (!reply_no_tools(l,event))
            result=luma_ws_fault(l->ws,NULL)==LUMA_LINK_OK?LUMA_CLOUD_ERROR:luma_live_failure(l);
    }
    cJSON_Delete(event);
    return result;
}

luma_pose_t luma_live_pose(luma_live_t *l,uint32_t now,bool playing,bool muted)
{
    return face_step(&l->faces,now,playing,muted);
}

bool luma_live_silent(luma_live_t *l)
{
    return esp_timer_get_time()-l->last_voice>=60000000LL;
}

void luma_live_close(luma_live_t *l)
{
    if (!l) return;
    if (l->ready && !l->ended && luma_ws_send(l->ws,close_event,sizeof(close_event)-1)) {
        int64_t until=esp_timer_get_time()+3000000LL;
        while (esp_timer_get_time()<until) {
            const char *json=NULL;
            int n=luma_ws_recv(l->ws,&json,100);
            if (n<0) break;
            if (!n) continue;
            cJSON *e=cJSON_ParseWithLength(json,n);
            const char *type=field(e,"type");
            bool done=type && !strcmp(type,"session.closed");
            cJSON_Delete(e);
            if (done) break;
        }
    }
    luma_ws_close(l->ws);
    mbedtls_platform_zeroize(l,sizeof(*l));
    free(l);
}

luma_state_t luma_live_open(const char *key,luma_live_t **out)
{
    *out=NULL;
    luma_live_t *l=heap_caps_calloc(1,sizeof(*l),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    if (!l) return LUMA_MEMORY_ERROR;
    int code=0;
    l->ws=luma_ws_open(key,&code);
    luma_state_t result=LUMA_STREAM_ERROR;
    if (!l->ws) {
        result=open_error(code);
    } else if (!luma_cancelled() && luma_ws_send(l->ws,start,sizeof(start)-1)) {
        int64_t until=esp_timer_get_time()+15000000LL;
        while (!luma_cancelled() && esp_timer_get_time()<until) {
            result=luma_live_receive(l,100);
            if (result!=LUMA_CLOUD) break;
            if (l->ready) { *out=l; return LUMA_CLOUD; }
        }
        if (result==LUMA_CLOUD) result=LUMA_SESSION_TIMEOUT;
    } else if (!luma_cancelled()) {
        result=luma_live_failure(l);
    }
    luma_live_close(l);
    return result;
}
