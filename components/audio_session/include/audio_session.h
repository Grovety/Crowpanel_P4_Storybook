#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum
{
    AUDIO_SESSION_EVENT_BUFFERING = 0,
    AUDIO_SESSION_EVENT_PLAYING,
    AUDIO_SESSION_EVENT_PAUSED,
    AUDIO_SESSION_EVENT_STOPPED,
    AUDIO_SESSION_EVENT_FINISHED,
    AUDIO_SESSION_EVENT_ERROR,
} audio_session_event_t;

typedef struct
{
    uint32_t session_id;
    audio_session_event_t event;
    esp_err_t error;
} audio_session_event_ctx_t;

typedef void (*audio_session_event_cb_t)(const audio_session_event_ctx_t *ctx, void *user_ctx);

typedef struct
{
    uint32_t active_session_id;
    uint32_t ready_chunks;
    uint32_t dropped_chunks;
    uint32_t queue_depth;
    uint32_t played_chunks;
    uint32_t stale_chunks;
    bool active;
    bool paused;
    esp_err_t last_error;
} audio_session_metrics_t;

esp_err_t audio_session_init(void);
void audio_session_register_callback(audio_session_event_cb_t cb, void *user_ctx);

esp_err_t audio_session_start_text(const char *text, uint32_t *out_session_id);
esp_err_t audio_session_stop(void);
esp_err_t audio_session_pause(void);
esp_err_t audio_session_resume(void);
esp_err_t audio_session_set_volume(int volume, int *out_volume_set);
int audio_session_get_volume(void);
bool audio_session_is_muted(void);

void audio_session_get_metrics(audio_session_metrics_t *out_metrics);

#ifdef __cplusplus
}
#endif
