#pragma once
#include "lvgl.h"
#include "luma.h"

LV_FONT_DECLARE(luma_caption_font);
void caption_ui_reset(void);
void caption_ui_poll(lv_obj_t *art);
void caption_ui_scroll(lv_obj_t *art,int delta,bool latest);
void caption_ui_draw(lv_event_t *event, const luma_view_t *v);
