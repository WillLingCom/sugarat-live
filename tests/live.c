/* Off-device checks. Only the clock, hardware allocator, audio I/O, and
 * WebSocket peer are substitutes. The session code and SDK codecs are real. */
#include "luma_live.h"
#include "luma_caption.h"
#include "mbedtls/base64.h"
#include "mbedtls/platform_util.h"
#include "cJSON.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static int64_t clock_us;
static const char *queued;
static char output[2048];
static int http_code=101,closed,played;
static bool playback_blocked;
static const char *startup;
static luma_ws_fault_t fault;
static unsigned noted_code;
static bool fail_send;
void luma_note_ws_close(unsigned code) { noted_code=code; }
luma_ws_fault_t luma_ws_fault(const luma_ws_t *ws,unsigned *code) {
    if(code) *code=fault==LUMA_LINK_PEER_CLOSE?1011:0;
    return fault;
}
static char dummy;
static cap_history_t delivered;
static int updates;
void luma_caption_publish(unsigned who,const char *delta,uint32_t start,uint32_t end) {
    assert(who<CAP_SPEAKERS);
    if (cap_append(&delivered,who,delta,start,end)) updates++;
}
int64_t esp_timer_get_time(void) { return clock_us; }
bool luma_cancelled(void) { return false; }
void mbedtls_platform_zeroize(void *buf,size_t len) {
    volatile unsigned char *p=buf;
    while (len--) *p++=0;
}
bool luma_play_frame(const frame_t *frame) {
    if (playback_blocked) return false;
    played++;
    return true;
}
luma_ws_t *luma_ws_open(const char *key, int *code) {
    *code=http_code;
    return http_code==101?(luma_ws_t*)&dummy:NULL;
}
void luma_ws_close(luma_ws_t *ws) { if (ws) closed++; }
int luma_ws_recv(luma_ws_t *ws, const char **json, int timeout_ms) {
    clock_us+=1000LL*timeout_ms;
    if (fault!=LUMA_LINK_OK) { *json=NULL; return -1; }
    *json=queued;
    queued=NULL;
    return *json?(int)strlen(*json):0;
}
static const char *field(cJSON *object, const char *key) {
    return cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(object,key));
}
bool luma_ws_send(luma_ws_t *ws,const char *json,size_t len) {
    if(fail_send)return false;
    assert(len<sizeof(output));
    memcpy(output,json,len); output[len]='\0';
    cJSON *obj=cJSON_Parse(output);
    assert(obj);
    const char *type=field(obj,"type");
    /* Inspect the actual wire messages, including optional session updates. */
    assert(!strstr(output,"\"language\"") && !strstr(output,"\"locale\""));
    assert(!strstr(output,"English") && !strstr(output,"in one or two short sentences"));
    assert(strcmp(type,"session.commentary.append"));
    if (!strcmp(type,"session.start")) {
        cJSON *session=cJSON_GetObjectItemCaseSensitive(obj,"session");
        assert(!strcmp(field(session,"model"),"gpt-live-1.2"));
        cJSON *audio=cJSON_GetObjectItemCaseSensitive(session,"audio");
        cJSON *fmt=cJSON_GetObjectItemCaseSensitive(audio,"format");
        assert(!strcmp(field(fmt,"type"),"audio/pcm"));
        assert(cJSON_GetObjectItemCaseSensitive(fmt,"rate")->valueint==24000);
        queued=startup;
    } else if (!strcmp(type,"session.update")) {
        assert(!strcmp(field(obj,"event_id"),"luma_face_1"));
        cJSON *session=cJSON_GetObjectItemCaseSensitive(obj,"session");
        cJSON *list=cJSON_GetObjectItemCaseSensitive(session,"triggers");
        assert(cJSON_GetArraySize(list)==2);
        for (int side=0;side<2;side++) {
            cJSON *tr=cJSON_GetArrayItem(list,side);
            assert(!strcmp(field(tr,"type"),"decisions"));
            assert(!strcmp(field(tr,"event_type"),side?"session.output_transcript.delta":"session.input_transcript.delta"));
            cJSON *d=cJSON_GetObjectItemCaseSensitive(tr,"decisions");
            cJSON *q=cJSON_GetObjectItemCaseSensitive(d,"questions");
            assert(cJSON_GetArraySize(q)==2);
            cJSON *first=cJSON_GetArrayItem(q,0);
            assert(!strcmp(field(first,"name"),"expression"));
            assert(cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(first,"choices"))==(side?7:4));
        }
    } else if (!strcmp(type,"session.close")) queued="{\"type\":\"session.closed\"}";
    cJSON_Delete(obj);
    return true;
}
static void echo_audio(luma_live_t *live,const frame_t *frame) {
    assert(luma_live_input(live,frame));
    cJSON *obj=cJSON_Parse(output);
    assert(!strcmp(field(obj,"type"),"session.input_audio.append"));
    const char *data=field(obj,"audio");
    assert(strlen(data)==1280);
    char msg[1700];
    snprintf(msg,sizeof(msg),"{\"type\":\"session.output_audio.delta\",\"delta\":\"%s\"}",data);
    queued=msg;
    assert(luma_live_receive(live,20)==(playback_blocked?LUMA_PLAYBACK_STALL:LUMA_CLOUD));
    cJSON_Delete(obj);
}
static void inject(luma_live_t *l,const char *msg){
    queued=msg;
    assert(luma_live_receive(l,0)==LUMA_CLOUD);
}
static void source(luma_live_t *l,const char *id,bool out) {
    char p[240];
    snprintf(p,sizeof(p),"{\"type\":\"session.%s_transcript.delta\",\"event_id\":\"%s\",\"delta\":\"ab\"}",out?"output":"input",id);
    inject(l,p);
}
static void choose(luma_live_t *l,const char *id,bool out,const char *mood) {
    char p[540];
    snprintf(p,sizeof(p),"{\"type\":\"decision.event\",\"trigger_id\":\"trg\",\"delegation_id\":null,"
        "\"source_event_id\":\"%s\",\"source_event_type\":\"session.%s_transcript.delta\","
        "\"event\":{\"type\":\"decision.completed\",\"decision\":{\"answers\":["
        "{\"type\":\"choice\",\"name\":\"intensity\",\"choice\":\"high\"},"
        "{\"type\":\"choice\",\"name\":\"expression\",\"choice\":\"%s\"}]}}}",id,out?"output":"input",mood);
    inject(l,p);
}
static luma_pose_t pose(luma_live_t *l,int advance,bool speaking) {
    clock_us+=(int64_t)advance*1000;
    return luma_live_pose(l,(uint32_t)(clock_us/1000),speaking,false);
}
static void emotions(luma_live_t *l) {
    assert(strstr(output,"session.update"));
    source(l,"1",false); choose(l,"1",false,"happy");
    assert(pose(l,119,false).mood==LUMA_NATURAL);
    assert(pose(l,1,false).mood==LUMA_HAPPY);
    source(l,"2",false); source(l,"3",false);
    choose(l,"3",false,"caring"); choose(l,"2",false,"neutral");
    assert(pose(l,1,false).mood==LUMA_CARE);
    choose(l,"3",false,"happy");
    source(l,"4",false); choose(l,"4",true,"playful");
    assert(pose(l,610,false).mood==LUMA_CARE);
    choose(l,"4",false,"shy");
    assert(pose(l,1,false).mood==LUMA_NATURAL);
    source(l,"5",false); choose(l,"5",false,"happy");
    source(l,"6",false); choose(l,"6",false,"caring");
    assert(pose(l,125,false).mood==LUMA_CARE);
    source(l,"7",true); choose(l,"7",true,"playful");
    assert(pose(l,20,false).mood==LUMA_CARE);
    luma_pose_t first=pose(l,10,true);
    assert(first.mood==LUMA_PLAYFUL && first.strong);
    source(l,"8",true); choose(l,"8",true,"playful");
    assert(pose(l,100,true).started_ms==first.started_ms);
    source(l,"9",true); choose(l,"9",true,"shy");
    assert(pose(l,250,true).mood==LUMA_PLAYFUL);
    assert(pose(l,250,true).mood==LUMA_SHY);
    source(l,"9b",true); choose(l,"9b",true,"angry");
    assert(pose(l,605,true).mood==LUMA_ANGRY);
    source(l,"10",true);
    assert(pose(l,5,false).mood==LUMA_NATURAL);
    choose(l,"10",true,"shy");
    assert(pose(l,5,true).mood==LUMA_NATURAL);
    pose(l,5,false);
    source(l,"11",false); pose(l,801,false); choose(l,"11",false,"surprised");
    assert(pose(l,0,false).mood==LUMA_NATURAL);
    source(l,"12",false); choose(l,"12",false,"surprised");
    assert(pose(l,0,false).mood==LUMA_SURPRISE);
    assert(pose(l,740,false).mood==LUMA_NATURAL);
    source(l,"13",false); choose(l,"13",false,"happy");
    assert(luma_live_pose(l,clock_us/1000,false,true).mood==LUMA_NATURAL);
    assert(pose(l,125,false).mood==LUMA_NATURAL);
    inject(l,"{\"type\":\"error\",\"error\":{\"client_event_id\":\"luma_face_1\",\"type\":\"permission_error\"}}");
    source(l,"14",false); choose(l,"14",false,"caring");
    assert(pose(l,20,false).mood==LUMA_NATURAL);
    queued="{\"type\":\"error\",\"error\":{\"type\":\"permission_error\"}}";
    assert(luma_live_receive(l,0)==LUMA_API_DENIED);
    puts("PASS face configuration, order, guard, role, playback, cooldown, expiry, mute, permission fallback");
}
int main(void) {
    luma_live_t *live=NULL;
    const struct { int status; luma_state_t expected; } transport[]={
        {LUMA_WS_DNS,LUMA_DNS_ERROR},{LUMA_WS_CONNECT,LUMA_CONNECT_ERROR},
        {LUMA_WS_CERT,LUMA_CERT_ERROR},{LUMA_WS_TLS,LUMA_TLS_ERROR},
        {LUMA_WS_TIMEOUT,LUMA_CONNECT_TIMEOUT},{LUMA_WS_UPGRADE,LUMA_UPGRADE_ERROR},
        {LUMA_WS_MEMORY,LUMA_MEMORY_ERROR},{401,LUMA_KEY_ERROR},{403,LUMA_ACCESS_ERROR},
        {404,LUMA_API_PATH_ERROR},{429,LUMA_LIMIT},{503,LUMA_SERVICE_ERROR},
        {400,LUMA_API_REQUEST_ERROR},{504,LUMA_CONNECT_TIMEOUT},{302,LUMA_UPGRADE_ERROR}
    };
    for (size_t i=0;i<sizeof(transport)/sizeof(*transport);i++) {
        http_code=transport[i].status;
        assert(luma_live_open("dummy",&live)==transport[i].expected && !live);
    }
    http_code=101;
    const struct { const char *reply; luma_state_t expected; } rejected[]={
        {"{\"type\":\"error\",\"error\":{\"code\":\"invalid_api_key\"}}",LUMA_KEY_ERROR},
        {"{\"type\":\"error\",\"error\":{\"type\":\"authentication_error\"}}",LUMA_KEY_ERROR},
        {"{\"type\":\"error\",\"error\":{\"code\":\"model_not_found\",\"type\":\"invalid_request_error\"}}",LUMA_MODEL_ERROR},
        {"{\"type\":\"error\",\"error\":{\"code\":\"insufficient_quota\",\"type\":\"rate_limit_error\"}}",LUMA_NO_CREDIT},
        {"{\"type\":\"error\",\"error\":{\"code\":\"credit_balance_exhausted\"}}",LUMA_NO_CREDIT},
        {"{\"type\":\"error\",\"error\":{\"code\":\"rate_limit_exceeded\"}}",LUMA_RATE_LIMIT},
        {"{\"type\":\"error\",\"error\":{\"code\":\"unsupported_country_region_territory\"}}",LUMA_API_DENIED},
        {"{\"type\":\"error\",\"error\":{\"type\":\"permission_error\"}}",LUMA_API_DENIED},
        {"{\"type\":\"error\",\"error\":{\"type\":\"invalid_request_error\",\"code\":\"unknown_parameter\"}}",LUMA_API_REQUEST_ERROR},
        {"{\"type\":\"error\",\"error\":{\"type\":\"server_error\"}}",LUMA_SERVICE_ERROR},
        {"{\"type\":\"error\",\"error\":{\"message\":\"invalid_api_key\"}}",LUMA_CLOUD_ERROR},
        {"{\"type\":\"error\"}",LUMA_CLOUD_ERROR},
        {"{\"type\":\"session.closed\"}",LUMA_SESSION_CLOSED},
        {NULL,LUMA_SESSION_TIMEOUT}
    };
    for (size_t i=0;i<sizeof(rejected)/sizeof(*rejected);i++) {
        startup=rejected[i].reply;
        assert(luma_live_open("dummy",&live)==rejected[i].expected && !live);
        assert(closed==(int)i+1);
    }
    printf("%zu transport and %zu session failure cases passed\n",
           sizeof(transport)/sizeof(*transport),sizeof(rejected)/sizeof(*rejected));
    int failed_sessions=closed;
    startup="{\"type\":\"session.started\"}";
    assert(luma_live_open("dummy",&live)==LUMA_CLOUD && live);
    queued="{\"type\":\"session.input_transcript.delta\",\"delta\":\"嗯嗯\",\"start_ms\":12,\"end_ms\":80}";
    assert(luma_live_receive(live,20)==LUMA_CLOUD);
    queued="{\"type\":\"session.output_transcript.delta\",\"delta\":\"Hello\",\"start_ms\":60,\"end_ms\":90}";
    assert(luma_live_receive(live,20)==LUMA_CLOUD);
    queued="{\"type\":\"session.input_transcript.delta\",\"delta\":\" 你\",\"start_ms\":81,\"end_ms\":132}";
    assert(luma_live_receive(live,20)==LUMA_CLOUD);
    queued="{\"type\":\"session.output_transcript.delta\",\"delta\":\" Luma!\",\"start_ms\":99,\"end_ms\":190}";
    assert(luma_live_receive(live,20)==LUMA_CLOUD);
    assert(updates==4 && delivered.count==2);
    const cap_message_t *u=cap_at(&delivered,0), *l=cap_at(&delivered,1);
    assert(u->who==CAP_USER && u->end_ms==132 && l->who==CAP_LUMA && l->end_ms==190);
    const cap_row_t *user=&u->line[0], *reply=&l->line[0];
    assert(user->count==4 && user->glyph[0]==user->glyph[1] && user->glyph[2]==' ' && user->glyph[3]==0x4f60);
    assert(reply->count==11 && reply->glyph[5]==' ' && reply->glyph[6]=='L');
    queued="{\"type\":\"session.output_transcript.delta\",\"delta\":null}";
    assert(luma_live_receive(live,20)==LUMA_CLOUD && updates==4);
    queued="{\"type\":\"session.input_transcript.delta\",\"delta\":\"好\",\"start_ms\":2400,\"end_ms\":2500}";
    assert(luma_live_receive(live,20)==LUMA_CLOUD && delivered.count==3);
    assert(cap_at(&delivered,2)->who==CAP_USER && cap_at(&delivered,2)->line[0].glyph[0]==0x597d);
    inject(live,"{\"type\":\"session.output_transcript.delta\",\"delta\":\"你好，\"}");
    inject(live,"{\"type\":\"session.output_transcript.delta\",\"delta\":\"Luma！\"}");
    assert(delivered.count==4 && cap_at(&delivered,3)->who==CAP_LUMA);
    const cap_row_t *mixed=&cap_at(&delivered,3)->line[0];
    assert(mixed->count==8 && mixed->glyph[0]==0x4f60 && mixed->glyph[1]==0x597d &&
           mixed->glyph[3]=='L' && mixed->glyph[7]==0xff01);
    puts("PASS no fixed language on the wire, mixed user and assistant transcript deltas");
    frame_t frame; memset(&frame,32,sizeof(frame));
    for(int i=0;i<8;i++) echo_audio(live,NULL);
    assert(!played);
    echo_audio(live,&frame);
    assert(played==3);
    for(int i=0;i<12;i++) echo_audio(live,NULL);
    assert(played==9);
    playback_blocked=true;
    echo_audio(live,&frame);
    playback_blocked=false;
    assert(played==9);
    assert(!luma_live_silent(live));
    clock_us+=60000000;
    assert(luma_live_silent(live));
    queued="{\"type\":\"session.output_audio.delta\",\"delta\":\"!\"}";
    assert(luma_live_receive(live,20)==LUMA_AUDIO_ERROR);
    luma_live_close(live);
    assert(closed==failed_sessions+1 && strstr(output,"session.close") && !queued);
    /* The controller drops the history between streams. */
    memset(&delivered,0,sizeof(delivered));
    assert(luma_live_open("dummy",&live)==LUMA_CLOUD && live);
    queued="{\"type\":\"session.input_transcript.delta\",\"delta\":\"A\"}";
    assert(luma_live_receive(live,20)==LUMA_CLOUD && delivered.count==1 && cap_at(&delivered,0)->line[0].count==1);
    luma_live_close(live);
    puts("PASS interleaved transcript deltas, reset, audio loopback, silence, timeout and close");
    fail_send=true;
    fault=LUMA_LINK_SEND_TIMEOUT;
    assert(luma_live_open("dummy",&live)==LUMA_SEND_TIMEOUT && !live);
    fail_send=false;
    fault=LUMA_LINK_OK;
    const struct {luma_ws_fault_t fault; luma_state_t expected;} causes[]={
        {LUMA_LINK_SEND_TIMEOUT,LUMA_SEND_TIMEOUT}, {LUMA_LINK_WRITE,LUMA_SEND_FAILED},
        {LUMA_LINK_READ,LUMA_READ_FAILED}, {LUMA_LINK_EOF,LUMA_LINK_CLOSED},
        {LUMA_LINK_PEER_CLOSE,LUMA_PEER_CLOSED}, {LUMA_LINK_FRAME,LUMA_BAD_FRAME},
        {LUMA_LINK_TOO_LARGE,LUMA_FRAME_LIMIT}
    };
    for(unsigned i=0;i<sizeof(causes)/sizeof(*causes);i++){
        assert(luma_live_open("dummy",&live)==LUMA_CLOUD && live);
        fault=causes[i].fault;
        if(fault==LUMA_LINK_WRITE || fault==LUMA_LINK_SEND_TIMEOUT){
            fail_send=true;
            assert(!luma_live_input(live,&frame));
            assert(luma_live_failure(live)==causes[i].expected);
        } else {
            assert(luma_live_receive(live,20)==causes[i].expected);
        }
        luma_live_close(live);
        fault=LUMA_LINK_OK;fail_send=false;
    }
    assert(noted_code==1011);
    assert(luma_live_open("dummy",&live)==LUMA_CLOUD && live);
    queued="{\"type\":\"session.closed\",\"reason\":\"connection_lost\"}";
    assert(luma_live_receive(live,20)==LUMA_REMOTE_LOST);
    luma_live_close(live);
    assert(luma_live_open("dummy",&live)==LUMA_CLOUD && live);
    queued="{\"type\":\"session.closed\",\"reason\":\"remote_hangup\"}";
    assert(luma_live_receive(live,20)==LUMA_ENDED);
    luma_live_close(live);
    puts("PASS startup send failure, seven transport causes, peer status and session termination reasons.");
    assert(luma_live_open("dummy",&live)==LUMA_CLOUD && live);
    emotions(live);
    clock_us+=6000000;
    const luma_mood_t moods[]={LUMA_PET,LUMA_DIZZY,LUMA_HAPPY,LUMA_ANGRY};
    const char *cue[]={"head pat","dizzy","tapped","annoyed"};
    for (unsigned i=0;i<4;i++) {
        assert(luma_live_react(live,moods[i]));
        cJSON *event=cJSON_Parse(output);
        assert(event && !strcmp(field(event,"type"),"session.instructions.append"));
        assert(cJSON_IsNull(cJSON_GetObjectItemCaseSensitive(event,"delegation_id")));
        const char *content=field(event,"content");
        assert(content && strstr(content,cue[i]) && strstr(content,"in your own words"));
        cJSON_Delete(event);
        if (!i) {
            assert(strstr(output,"luma_touch_1"));
            assert(luma_live_react(live,LUMA_DIZZY) && !strstr(output,"dizzy"));
        }
        clock_us+=5100000;
    }
    inject(live,"{\"type\":\"error\",\"error\":{\"client_event_id\":\"luma_touch_4\",\"type\":\"permission_error\"}}");
    assert(luma_live_react(live,LUMA_ANGRY) && !strstr(output,"luma_touch_5"));
    echo_audio(live,&frame);
    puts("PASS live cue, cooldown, optional rejection, continued voice");
    luma_live_close(live);
}
