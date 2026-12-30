#pragma once
#include <stdbool.h>
#include <stdint.h>

/* A single ordered stream, stored only in PSRAM for this call. */
enum { CAP_USER, CAP_LUMA, CAP_SPEAKERS, CAP_ROWS=6, CAP_COLS=26,
       CAP_HISTORY=128, CAP_VISIBLE=5, CAP_TOP=56, CAP_HEIGHT=204, CAP_GAP=8 };
typedef struct {
    uint16_t glyph[CAP_COLS];
    uint8_t count, units;
} cap_row_t;
typedef struct {
    uint32_t id, start_ms, end_ms;
    uint8_t who, rows, width;
    bool timed, break_after;
    cap_row_t line[CAP_ROWS];
} cap_message_t;
typedef struct {
    cap_message_t message[CAP_HISTORY];
    uint32_t sequence, revision;
    unsigned first, count;
} cap_history_t;
typedef struct {
    cap_message_t message[CAP_VISIBLE];
    uint32_t revision;
    int top, limit, y;
    unsigned count;
    bool following;
} cap_window_t;

static inline unsigned cap_width(uint32_t c) { return c<128 ? 1u : 2u; }
static inline int cap_height(const cap_message_t *m) { return 32+20*m->rows; }
static inline int cap_bubble_width(const cap_message_t *m) {
    return 24+8*(m->width<6 ? 6 : m->width);
}
static inline int cap_left(const cap_message_t *m) {
    return m->who==CAP_USER ? 306-cap_bubble_width(m) : 54;
}
static inline const cap_message_t *cap_at(const cap_history_t *h,unsigned i) {
    return &h->message[(h->first+i)%CAP_HISTORY];
}
bool cap_append(cap_history_t *h,unsigned who,const char *text,uint32_t start,uint32_t end);
bool cap_snapshot(const cap_history_t *h,cap_window_t *win,int delta,bool latest);
void luma_caption_publish(unsigned who,const char *delta,uint32_t start,uint32_t end);
bool luma_caption_read(cap_window_t *window,int delta,bool latest);
