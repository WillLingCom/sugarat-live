#pragma once
#include "luma.h"
#include "luma_ws.h"

enum { SAMPLES=480 };
typedef struct { int16_t pcm[SAMPLES]; } frame_t;
typedef struct luma_live luma_live_t;

luma_state_t luma_live_open(const char *key, luma_live_t **out);
luma_state_t luma_live_failure(const luma_live_t *live);
bool luma_live_input(luma_live_t *live,const frame_t *frame);
luma_state_t luma_live_receive(luma_live_t *live,int timeout_ms);
bool luma_live_silent(luma_live_t *live);
bool luma_live_react(luma_live_t *live,luma_mood_t mood);
luma_pose_t luma_live_pose(luma_live_t *live,uint32_t now,bool playing,bool muted);
void luma_live_close(luma_live_t *live);
bool luma_play_frame(const frame_t *frame);
