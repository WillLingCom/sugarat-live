#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef enum {
    LUMA_IDLE, LUMA_STARTING, LUMA_PORTAL, LUMA_WIFI, LUMA_CLOCK, LUMA_CLOUD,
    LUMA_LISTEN, LUMA_SPEAK, LUMA_MUTED, LUMA_STOPPING, LUMA_PENDING, LUMA_ENDED,
    LUMA_WIFI_ERROR, LUMA_CLOCK_ERROR, LUMA_CLOUD_ERROR, LUMA_AUDIO_ERROR,
    LUMA_STORAGE_ERROR, LUMA_SETUP_ERROR, LUMA_TIMED_OUT, LUMA_KEY_ERROR, LUMA_LIMIT,
    LUMA_DNS_ERROR, LUMA_CONNECT_ERROR, LUMA_TLS_ERROR, LUMA_CERT_ERROR,
    LUMA_CONNECT_TIMEOUT, LUMA_UPGRADE_ERROR, LUMA_ACCESS_ERROR, LUMA_MODEL_ERROR,
    LUMA_API_PATH_ERROR, LUMA_API_REQUEST_ERROR, LUMA_SERVICE_ERROR,
    LUMA_SESSION_TIMEOUT, LUMA_SESSION_CLOSED, LUMA_NO_CREDIT, LUMA_RATE_LIMIT,
    LUMA_MEMORY_ERROR, LUMA_API_DENIED, LUMA_STREAM_ERROR,
    LUMA_MIC_START, LUMA_MIC_READ, LUMA_SPK_START, LUMA_SPK_WRITE,
    LUMA_PLAYBACK_STALL, LUMA_AUDIO_MEMORY, LUMA_AUDIO_TASK,
    LUMA_SEND_TIMEOUT, LUMA_SEND_FAILED, LUMA_READ_FAILED, LUMA_LINK_CLOSED,
    LUMA_PEER_CLOSED, LUMA_BAD_FRAME, LUMA_FRAME_LIMIT, LUMA_REMOTE_LOST
} luma_state_t;

typedef enum {
    LUMA_NATURAL, LUMA_HAPPY, LUMA_CARE, LUMA_SURPRISE, LUMA_SHY, LUMA_PLAYFUL,
    LUMA_ANGRY, LUMA_PET, LUMA_DIZZY
} luma_mood_t;

typedef struct {
    luma_mood_t mood;
    uint32_t started_ms;
    bool strong;
} luma_pose_t;

typedef struct {
    luma_state_t state;
    luma_pose_t pose;
    bool playing;  /* Set by the PCM meter after prebuffering. */
    bool paired, active;
    uint16_t ws_close_code;
    uint8_t level;
    char url[72], fingerprint[17];
} luma_view_t;

void luma_note_ws_close(unsigned code);
void luma_init(void);
void luma_cue(luma_mood_t mood);
void luma_stop_effects(void);
luma_view_t luma_view(void);
void luma_begin(bool setup);
void luma_cancel(void);
void luma_leave(void);
void luma_mute(void);
bool luma_mic_muted(void);
bool luma_cancelled(void);
