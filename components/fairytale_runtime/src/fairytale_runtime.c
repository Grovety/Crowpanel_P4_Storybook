#include "fairytale_runtime.h"

#include <stdbool.h>

#include "esp_event.h"
#include "esp_check.h"
#include "esp_heap_caps.h"
#include "esp_ldo_regulator.h"
#include "esp_log.h"
#include "esp_netif.h"

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "bsp/display.h"
#include "audio_session.h"
#include "media_loader_service.h"
#include "settings_store.h"
#include "softap_provisioning.h"
#include "story_coordinator.h"
#include "ui_dispatch.h"

static const char *TAG = "fairytale_runtime";
static const int kDefaultVolume = 60;
static const int kDefaultBrightness = 100;
static const int kMinBrightness = 10;
static TaskHandle_t s_diag_task = NULL;
static esp_ldo_channel_handle_t s_wireless_ldo4 = NULL;
static bool s_initialized = false;

static esp_err_t init_network_base(void)
{
    esp_err_t err = esp_netif_init();
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        return err;
    }

    err = esp_event_loop_create_default();
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        return err;
    }

    return ESP_OK;
}

static void diag_task(void *arg)
{
    audio_session_metrics_t metrics = {0};
    uint32_t last_session_id = 0;
    uint32_t last_dropped = 0;
    bool last_active = false;
    esp_err_t last_error = ESP_OK;

    (void)arg;

    for (;;) {
        audio_session_get_metrics(&metrics);
        if (metrics.active != last_active ||
            metrics.active_session_id != last_session_id ||
            metrics.dropped_chunks != last_dropped ||
            metrics.last_error != last_error) {
            ESP_LOGD(TAG,
                     "diag: heap=%u spiram=%u audio_active=%d session=%lu ready=%u played=%u dropped=%u stale=%u paused=%d q=%u err=%s",
                     (unsigned)heap_caps_get_free_size(MALLOC_CAP_8BIT),
                     (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM),
                     (int)metrics.active,
                     (unsigned long)metrics.active_session_id,
                     (unsigned)metrics.ready_chunks,
                     (unsigned)metrics.played_chunks,
                     (unsigned)metrics.dropped_chunks,
                     (unsigned)metrics.stale_chunks,
                     (int)metrics.paused,
                     (unsigned)metrics.queue_depth,
                     esp_err_to_name(metrics.last_error));
            last_active = metrics.active;
            last_session_id = metrics.active_session_id;
            last_dropped = metrics.dropped_chunks;
            last_error = metrics.last_error;
        }
        vTaskDelay(pdMS_TO_TICKS(15000));
    }
}

static esp_err_t enable_wireless_slot_power(void)
{
    esp_ldo_channel_config_t ldo4_cfg = {
        .chan_id = 4,
        .voltage_mv = 3300,
    };

    if (s_wireless_ldo4) {
        return ESP_OK;
    }

    ESP_RETURN_ON_ERROR(esp_ldo_acquire_channel(&ldo4_cfg, &s_wireless_ldo4), TAG, "failed to enable LDO4");
    vTaskDelay(pdMS_TO_TICKS(200));
    return ESP_OK;
}

static esp_err_t apply_persisted_settings(void)
{
    int32_t volume = kDefaultVolume;
    int32_t brightness = kDefaultBrightness;
    int applied_volume = kDefaultVolume;
    bool found = false;
    esp_err_t err = settings_store_get_volume(&volume, &found);
    if (err != ESP_OK) {
        return err;
    }

    if (!found) {
        volume = kDefaultVolume;
    }

    err = audio_session_set_volume((int)volume, &applied_volume);
    if (err != ESP_OK) {
        return err;
    }

    found = false;
    err = settings_store_get_display_brightness(&brightness, &found);
    if (err != ESP_OK) {
        return err;
    }

    if (!found) {
        brightness = kDefaultBrightness;
    }

    if (brightness < kMinBrightness) {
        brightness = kMinBrightness;
    }

    return bsp_display_brightness_set((int)brightness);
}

esp_err_t fairytale_runtime_init(void)
{
    if (s_initialized) {
        return ESP_OK;
    }

    ESP_RETURN_ON_ERROR(enable_wireless_slot_power(), TAG, "wireless slot power failed");
    ESP_RETURN_ON_ERROR(init_network_base(), TAG, "network base init failed");
    ESP_RETURN_ON_ERROR(settings_store_init(), TAG, "settings store init failed");
    ESP_RETURN_ON_ERROR(softap_provisioning_init(), TAG, "softap provisioning init failed");
    ESP_RETURN_ON_ERROR(ui_dispatch_init(), TAG, "ui dispatch init failed");
    ESP_RETURN_ON_ERROR(media_loader_service_init(), TAG, "media loader init failed");
    ESP_RETURN_ON_ERROR(audio_session_init(), TAG, "audio session init failed");
    ESP_RETURN_ON_ERROR(apply_persisted_settings(), TAG, "apply persisted settings failed");
    audio_session_register_callback(story_coordinator_handle_audio_event, NULL);

    if (!s_diag_task) {
        if (xTaskCreate(diag_task, "diag_monitor", 4096, NULL, 1, &s_diag_task) != pdPASS) {
            return ESP_ERR_NO_MEM;
        }
    }

    s_initialized = true;
    ESP_LOGI(TAG, "runtime initialized");
    return ESP_OK;
}
