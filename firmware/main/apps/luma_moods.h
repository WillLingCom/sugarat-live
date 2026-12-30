/* Network task only. Bounded, call-local correlation; never copy transcript text. */
#pragma once
#include "luma.h"
#include "cJSON.h"
#include <string.h>

#define LUMA_FACE_ID "luma_face_1"
#define LUMA_INPUT "session.input_transcript.delta"
#define LUMA_OUTPUT "session.output_transcript.delta"

#define FACE_TRIGGER(source, prompt, extra) \
    "{\"type\":\"decisions\",\"event_type\":\"" source "\",\"decisions\":{\"questions\":[" \
    "{\"type\":\"choice\",\"name\":\"expression\",\"instructions\":\"" prompt \
    " Use neutral if unclear, negated, quoted or ironic. For distress choose caring. " \
    "Only celebrate confirmed good news. Use surprised only for harmless surprises.\"," \
    "\"choices\":[{\"value\":\"neutral\"},{\"value\":\"happy\"},{\"value\":\"caring\"}," \
    "{\"value\":\"surprised\"}" extra "]}," \
    "{\"type\":\"choice\",\"name\":\"intensity\",\"instructions\":\"Low unless very clear and emphatic.\"," \
    "\"choices\":[{\"value\":\"low\"},{\"value\":\"high\"}]}]}}"

static const char face_update[] =
    "{\"type\":\"session.update\",\"event_id\":\"" LUMA_FACE_ID "\",\"session\":{\"triggers\":["
    FACE_TRIGGER(LUMA_INPUT,"Choose Luma's listening expression in context.","")
    ","
    FACE_TRIGGER(LUMA_OUTPUT,"Match Luma's reply. Shy only for own bashfulness, playful only for light joking. Angry only for your own playful annoyance, never for user distress.",
                 ",{\"value\":\"shy\"},{\"value\":\"playful\"},{\"value\":\"angry\"}")
    "]}}";
#undef FACE_TRIGGER

enum { LINK_COUNT=24, MAX_AGE=800 };
typedef struct {
    char id[96];
    uint32_t sequence, at;
    bool output;
} face_source_t;
typedef struct {
    bool valid, strong;
    luma_mood_t mood;
    uint32_t ready, source_at;
} face_candidate_t;
typedef struct {
    face_source_t links[LINK_COUNT];
    uint32_t sequence, accepted[2], until;
    face_candidate_t next[2];
    luma_pose_t active;
    bool playing, disabled;
} face_gate_t;

static inline const char *face_str(cJSON *obj,const char *key)
{
    return cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(obj,key));
}
static inline bool face_eq(const char *a,const char *b) { return a && !strcmp(a,b); }

static face_source_t *face_find(face_gate_t *g,const char *id)
{
    if (!id || !*id) return NULL;
    for (unsigned i=0;i<LINK_COUNT;i++)
        if (g->links[i].sequence && !strcmp(g->links[i].id,id)) return &g->links[i];
    return NULL;
}
static void face_source(face_gate_t *g,const char *id,bool output,uint32_t now)
{
    if (g->disabled || (!output && g->playing) || !id || !*id ||
        strlen(id)>=sizeof(g->links[0].id) || face_find(g,id)) return;
    face_source_t *s=&g->links[g->sequence % LINK_COUNT];
    memcpy(s->id,id,strlen(id)+1);
    s->output=output;
    s->sequence=++g->sequence;
    s->at=now;
}

static void face_decision(face_gate_t *g,cJSON *msg,uint32_t now)
{
    const char *trg=face_str(msg,"trigger_id");
    cJSON *event=cJSON_GetObjectItemCaseSensitive(msg,"event");
    if (g->disabled || !trg || !*trg || face_str(msg,"delegation_id") ||
        !face_eq(face_str(event,"type"),"decision.completed")) return;
    face_source_t *s=face_find(g,face_str(msg,"source_event_id"));
    if (!s || now-s->at>MAX_AGE || s->sequence<=g->accepted[s->output] ||
        !face_eq(face_str(msg,"source_event_type"),s->output?LUMA_OUTPUT:LUMA_INPUT)) return;
    cJSON *decision=cJSON_GetObjectItemCaseSensitive(event,"decision");
    cJSON *answers=cJSON_GetObjectItemCaseSensitive(decision,"answers");
    if (!cJSON_IsArray(answers)) return;
    const char *name=NULL,*weight=NULL;
    cJSON *a;
    cJSON_ArrayForEach(a,answers) {
        if (!face_eq(face_str(a,"type"),"choice")) continue;
        if (face_eq(face_str(a,"name"),"expression")) name=face_str(a,"choice");
        if (face_eq(face_str(a,"name"),"intensity")) weight=face_str(a,"choice");
    }
    static const char *const names[]={"neutral","happy","caring","surprised","shy","playful","angry"};
    unsigned i=0;
    while (i<sizeof(names)/sizeof(names[0]) && !face_eq(name,names[i])) ++i;
    if (i>LUMA_ANGRY) return;
    luma_mood_t m=(!s->output && i>LUMA_SURPRISE) ? LUMA_NATURAL : (luma_mood_t)i;
    g->accepted[s->output]=s->sequence;
    face_candidate_t *p=&g->next[s->output];
    uint32_t start=now;
    if (!s->output && m==LUMA_HAPPY && g->active.mood!=m) start+=120;
    if (p->valid && p->mood==m && now-p->source_at<=MAX_AGE) start=p->ready;
    *p=(face_candidate_t){.valid=true,.mood=m,.ready=start,.source_at=s->at,
                          .strong=face_eq(weight,"high")};
}

/* Local voice determines when a queued reply can show. Unsigned elapsed
 * arithmetic is valid across the millisecond wrap during a short call. */
static luma_pose_t face_step(face_gate_t *g,uint32_t now,bool playing,bool muted)
{
    static const uint16_t hold[]={0,1450,2500,740,1600,1050,1450};
    if (g->disabled || (muted && !playing)) {
        g->accepted[0]=g->accepted[1]=g->sequence;
        g->next[0].valid=g->next[1].valid=false;
        g->active=(luma_pose_t){0};
        g->playing=playing;
        return g->active;
    }
    if (g->playing!=playing) {
        g->accepted[g->playing]=g->sequence;
        g->next[g->playing].valid=false;
        g->active=(luma_pose_t){0};
        g->playing=playing;
    }
    luma_pose_t *pose=&g->active;
    if (pose->mood && (int32_t)(now-g->until)>=0) *pose=(luma_pose_t){0};
    face_candidate_t *p=&g->next[playing];
    if (p->valid && now-p->source_at>MAX_AGE) p->valid=false;
    if (p->valid && (int32_t)(now-p->ready)>=0) {
        luma_mood_t m=p->mood;
        if (m && m!=LUMA_CARE && pose->mood && m!=pose->mood && now-pose->started_ms<600)
            return *pose;
        p->valid=false;
        if (m!=pose->mood) {
            *pose=(luma_pose_t){.mood=m,.strong=p->strong,.started_ms=now};
            g->until=now+hold[m];
        } else if (m==LUMA_HAPPY || m==LUMA_CARE || m==LUMA_SHY) {
            uint32_t span=now-pose->started_ms+hold[m];
            g->until=pose->started_ms+(span>2600 ? 2600 : span);
        }
    }
    return *pose;
}
