#include "luma_audio.h"

#include <stdbool.h>
#include <stdatomic.h>
#include <string.h>
#include "driver/gpio.h"
#include "driver/i2s_std.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sugarat_platform.h"

/* The original board audio initializer owns both I2S controllers continuously.
 * During a call, the audio worker owns only the active direction. Deleting
 * the channel also prevents queued samples from reaching the following turn. */
enum {
    RATE = 24000,
    BLOCK = 240,                    /* 10 ms of mono PCM */
    TX_DESCRIPTORS = 6,
    TIMEOUT_MS = 120
};
static i2s_chan_handle_t mic;
static i2s_chan_handle_t speaker;
static union {
    int32_t raw[BLOCK];
    int16_t stereo[BLOCK * 2];
} scratch;
static int32_t last_in, last_out;

/* Drag feedback is local to this app. Only the final value is sent to
 * the shared control center, whose setter also changes the PA pin. */
static atomic_int drag_percent=-1;
static portMUX_TYPE amp_lock=portMUX_INITIALIZER_UNLOCKED;
static bool amp_requested;

static inline int clamp_volume(int value)
{
    return value<0 ? 0 : value>100 ? 100 : value;
}

int luma_audio_volume(void)
{
    int drag=atomic_load(&drag_percent);
    return drag<0 ? clamp_volume(sugarat_board_audio_get_volume()) : drag;
}

void luma_audio_preview_volume(int percent)
{
    atomic_store(&drag_percent,percent<0 ? -1 : clamp_volume(percent));
}

static esp_err_t amplifier(bool on)
{
    portENTER_CRITICAL(&amp_lock);
    bool enable=on && luma_audio_volume()>0;
    esp_err_t err=gpio_set_level(BOARD_AUDIO_PA_EN_GPIO,
                         enable ? BOARD_AUDIO_PA_EN_ACTIVE_LEVEL : !BOARD_AUDIO_PA_EN_ACTIVE_LEVEL);
    amp_requested=enable && err==ESP_OK;
    portEXIT_CRITICAL(&amp_lock);
    return err;
}

void luma_audio_commit_volume(int percent)
{
    int next=clamp_volume(percent);
    luma_audio_preview_volume(next);
    if (next!=sugarat_board_audio_get_volume()) sugarat_board_audio_set_volume(next);
    luma_audio_preview_volume(-1);
    /* The board controls its PA from BGM state. Preserve our own active
     * stream when changing a nonzero level. Never revive a closed stream. */
    portENTER_CRITICAL(&amp_lock);
    if (next==0) {
        amp_requested=false;
        gpio_set_level(BOARD_AUDIO_PA_EN_GPIO,!BOARD_AUDIO_PA_EN_ACTIVE_LEVEL);
    } else if (amp_requested) gpio_set_level(BOARD_AUDIO_PA_EN_GPIO,BOARD_AUDIO_PA_EN_ACTIVE_LEVEL);
    portEXIT_CRITICAL(&amp_lock);
}

esp_err_t luma_audio_init(void)
{
    const gpio_config_t pa = {
        .pin_bit_mask = 1ULL << BOARD_AUDIO_PA_EN_GPIO,
        .mode = GPIO_MODE_INPUT_OUTPUT,
        .intr_type = GPIO_INTR_DISABLE,
    };
    esp_err_t err = gpio_config(&pa);
    return err == ESP_OK ? amplifier(false) : err;
}

static esp_err_t enable_channel(i2s_chan_handle_t *channel, bool input,
                                const i2s_std_config_t *format)
{
    if (mic || speaker) return ESP_ERR_INVALID_STATE;
    i2s_chan_config_t config = I2S_CHANNEL_DEFAULT_CONFIG(
        (input ? I2S_NUM_1 : I2S_NUM_0), I2S_ROLE_MASTER);
    config.auto_clear = true;
    config.dma_desc_num = input ? 8 : TX_DESCRIPTORS;
    config.dma_frame_num = input ? 256 : BLOCK;
    i2s_chan_handle_t handle = NULL;
    esp_err_t err = i2s_new_channel(&config, input ? NULL : &handle, input ? &handle : NULL);
    if (err != ESP_OK) return err;
    err = i2s_channel_init_std_mode(handle, format);
    if (err == ESP_OK) err = i2s_channel_enable(handle);
    if (err != ESP_OK) {
        i2s_del_channel(handle);
        return err;
    }
    *channel = handle;
    return ESP_OK;
}

static void release_channel(i2s_chan_handle_t *channel)
{
    if (!*channel) return;
    i2s_channel_disable(*channel);
    i2s_del_channel(*channel);
    *channel = NULL;
    memset(&scratch, 0, sizeof(scratch));
}

esp_err_t luma_audio_record_start(void)
{
    i2s_std_config_t format = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(RATE),
        .slot_cfg = I2S_STD_PHILIP_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_32BIT, I2S_SLOT_MODE_MONO),
        .gpio_cfg = {
            .mclk = I2S_GPIO_UNUSED,
            .bclk = BOARD_MIC_I2S_GPIO_BCLK,
            .ws = BOARD_MIC_I2S_GPIO_WS,
            .dout = I2S_GPIO_UNUSED,
            .din = BOARD_MIC_I2S_GPIO_DIN,
        },
    };
    format.slot_cfg.slot_mask = I2S_STD_SLOT_LEFT;
    return enable_channel(&mic, true, &format);
}

static int16_t clip16(int32_t value)
{
    if (value > INT16_MAX) return INT16_MAX;
    if (value < INT16_MIN) return INT16_MIN;
    return (int16_t)value;
}

/* IDF reports the number of bytes already transferred even on timeout.
 * Give a single transient DMA stall one more chance. Never replay samples
 * that were already written, or decode an incompletely filled mic buffer. */
static esp_err_t transfer_block(bool input,void *data,size_t bytes)
{
    uint8_t *cursor=data;
    for (unsigned attempt=0;attempt<2;attempt++) {
        size_t done=0;
        esp_err_t err=input
            ? i2s_channel_read(mic,cursor,bytes,&done,TIMEOUT_MS)
            : i2s_channel_write(speaker,cursor,bytes,&done,TIMEOUT_MS);
        if (err!=ESP_OK && err!=ESP_ERR_TIMEOUT) return err;
        if (done>bytes) return ESP_ERR_INVALID_SIZE;
        if (done==bytes) return ESP_OK;
        if (attempt || (!done && err==ESP_OK))
            return err==ESP_OK ? ESP_ERR_INVALID_SIZE : err;
        cursor+=done;
        bytes-=done;
    }
    return ESP_ERR_TIMEOUT;
}

esp_err_t luma_audio_read(int16_t *dst, size_t samples)
{
    if (!mic) return ESP_ERR_INVALID_STATE;
    if (!dst && samples) return ESP_ERR_INVALID_ARG;
    while (samples) {
        size_t count = samples < BLOCK ? samples : BLOCK;
        esp_err_t err = transfer_block(true, scratch.raw, count * sizeof(scratch.raw[0]));
        if (err != ESP_OK) return err;
        for (size_t i = 0; i < count; ++i) {
            /* Board gain and one-pole DC blocker. Keep the feedback
             * bounded even when the microphone saturates. */
            int32_t x = clip16(scratch.raw[i] >> 14);
            last_out = clip16(x - last_in + ((31800 * last_out) >> 15));
            last_in = x;
            *dst++ = (int16_t)last_out;
        }
        samples -= count;
    }
    return ESP_OK;
}

void luma_audio_record_stop(void)
{
    release_channel(&mic);
    last_in = last_out = 0;
}

esp_err_t luma_audio_play_start(void)
{
    i2s_std_config_t format = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(RATE),
        .slot_cfg = I2S_STD_PHILIP_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO),
        .gpio_cfg = {
            .mclk = BOARD_SPK_I2S_GPIO_MCLK,
            .bclk = BOARD_SPK_I2S_GPIO_BCLK,
            .ws = BOARD_SPK_I2S_GPIO_WS,
            .dout = BOARD_SPK_I2S_GPIO_DOUT,
            .din = I2S_GPIO_UNUSED,
        },
    };
    format.clk_cfg.mclk_multiple = I2S_MCLK_MULTIPLE_384;
    esp_err_t err = enable_channel(&speaker, false, &format);
    if (err != ESP_OK) return err;
    err = amplifier(luma_audio_volume() > 0);
    if (err != ESP_OK) {
        amplifier(false);
        release_channel(&speaker);
        return err;
    }
    vTaskDelay(pdMS_TO_TICKS(50) + 1);
    return ESP_OK;
}

esp_err_t luma_audio_write(const int16_t *src, size_t samples)
{
    if (!speaker) return ESP_ERR_INVALID_STATE;
    if (!src && samples) return ESP_ERR_INVALID_ARG;
    while (samples) {
        int volume=luma_audio_volume();
        /* The shared volume setter can switch the PA off mid-reply.
         * Keep the audio worker in charge of restoring it on the next block. */
        int expected=volume>0 ? BOARD_AUDIO_PA_EN_ACTIVE_LEVEL : !BOARD_AUDIO_PA_EN_ACTIVE_LEVEL;
        if (gpio_get_level(BOARD_AUDIO_PA_EN_GPIO)!=expected) {
            esp_err_t err=amplifier(volume>0);
            if (err!=ESP_OK) return err;
        }
        size_t count = samples < BLOCK ? samples : BLOCK;
        /* Spread the upper steps out a little and keep 100% at unity.
         * The product of signed PCM16 and this gain fits in int32_t. */
        int gain=volume*(volume+100);
        for (size_t i = 0; i < count; ++i) {
            int16_t sample = (int16_t)((int32_t)*src++ * gain / 20000);
            scratch.stereo[2 * i] = scratch.stereo[2 * i + 1] = sample;
        }
        esp_err_t err = transfer_block(false, scratch.stereo, count * 2 * sizeof(int16_t));
        if (err != ESP_OK) return err;
        samples -= count;
    }
    return ESP_OK;
}

void luma_audio_play_stop(void)
{
    if (!speaker) return;
    /* Let the final queue of auto-clearing DMA buffers play out. */
    vTaskDelay(pdMS_TO_TICKS(TX_DESCRIPTORS * BLOCK * 1000 / RATE) + 1);
    luma_audio_play_abort();
}

void luma_audio_play_abort(void)
{
    if (!speaker) return;
    amplifier(false);
    release_channel(&speaker);
}
