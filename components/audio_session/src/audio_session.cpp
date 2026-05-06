#include "audio_session.h"

#include <stdlib.h>
#include <string.h>

#include "sdkconfig.h"
#include "esp_check.h"
#include "esp_log.h"
#include "esp_timer.h"

#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#include "audio_player_p4.h"
#include "himax_p4.h"

namespace {
enum class CommandType : uint8_t
{
    Start = 0,
    Stop,
    Pause,
    Resume,
};

struct Command
{
    CommandType type;
    uint32_t session_id;
    char *text;
};

struct AudioSessionState
{
    AudioPlayerP4 player;
    HimaxP4 himax;
    QueueHandle_t command_queue = nullptr;
    SemaphoreHandle_t lock = nullptr;
    TaskHandle_t worker = nullptr;
    audio_session_event_cb_t callback = nullptr;
    void *callback_ctx = nullptr;
    uint32_t next_session_id = 1;
    uint32_t active_session_id = 0;
    esp_err_t last_error = ESP_OK;
    bool initialized = false;
    bool paused = false;
    bool active = false;
};

static const char *TAG = "audio_session";
static AudioSessionState s_state = {};
static constexpr TickType_t kHimaxRestartIdleWait = pdMS_TO_TICKS(1000);
static constexpr TickType_t kHimaxRestartSettleDelay = pdMS_TO_TICKS(60);

#if CONFIG_FAIRYTALE_VERBOSE_RUNTIME_LOGS
#define AUDIO_DIAG_LOGI(...) ESP_LOGI(TAG, __VA_ARGS__)
#else
#define AUDIO_DIAG_LOGI(...) do { } while (0)
#endif

static void emit_event(audio_session_event_t event, uint32_t session_id, esp_err_t error)
{
    if (!s_state.callback) {
        return;
    }

    audio_session_event_ctx_t ctx = {
        .session_id = session_id,
        .event = event,
        .error = error,
    };
    s_state.callback(&ctx, s_state.callback_ctx);
}

static void set_state(uint32_t session_id, bool active, bool paused, esp_err_t last_error)
{
    xSemaphoreTake(s_state.lock, portMAX_DELAY);
    s_state.active_session_id = session_id;
    s_state.active = active;
    s_state.paused = paused;
    s_state.last_error = last_error;
    xSemaphoreGive(s_state.lock);
}

static void handle_start(Command &cmd)
{
    esp_err_t err = ESP_OK;
    esp_err_t stop_err = ESP_OK;
    esp_err_t idle_err = ESP_OK;
    uint64_t prep_started_us = 0;

    if (!cmd.text) {
        set_state(0, false, false, ESP_ERR_INVALID_ARG);
        emit_event(AUDIO_SESSION_EVENT_ERROR, cmd.session_id, ESP_ERR_INVALID_ARG);
        return;
    }

    prep_started_us = (uint64_t)esp_timer_get_time();
    stop_err = s_state.himax.stop();
    if (stop_err != ESP_OK && stop_err != ESP_ERR_INVALID_STATE) {
        ESP_LOGW(TAG, "Himax stop before start failed: %s", esp_err_to_name(stop_err));
    }

    idle_err = s_state.himax.waitUntilIdle(kHimaxRestartIdleWait);
    if (idle_err == ESP_OK) {
        AUDIO_DIAG_LOGI("himax restart prep idle_ready delay_us=%llu",
                        (unsigned long long)((uint64_t)esp_timer_get_time() - prep_started_us));
    } else {
        ESP_LOGW(TAG,
                 "himax restart prep idle_wait failed after %llu us: %s",
                 (unsigned long long)((uint64_t)esp_timer_get_time() - prep_started_us),
                 esp_err_to_name(idle_err));
    }

    (void)s_state.player.stop();
    vTaskDelay(kHimaxRestartSettleDelay);
    set_state(cmd.session_id, true, false, ESP_OK);
    emit_event(AUDIO_SESSION_EVENT_BUFFERING, cmd.session_id, ESP_OK);

    err = s_state.himax.sendText(cmd.text, pdMS_TO_TICKS(1000));
    if (err == ESP_OK) {
        err = s_state.himax.start();
    }

    if (err != ESP_OK) {
        set_state(0, false, false, err);
        emit_event(AUDIO_SESSION_EVENT_ERROR, cmd.session_id, err);
    }
}

static void handle_stop()
{
    uint32_t session_id = 0;

    xSemaphoreTake(s_state.lock, portMAX_DELAY);
    session_id = s_state.active_session_id;
    xSemaphoreGive(s_state.lock);

    (void)s_state.himax.stop();
    (void)s_state.player.stop();
    set_state(0, false, false, ESP_OK);
    if (session_id != 0) {
        emit_event(AUDIO_SESSION_EVENT_STOPPED, session_id, ESP_OK);
    }
}

static void handle_pause()
{
    uint32_t session_id = 0;

    xSemaphoreTake(s_state.lock, portMAX_DELAY);
    session_id = s_state.active_session_id;
    xSemaphoreGive(s_state.lock);
    if (session_id == 0) {
        return;
    }

    if (s_state.himax.pause() == ESP_OK) {
        set_state(session_id, true, true, ESP_OK);
        emit_event(AUDIO_SESSION_EVENT_PAUSED, session_id, ESP_OK);
    }
}

static void handle_resume()
{
    uint32_t session_id = 0;

    xSemaphoreTake(s_state.lock, portMAX_DELAY);
    session_id = s_state.active_session_id;
    xSemaphoreGive(s_state.lock);
    if (session_id == 0) {
        return;
    }

    if (s_state.himax.resume() == ESP_OK) {
        set_state(session_id, true, false, ESP_OK);
        emit_event(AUDIO_SESSION_EVENT_PLAYING, session_id, ESP_OK);
    }
}

static void worker_task(void *arg)
{
    (void)arg;

    for (;;) {
        Command cmd = {};
        if (xQueueReceive(s_state.command_queue, &cmd, portMAX_DELAY) != pdTRUE) {
            continue;
        }

        switch (cmd.type) {
        case CommandType::Start:
            handle_start(cmd);
            break;
        case CommandType::Stop:
            handle_stop();
            break;
        case CommandType::Pause:
            handle_pause();
            break;
        case CommandType::Resume:
            handle_resume();
            break;
        }

        free(cmd.text);
    }
}
} // namespace

extern "C" esp_err_t audio_session_init(void)
{
    if (s_state.initialized) {
        return ESP_OK;
    }

    s_state.lock = xSemaphoreCreateMutex();
    s_state.command_queue = xQueueCreate(8, sizeof(Command));
    if (!s_state.lock || !s_state.command_queue) {
        return ESP_ERR_NO_MEM;
    }

    if (!s_state.player.init(PAYLOAD_SIZE)) {
        return ESP_FAIL;
    }

    if (!s_state.himax.init(&s_state.player)) {
        return ESP_FAIL;
    }

    if (xTaskCreate(worker_task, "audio_session", 6144, nullptr, 5, &s_state.worker) != pdPASS) {
        return ESP_ERR_NO_MEM;
    }

    s_state.initialized = true;
    ESP_LOGI(TAG, "audio session initialized");
    return ESP_OK;
}

extern "C" void audio_session_register_callback(audio_session_event_cb_t cb, void *user_ctx)
{
    s_state.callback = cb;
    s_state.callback_ctx = user_ctx;
}

extern "C" esp_err_t audio_session_start_text(const char *text, uint32_t *out_session_id)
{
    uint32_t session_id = 0;
    Command cmd = {};
    char *copy = NULL;

    ESP_RETURN_ON_FALSE(s_state.initialized, ESP_ERR_INVALID_STATE, TAG, "audio session not initialized");
    ESP_RETURN_ON_FALSE(text != NULL, ESP_ERR_INVALID_ARG, TAG, "text is NULL");

    copy = strdup(text);
    if (!copy) {
        return ESP_ERR_NO_MEM;
    }

    xSemaphoreTake(s_state.lock, portMAX_DELAY);
    session_id = s_state.next_session_id++;
    if (s_state.next_session_id == 0) {
        s_state.next_session_id = 1;
    }
    xSemaphoreGive(s_state.lock);

    cmd.type = CommandType::Start;
    cmd.session_id = session_id;
    cmd.text = copy;

    if (xQueueSend(s_state.command_queue, &cmd, 0) != pdTRUE) {
        free(copy);
        return ESP_ERR_TIMEOUT;
    }

    if (out_session_id) {
        *out_session_id = session_id;
    }

    return ESP_OK;
}

extern "C" esp_err_t audio_session_stop(void)
{
    Command cmd = {.type = CommandType::Stop, .session_id = 0, .text = nullptr};

    ESP_RETURN_ON_FALSE(s_state.initialized, ESP_ERR_INVALID_STATE, TAG, "audio session not initialized");
    return xQueueSend(s_state.command_queue, &cmd, 0) == pdTRUE ? ESP_OK : ESP_ERR_TIMEOUT;
}

extern "C" esp_err_t audio_session_pause(void)
{
    Command cmd = {.type = CommandType::Pause, .session_id = 0, .text = nullptr};

    ESP_RETURN_ON_FALSE(s_state.initialized, ESP_ERR_INVALID_STATE, TAG, "audio session not initialized");
    return xQueueSend(s_state.command_queue, &cmd, 0) == pdTRUE ? ESP_OK : ESP_ERR_TIMEOUT;
}

extern "C" esp_err_t audio_session_resume(void)
{
    Command cmd = {.type = CommandType::Resume, .session_id = 0, .text = nullptr};

    ESP_RETURN_ON_FALSE(s_state.initialized, ESP_ERR_INVALID_STATE, TAG, "audio session not initialized");
    return xQueueSend(s_state.command_queue, &cmd, 0) == pdTRUE ? ESP_OK : ESP_ERR_TIMEOUT;
}

extern "C" esp_err_t audio_session_set_volume(int volume, int *out_volume_set)
{
    int applied = 0;

    ESP_RETURN_ON_FALSE(s_state.initialized, ESP_ERR_INVALID_STATE, TAG, "audio session not initialized");
    if (!s_state.player.setVolume(volume, &applied)) {
        if (out_volume_set) {
            *out_volume_set = applied;
        }
        return ESP_FAIL;
    }

    if (out_volume_set) {
        *out_volume_set = applied;
    }

    return ESP_OK;
}

extern "C" int audio_session_get_volume(void)
{
    if (!s_state.initialized) {
        return 30;
    }

    return s_state.player.getVolume();
}

extern "C" bool audio_session_is_muted(void)
{
    return audio_session_get_volume() <= 0;
}

extern "C" void audio_session_get_metrics(audio_session_metrics_t *out_metrics)
{
    if (!out_metrics) {
        return;
    }

    memset(out_metrics, 0, sizeof(*out_metrics));
    xSemaphoreTake(s_state.lock, portMAX_DELAY);
    out_metrics->active_session_id = s_state.active_session_id;
    out_metrics->queue_depth = s_state.command_queue ? uxQueueMessagesWaiting(s_state.command_queue) : 0;
    out_metrics->active = s_state.active;
    out_metrics->paused = s_state.paused;
    out_metrics->last_error = s_state.last_error;
    xSemaphoreGive(s_state.lock);
}

extern "C" void audio_session_notify_playing(void)
{
    uint32_t session_id = 0;

    if (!s_state.initialized || !s_state.lock) {
        return;
    }

    xSemaphoreTake(s_state.lock, portMAX_DELAY);
    session_id = s_state.active_session_id;
    s_state.active = session_id != 0;
    s_state.paused = false;
    xSemaphoreGive(s_state.lock);

    if (session_id != 0) {
        AUDIO_DIAG_LOGI("bird_timing stage=audio_session_notify_playing ts_us=%llu session=%u",
                        (unsigned long long)esp_timer_get_time(),
                        (unsigned)session_id);
        emit_event(AUDIO_SESSION_EVENT_PLAYING, session_id, ESP_OK);
    }
}

extern "C" void audio_session_notify_finished(void)
{
    uint32_t session_id = 0;

    if (!s_state.initialized || !s_state.lock) {
        return;
    }

    xSemaphoreTake(s_state.lock, portMAX_DELAY);
    session_id = s_state.active_session_id;
    s_state.active_session_id = 0;
    s_state.active = false;
    s_state.paused = false;
    s_state.last_error = ESP_OK;
    xSemaphoreGive(s_state.lock);

    if (session_id != 0) {
        emit_event(AUDIO_SESSION_EVENT_FINISHED, session_id, ESP_OK);
    }
}

extern "C" void audio_session_notify_error(esp_err_t error)
{
    uint32_t session_id = 0;

    if (!s_state.initialized || !s_state.lock) {
        return;
    }

    xSemaphoreTake(s_state.lock, portMAX_DELAY);
    session_id = s_state.active_session_id;
    s_state.active_session_id = 0;
    s_state.active = false;
    s_state.paused = false;
    s_state.last_error = error;
    xSemaphoreGive(s_state.lock);

    if (session_id != 0) {
        emit_event(AUDIO_SESSION_EVENT_ERROR, session_id, error);
    }
}
