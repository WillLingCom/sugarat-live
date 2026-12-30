#pragma once
#include "luma_expression.h"

/* All times use the badge monotonic clock. No timer or object per effect. */
typedef struct {
    luma_mood_t mood;
    uint32_t start, release, nod;
    uint8_t peak, fade, alpha, tear;
    int8_t dy;
    bool leaving, wink, nodding, voiced;
} luma_motion_t;

static inline unsigned luma_ease(uint32_t t,unsigned duration)
{
    if (t>=duration) return 255;
    unsigned x=t*255U/duration;
    return x*x*(765U-2U*x)/65025U;
}

/* A bounded slide based on elapsed time, even if frames are skipped. */
static inline int luma_slide(int from,int to,uint32_t elapsed)
{
    unsigned t=luma_ease(elapsed,210);
    return (from*(255-t)+to*t+127)/255;
}

/* Armed only when the app creates its home screen. Zero stays dismissed
 * across menu returns, calls and monotonic clock rollover. */
typedef struct { uint32_t started; uint8_t opacity; } luma_hint_t;
enum { HINT_HOLD_MS=2640, HINT_FADE_MS=360 };
static inline bool luma_hint_tick(luma_hint_t *hint,uint32_t now)
{
    if (!hint->opacity) return false;
    uint32_t age=now-hint->started;
    if (age<HINT_HOLD_MS) return false;
    uint8_t opacity=255-luma_ease(age-HINT_HOLD_MS,HINT_FADE_MS);
    if (opacity==hint->opacity) return false;
    hint->opacity=opacity;
    return true;
}

static inline luma_expression_t luma_animate(luma_motion_t *m,const luma_view_t *v,
                                             bool pressed,uint32_t now)
{
    luma_expression_t f=luma_expression(v,pressed,now);
    if (v->state!=LUMA_LISTEN && v->state!=LUMA_SPEAK && !v->pose.mood && !m->mood) {
        *m=(luma_motion_t){0};
        return f;
    }
    luma_mood_t target=now-v->pose.started_ms<2600 ? v->pose.mood : LUMA_NATURAL;
    if (target && (m->mood!=target || m->start!=v->pose.started_ms || m->leaving)) {
        m->start=v->pose.started_ms;
        m->mood=target;
        m->peak=v->pose.strong ? 255 : 166;
        m->leaving=false;
        m->nodding=false;
    } else if (!target && m->mood && !m->leaving) {
        m->release=now;
        m->fade=m->alpha;
        m->leaving=true;
    }
    uint32_t age=now-m->start;
    if (m->leaving) {
        m->alpha=m->fade*(255-luma_ease(now-m->release,260))/255;
        if (!m->alpha) { m->mood=LUMA_NATURAL; m->leaving=false; }
    } else {
        m->alpha=m->mood ? m->peak*luma_ease(age,180)/255 : 0;
    }
    bool voice=v->state==LUMA_LISTEN && v->level>=2;
    if (!m->mood && voice && !m->voiced && (!m->nod || now-m->nod>2400)) {
        m->nod=now;
        m->nodding=true;
    }
    m->voiced=voice;
    m->dy=0;
    m->wink=false;
    m->tear=0;
    unsigned scale=m->alpha;
    /* A few pixels of head travel only on onset. Blinks use the opaque
     * registered eye tile, so lids never blend with open irises. */
    if (m->mood==LUMA_NATURAL && m->nodding) {
        uint32_t t=now-m->nod;
        if (t>=510) m->nodding=false;
        else m->dy=(int)(3*(t<210?luma_ease(t,210):255-luma_ease(t-210,300))+127)/255;
    } else if (m->mood==LUMA_PET) {
        m->dy=4*scale*(age<100?0:luma_ease(age-100,260))/65025;
        f.eyes_closed=!m->leaving;
        if (v->state!=LUMA_SPEAK && !m->leaving && age>190 && age<980) f.lips=LIPS_SMALL;
    } else if (m->mood==LUMA_ANGRY) {
        m->dy=age<440 && age%220<110 ? -2 : 0;
        if (f.lips==LIPS_OPEN) f.lips=LIPS_SMALL;
    } else if (m->mood==LUMA_DIZZY) {
        static const int8_t bob[]={0,1,2,3,2,1,0,-1,-2,-3,-2,-1};
        m->tear=(age/85)%12;
        m->dy=bob[m->tear]*(int)scale/255;
        f.eyes_closed=!m->leaving;
        if (!m->leaving && v->state!=LUMA_SPEAK) f.lips=LIPS_SMALL;
    } else if (m->mood==LUMA_CARE) {
        m->dy=2*scale/255;
        m->tear=5*luma_ease(age,1100)/255;
        if (!pressed && f.lips==LIPS_OPEN) f.lips=LIPS_SMALL;
    } else if (m->mood==LUMA_SHY) {
        m->dy=4*scale*(age<120?0:luma_ease(age-120,200))/65025;
        if (!m->leaving && age>=200 && age<720) f.eyes_closed=true;
        if (!pressed && f.lips==LIPS_OPEN) f.lips=LIPS_SMALL;
    } else if (m->mood) {
        unsigned bounce=age<180 ? 255 : 255-luma_ease(age-180,330);
        int pixels=m->mood==LUMA_SURPRISE?5:m->mood==LUMA_HAPPY?4:3;
        m->dy=-(int)(scale*bounce*pixels/65025U);
        if (m->mood==LUMA_PLAYFUL && !m->leaving && !pressed && age<690) {
            f.eyes_closed=false;
            m->wink=age>=90 && age<580;
        } else if (m->mood==LUMA_HAPPY && !m->leaving && age>=110 && age<850) {
            f.eyes_closed=true;
            if (!pressed && v->state==LUMA_LISTEN) f.lips=m->peak>200 ? LIPS_OPEN : LIPS_SMALL;
        } else if (m->mood==LUMA_SURPRISE && !pressed && scale>45) {
            if (v->state==LUMA_LISTEN || f.lips!=LIPS_REST) f.lips=LIPS_SMALL;
        }
    }
    return f;
}
