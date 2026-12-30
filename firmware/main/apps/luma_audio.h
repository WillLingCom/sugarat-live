#pragma once

#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

/* Run once at startup in place of the always-on board audio initializer. */
esp_err_t luma_audio_init(void);
int luma_audio_volume(void);
void luma_audio_preview_volume(int percent); /* -1 cancels a drag */
void luma_audio_commit_volume(int percent);

/* Use from one audio worker at a time. PCM is signed mono at 24 kHz.
 * Lengths count samples. On failure stop the current direction before retry. */
esp_err_t luma_audio_record_start(void);
esp_err_t luma_audio_read(int16_t *dst, size_t samples);
void luma_audio_record_stop(void);

esp_err_t luma_audio_play_start(void);
esp_err_t luma_audio_write(const int16_t *src, size_t samples);
void luma_audio_play_stop(void);
void luma_audio_play_abort(void);
