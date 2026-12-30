#pragma once
#include "luma.h"
#include <stddef.h>

/* Four G.711 mu-law clips at 24 kHz. Five LE offsets include the end.
 * Playback uses the same 10 ms blocks and volume path as live speech. */
typedef struct {
    const uint8_t *data;
    size_t left;
} luma_clip_t;

static inline luma_clip_t luma_clip(const uint8_t *bank,size_t size,luma_mood_t mood)
{
    unsigned i;
    switch (mood) {
    case LUMA_HAPPY: i=0; break;
    case LUMA_PET: i=2; break;
    case LUMA_DIZZY: i=4; break;
    case LUMA_ANGRY: i=6; break;
    default: return (luma_clip_t){0};
    }
    if (!bank || size<10) return (luma_clip_t){0};
    unsigned start=bank[i] | (bank[i+1]<<8);
    unsigned end=bank[i+2] | (bank[i+3]<<8);
    if (start<10 || end<=start || end>size) return (luma_clip_t){0};
    return (luma_clip_t){bank+start,end-start};
}

static inline size_t luma_clip_read(luma_clip_t *clip,int16_t *out,size_t capacity)
{
    size_t count=clip->left<capacity?clip->left:capacity;
    for (size_t i=0;i<count;i++) {
        unsigned code=(*clip->data++)^255u;
        int sample=((132+((code&15)*8))<<((code>>4)&7))-132;
        out[i]=(int16_t)((code&128)?-sample:sample);
    }
    clip->left-=count;
    return count;
}

/* One pending sound, never a backlog of taps. A new expression can
 * supersede a giggle. Unsigned elapsed times also cover clock wrap. */
typedef struct {
    uint32_t stamp, generation;
    luma_mood_t pending, last;
    bool idle_worker;
} luma_fx_t;
typedef struct {
    luma_mood_t mood;
    uint32_t generation;
} luma_fx_request_t;

static inline void luma_fx_reset(luma_fx_t *f)
{
    f->last=f->pending=LUMA_NATURAL;
    ++f->generation;
}
static inline bool luma_fx_push(luma_fx_t *f,luma_mood_t mood,uint32_t now)
{
    if (mood==f->last && now-f->stamp<500) return false;
    f->pending=f->last=mood;
    f->stamp=now;
    ++f->generation;
    return true;
}
static inline luma_fx_request_t luma_fx_pop(luma_fx_t *f,uint32_t now)
{
    luma_mood_t mood=now-f->stamp<=300 ? f->pending : LUMA_NATURAL;
    f->pending=LUMA_NATURAL;
    return (luma_fx_request_t){mood,f->generation};
}
