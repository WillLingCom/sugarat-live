#pragma once
#include <stdbool.h>
#include <stdlib.h>

typedef enum { HOME, MENU, CAPTIONS, API_SETUP, SOUND } luma_page_t;
typedef enum {
    TOUCH_SKIP, TOUCH_MENU, TOUCH_BACK, TOUCH_SCROLL, TOUCH_LATEST,
    TOUCH_CHAT, TOUCH_API, TOUCH_SOUND, TOUCH_DOWN, TOUCH_UP,
    TOUCH_SILENCE, TOUCH_MIC, TOUCH_PAT, TOUCH_STROKE, TOUCH_RETRY, TOUCH_GAIN
} luma_touch_t;

/* Shared layout for the lower half of the 360 px display. */
enum { SHEET_TOP=180, SHEET_HIDDEN=360, SHEET_STEP=90,
       SHEET_ICON=259, SHEET_LABEL=298, SHEET_HALF_HIT=42 };

static inline int luma_menu_x(int i) { return 180+(i-1)*SHEET_STEP; }

static inline bool luma_head(int x,int y)
{
    int a=x-180,b=y-122;
    return y>=62 && y<=177 && a*a+2*b*b<=119*119;
}

enum { VOL_LEFT=72, VOL_RIGHT=288, VOL_Y=159 };
static inline int luma_volume_at(int x)
{
    if (x<=VOL_LEFT) return 0;
    if (x>=VOL_RIGHT) return 100;
    return ((x-VOL_LEFT)*100+(VOL_RIGHT-VOL_LEFT)/2)/(VOL_RIGHT-VOL_LEFT);
}
static inline int luma_thumb_at(int level)
{
    return VOL_LEFT+((VOL_RIGHT-VOL_LEFT)*level+50)/100;
}

static inline bool luma_subpage(luma_page_t page)
{
    return page==CAPTIONS || page==API_SETUP || page==SOUND;
}

static inline luma_touch_t luma_hit(luma_page_t page,int x,int y)
{
    if (y<50) return TOUCH_SKIP;
    if (luma_subpage(page) && x<49 && y>=153 && y<=207) return TOUCH_BACK;
    if (page==MENU) {
        if (y<SHEET_TOP || (y>=316 && abs(x-180)<=38)) return TOUCH_BACK;
        if (y>=SHEET_ICON-36 && y<=SHEET_LABEL+13) {
            for (int i=0;i<3;i++)
                if (abs(x-luma_menu_x(i))<=SHEET_HALF_HIT)
                    return (luma_touch_t)(TOUCH_CHAT+i);
        }
        return TOUCH_SKIP;
    }
    if (x<62 || x>=298) return TOUCH_SKIP;
    if (page==CAPTIONS && y>=294 && y<=337 && x>=118 && x<=242) return TOUCH_LATEST;
    if (page==SOUND) {
        if (y>=VOL_Y-17 && y<=VOL_Y+17) return TOUCH_GAIN;
        if (y>=76 && y<VOL_Y-17 && (x<132 || x>=228)) return x<132?TOUCH_DOWN:TOUCH_UP;
        if (y>=181 && y<232) return TOUCH_SILENCE;
        if (y>=241 && y<291 && x>=81 && x<279) return TOUCH_MIC;
    }
    if (page==API_SETUP && x>=104 && x<=256 && y>=212 && y<=267) return TOUCH_RETRY;
    if (page==HOME && luma_head(x,y)) return TOUCH_PAT;
    return TOUCH_SKIP;
}

/* Resolve swipes before taps. A drag back to its starting point is not a tap. */
static inline luma_touch_t luma_gesture(luma_page_t page,int x,int y,int dx,int dy,
                                        bool moved,int travel,bool inside)
{
    if (y<50) return TOUCH_SKIP; /* system control center */
    /* Only a drag that starts on the track owns the gesture. The left
     * gutter always remains available for right-swipe navigation. */
    if (page==SOUND && luma_hit(page,x,y)==TOUCH_GAIN) return TOUCH_GAIN;
    if (page!=HOME && dx>=58 && dx>abs(dy)*3/2) return TOUCH_BACK;
    if (page==MENU && dy>=52 && dy>abs(dx)) return TOUCH_BACK;
    if (page==HOME && y>=215 && dy<=-56 && -dy>abs(dx)) return TOUCH_MENU;
    if (page==CAPTIONS && abs(dy)>=10 && abs(dy)>abs(dx)) return TOUCH_SCROLL;
    if (page==HOME && inside && luma_head(x,y) && travel>=38 && travel>abs(dy)*2)
        return TOUCH_STROKE;
    if (moved || abs(dx)>=14 || abs(dy)>=14) return TOUCH_SKIP;
    luma_touch_t a=luma_hit(page,x,y);
    return a==luma_hit(page,x+dx,y+dy)?a:TOUCH_SKIP;
}
