#pragma once
#include "luma.h"
#include <stdlib.h>

typedef struct {
    luma_pose_t pose;
    uint32_t last_tap, last_shake;
    unsigned pokes;
    bool shook;
} luma_reaction_t;

static inline void luma_react(luma_reaction_t *r,luma_mood_t mood,uint32_t now)
{
    r->pose=(luma_pose_t){.mood=mood,.started_ms=now,.strong=true};
}
static inline luma_mood_t luma_pat(luma_reaction_t *r,uint32_t now,bool stroke)
{
    if (stroke) {
        r->pokes=0;
        r->shook=false;
        return LUMA_PET;
    }
    if (now-r->last_tap>700) r->pokes=0;
    r->last_tap=now;
    if (++r->pokes>=3) { r->pokes=0; return LUMA_ANGRY; }
    return LUMA_HAPPY;
}
static inline luma_mood_t luma_shake_mood(luma_reaction_t *r,uint32_t now)
{
    bool again=r->shook && now-r->last_shake<8000;
    r->last_shake=now;
    r->shook=true;
    return again?LUMA_ANGRY:LUMA_DIZZY;
}
static inline void luma_reaction_apply(luma_reaction_t *r,luma_view_t *v,uint32_t now)
{
    if (!r->pose.mood) return;
    uint32_t span=r->pose.mood==LUMA_DIZZY?2180:r->pose.mood==LUMA_PET?1720:
                  r->pose.mood==LUMA_ANGRY?1580:840;
    if (now-r->pose.started_ms>=span) r->pose=(luma_pose_t){0};
    else v->pose=r->pose;
}

/* QMI8658 raw XYZ, read with the board's existing sensor configuration.
 * Three alternating excursions on one axis. Ignore a single knock,
 * gravity, slow orientation changes and uninterrupted rotation. */
typedef struct {
    int baseline[3],axis,sign;
    unsigned hits;
    uint32_t first,last,fired;
    bool initialized,cooldown;
} luma_imu_t;
static inline bool luma_detect(luma_imu_t *m,const int sample[6],uint32_t now)
{
    if (!m->initialized) {
        for (int i=0;i<3;i++) m->baseline[i]=sample[i];
        m->initialized=true;
        return false;
    }
    int peak=0,axis=0,spin=0;
    for (int i=0;i<3;i++) {
        int ac=sample[i]-m->baseline[i];
        m->baseline[i]+=ac/8;
        if (abs(ac)>abs(peak)) { peak=ac; axis=i; }
        if (abs(sample[i+3])>spin) spin=abs(sample[i+3]);
    }
    if (m->cooldown && now-m->fired<2400) return false;
    m->cooldown=false;
    if (m->hits && (now-m->first>630 || now-m->last>315)) m->hits=0;
    if (abs(peak)<(spin>10000?7600:10400)) return false;
    int sign=peak>0?1:-1;
    if (!m->hits) { m->axis=axis; m->first=now; }
    else if (m->axis!=axis || m->sign==sign || now-m->last<65) return false;
    m->sign=sign;
    m->last=now;
    if (++m->hits<3) return false;
    m->hits=0;
    m->fired=now;
    m->cooldown=true;
    return true;
}
void luma_sensors_enable(bool on);
bool luma_shaken(void);
