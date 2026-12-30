#pragma once
#include "luma.h"

/* UI-only state. The microphone and speaker remain owned by the audio task. */
typedef enum { LIPS_REST, LIPS_SMALL, LIPS_OPEN } lips_t;
typedef struct {
    bool eyes_closed;
    lips_t lips;
    uint8_t meter;
} luma_expression_t;

static inline luma_expression_t luma_expression(luma_view_t const *view, bool pressed, uint32_t ms)
{
    const luma_state_t s=view->state;
    luma_expression_t face={0};
    if (s==LUMA_PORTAL) return face;
    /* Two short blinks with uneven intervals. Time continues across state changes. */
    const uint32_t beat=ms%8700U;
    face.eyes_closed=pressed || s==LUMA_MUTED ||
                     (beat>=3250 && beat<3410) || (beat>=7450 && beat<7610);
    if (s==LUMA_LISTEN || s==LUMA_SPEAK) {
        face.meter=view->level>9 ? 9 : view->level;
    } else if (view->active && s!=LUMA_MUTED) {
        unsigned step=(ms/200U)%8;
        face.meter=step>4 ? 8-step : step;
    }
    if (pressed) face.lips=LIPS_OPEN;
    else if (s>=LUMA_WIFI_ERROR) face.lips=LIPS_SMALL;
    else if (s==LUMA_SPEAK && face.meter)
        face.lips=face.meter<=2 || (ms/160U)%3==0 ? LIPS_SMALL : LIPS_OPEN;
    return face;
}
