/* The board has already initialized QMI8658 and the shared I2C driver.
 * Keep motion sampling off the audio and LVGL threads. No sensor writes. */
#include "luma_interact.h"
#include "sugarat_platform.h"
#include "board_pins.h"
#include "driver/i2c.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <stdatomic.h>

static TaskHandle_t worker;
static atomic_bool enabled,shake;
static atomic_uint epoch;

static void sample_motion(void *unused)
{
    luma_imu_t imu={0};
    unsigned generation=0;
    for (;;) {
        if (!atomic_load(&enabled)) {
            ulTaskNotifyTake(pdTRUE,portMAX_DELAY);
            continue;
        }
        unsigned stamp=atomic_load(&epoch);
        if (generation!=stamp) { imu=(luma_imu_t){0}; generation=stamp; }
        luma_view_t v=luma_view();
        if (v.active && v.state!=LUMA_LISTEN && v.state!=LUMA_SPEAK && v.state!=LUMA_MUTED) {
            imu.initialized=false;
            imu.hits=0;
            ulTaskNotifyTake(pdTRUE,pdMS_TO_TICKS(160));
            continue;
        }
        const uint8_t reg=0x35; /* AX_L through GZ_H */
        uint8_t raw[12];
        esp_err_t err=i2c_master_write_read_device(BOARD_I2C_PORT,0x6b,&reg,1,raw,sizeof raw,
                                                   pdMS_TO_TICKS(8)+1);
        if (err==ESP_OK && stamp==atomic_load(&epoch) && atomic_load(&enabled)) {
            int axes[6];
            for (int i=0;i<6;i++) axes[i]=(int16_t)(raw[2*i]|(raw[2*i+1]<<8));
            if (luma_detect(&imu,axes,(uint32_t)(esp_timer_get_time()/1000)))
                atomic_store(&shake,true);
        }
        ulTaskNotifyTake(pdTRUE,pdMS_TO_TICKS(err!=ESP_OK?750:v.active?25:40)+1);
    }
}

void luma_sensors_enable(bool on)
{
    if (atomic_exchange(&enabled,on)==on) return;
    atomic_fetch_add(&epoch,1);
    atomic_store(&shake,false);
    if (on && !worker && xTaskCreate(sample_motion,"luma-imu",3072,NULL,2,&worker)!=pdPASS) {
        worker=NULL;
        atomic_store(&enabled,false);
    }
    if (worker) xTaskNotifyGive(worker);
}
bool luma_shaken(void)
{
    return atomic_exchange(&shake,false);
}
