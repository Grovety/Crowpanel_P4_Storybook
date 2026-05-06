#include <stdlib.h>
#include <string.h>

#include "sdkconfig.h"
#include "esp_log.h"
#include "esp_timer.h"

#include "audio_player_p4.h"
#include "bsp/esp-bsp.h"

extern "C" void ui_story_bird_talk_anim_start(void);
extern "C" void ui_story_bird_talk_anim_stop(void);
extern "C" void ui_notify_audio_playback_finished(void);
extern "C" void audio_session_notify_playing(void);
extern "C" void audio_session_notify_finished(void);

namespace {
constexpr uint32_t kSampleRate = 16000;
constexpr uint8_t kBitsPerSample = 16;
constexpr uint8_t kChannels = 2;
constexpr int kVolume = 30;
constexpr int kMinVolume = 0;
constexpr int kMaxVolume = 100;
}

constexpr char AudioPlayerP4::TAG[];

#if CONFIG_FAIRYTALE_VERBOSE_RUNTIME_LOGS
#define AUDIO_PLAYER_DIAG_LOGI(...) ESP_LOGI(TAG, __VA_ARGS__)
#else
#define AUDIO_PLAYER_DIAG_LOGI(...) do { } while (0)
#endif

bool AudioPlayerP4::init(size_t frame_size)
{
    frame_size_ = frame_size;
    audio_buffer_ = fifo_ringbuf_init(kRingBufferSize, frame_size_);
    if (!audio_buffer_) {
        ESP_LOGE(TAG, "Failed to create audio ring buffer");
        return false;
    }

    speaker_ = bsp_audio_codec_speaker_init();
    if (!speaker_) {
        ESP_LOGE(TAG, "Failed to init speaker codec");
        return false;
    }

    speaker_format_ = {
        .bits_per_sample = kBitsPerSample,
        .channel = kChannels,
        .channel_mask = 0,
        .sample_rate = kSampleRate,
        .mclk_multiple = 0,
    };
    if (esp_codec_dev_open(speaker_, &speaker_format_) != ESP_CODEC_DEV_OK) {
        ESP_LOGE(TAG, "Failed to open speaker codec");
        return false;
    }
    speaker_open_ = true;

    speaker_lock_ = xSemaphoreCreateMutex();
    if (!speaker_lock_) {
        ESP_LOGE(TAG, "Failed to create speaker mutex");
        return false;
    }

    volume_ = kVolume;
    esp_codec_dev_set_out_vol(speaker_, volume_);

    status_ = xEventGroupCreate();
    if (!status_) {
        ESP_LOGE(TAG, "Failed to create audio status bits");
        return false;
    }
    xEventGroupClearBits(status_, STATUS_ON | STATUS_PLAYING | STATUS_PAUSED);
    syncMuteState();

    if (xTaskCreate(controlTask, "audio_ctrl_p4", 4096, this, 4, &control_task_) != pdPASS) {
        ESP_LOGE(TAG, "Failed to create audio control task");
        return false;
    }
    if (xTaskCreate(playTask, "audio_play_p4", 6144, this, 4, &play_task_) != pdPASS) {
        ESP_LOGE(TAG, "Failed to create audio play task");
        return false;
    }

    return true;
}

bool AudioPlayerP4::write(const uint8_t *data, size_t bytes, TickType_t ticks_to_wait)
{
    if (!audio_buffer_ || !data || bytes == 0) {
        return false;
    }
    return fifo_ringbuf_write(audio_buffer_, data, bytes, ticks_to_wait) == bytes;
}

bool AudioPlayerP4::isOn() const
{
    return status_ && (xEventGroupGetBits(status_) & STATUS_ON);
}

bool AudioPlayerP4::enable()
{
    if (!status_ || !speaker_) {
        return false;
    }
    if (xEventGroupGetBits(status_) & STATUS_ON) {
        return true;
    }

    xEventGroupSetBits(status_, STATUS_ON);
    syncMuteState();
    return true;
}

bool AudioPlayerP4::disable()
{
    if (!status_ || !speaker_) {
        return false;
    }
    if (!(xEventGroupGetBits(status_) & STATUS_ON)) {
        return true;
    }

    xEventGroupClearBits(status_, STATUS_ON | STATUS_PLAYING | STATUS_PAUSED);
    syncMuteState();
    return true;
}

bool AudioPlayerP4::pause()
{
    if (!status_ || !speaker_) {
        return false;
    }

    EventBits_t bits = xEventGroupGetBits(status_);
    if (!(bits & STATUS_PLAYING)) {
        return false;
    }

    xEventGroupClearBits(status_, STATUS_PLAYING);
    xEventGroupSetBits(status_, STATUS_PAUSED);
    syncMuteState();
    return true;
}

bool AudioPlayerP4::resume()
{
    if (!status_ || !speaker_) {
        return false;
    }

    EventBits_t bits = xEventGroupGetBits(status_);
    if (!(bits & STATUS_PAUSED)) {
        return false;
    }

    xEventGroupClearBits(status_, STATUS_PAUSED);
    xEventGroupSetBits(status_, STATUS_PLAYING | STATUS_ON);
    syncMuteState();
    ui_story_bird_talk_anim_start();
    audio_session_notify_playing();
    return true;
}

bool AudioPlayerP4::stop()
{
    if (!audio_buffer_ || !status_) {
        return false;
    }

    fifo_ringbuf_reset(audio_buffer_);
    disable();
    ui_story_bird_talk_anim_stop();
    return true;
}

bool AudioPlayerP4::setVolume(int volume, int *out_volume)
{
    int clamped = volume;
    bool ok = true;

    if (clamped < kMinVolume) {
        clamped = kMinVolume;
    } else if (clamped > kMaxVolume) {
        clamped = kMaxVolume;
    }

    if (!speaker_) {
        volume_ = clamped;
        if (out_volume) {
            *out_volume = volume_;
        }
        return false;
    }

    if (!speaker_lock_ || xSemaphoreTake(speaker_lock_, portMAX_DELAY) != pdTRUE) {
        if (out_volume) {
            *out_volume = volume_;
        }
        return false;
    }

    volume_ = clamped;

    ok = ensureSpeakerOpenLocked();
    if (ok && esp_codec_dev_set_out_vol(speaker_, volume_) != ESP_CODEC_DEV_OK) {
        ok = false;
    }
    if (ok) {
        ok = syncMuteStateLocked();
    }

    xSemaphoreGive(speaker_lock_);

    if (out_volume) {
        *out_volume = volume_;
    }
    return ok;
}

int AudioPlayerP4::getVolume() const
{
    return volume_;
}

bool AudioPlayerP4::ensureSpeakerOpenLocked()
{
    if (!speaker_) {
        return false;
    }

    if (speaker_open_) {
        return true;
    }

    if (esp_codec_dev_open(speaker_, &speaker_format_) != ESP_CODEC_DEV_OK) {
        return false;
    }

    speaker_open_ = true;
    return esp_codec_dev_set_out_vol(speaker_, volume_) == ESP_CODEC_DEV_OK;
}

bool AudioPlayerP4::ensureSpeakerClosedLocked()
{
    if (!speaker_) {
        return false;
    }

    if (!speaker_open_) {
        return true;
    }

    if (esp_codec_dev_close(speaker_) != ESP_CODEC_DEV_OK) {
        return false;
    }

    speaker_open_ = false;
    return true;
}

bool AudioPlayerP4::syncMuteStateLocked()
{
    EventBits_t bits = 0;
    bool should_mute = true;

    if (!speaker_) {
        return false;
    }

    if (status_) {
        bits = xEventGroupGetBits(status_);
        should_mute = ((bits & STATUS_ON) == 0) || ((bits & STATUS_PAUSED) != 0) || volume_ <= kMinVolume;
    }

    if (!ensureSpeakerOpenLocked()) {
        return false;
    }

    if (volume_ <= kMinVolume && esp_codec_dev_set_out_vol(speaker_, 0) != ESP_CODEC_DEV_OK) {
        return false;
    }

    return esp_codec_dev_set_out_mute(speaker_, should_mute) == ESP_CODEC_DEV_OK;
}

bool AudioPlayerP4::syncMuteState()
{
    bool ok = false;

    if (!speaker_lock_ || xSemaphoreTake(speaker_lock_, portMAX_DELAY) != pdTRUE) {
        return false;
    }

    ok = syncMuteStateLocked();
    xSemaphoreGive(speaker_lock_);
    return ok;
}

void AudioPlayerP4::controlTask(void *arg)
{
    auto *player = static_cast<AudioPlayerP4 *>(arg);
    uint8_t empty_polls = 0;

    for (;;) {
        EventBits_t bits = xEventGroupGetBits(player->status_);

        if (!(bits & STATUS_ON)) {
            empty_polls = 0;
            if (fifo_ringbuf_size(player->audio_buffer_) > kPlaybackStartThreshold) {
                ESP_LOGI(TAG, "Starting playback");
                AUDIO_PLAYER_DIAG_LOGI("bird_timing stage=audio_player_start_playback ts_us=%llu buffered=%u threshold=%u",
                                       (unsigned long long)esp_timer_get_time(),
                                       (unsigned)fifo_ringbuf_size(player->audio_buffer_),
                                       (unsigned)kPlaybackStartThreshold);
                player->enable();
                xEventGroupClearBits(player->status_, STATUS_PAUSED);
                xEventGroupSetBits(player->status_, STATUS_PLAYING);
                ui_story_bird_talk_anim_start();
                audio_session_notify_playing();
            }
        } else if (bits & STATUS_PAUSED) {
            empty_polls = 0;
        } else if (fifo_ringbuf_empty(player->audio_buffer_)) {
            if (empty_polls < kPlaybackStopEmptyPolls) {
                empty_polls++;
            }
            if (empty_polls >= kPlaybackStopEmptyPolls) {
                ESP_LOGI(TAG, "Stopping playback");
                player->disable();
                ui_story_bird_talk_anim_stop();
                audio_session_notify_finished();
                ui_notify_audio_playback_finished();
                empty_polls = 0;
            }
        } else {
            empty_polls = 0;
        }

        vTaskDelay(pdMS_TO_TICKS(100));
    }
}

void AudioPlayerP4::playTask(void *arg)
{
    auto *player = static_cast<AudioPlayerP4 *>(arg);
    auto *mono_buffer = static_cast<uint8_t *>(malloc(player->frame_size_));
    auto *stereo_buffer = static_cast<uint8_t *>(malloc(player->frame_size_ * 2));

    if (!mono_buffer || !stereo_buffer) {
        ESP_LOGE(TAG, "Failed to allocate playback buffers");
        free(mono_buffer);
        free(stereo_buffer);
        vTaskDelete(nullptr);
        return;
    }

    while (true) {
        xEventGroupWaitBits(player->status_, STATUS_PLAYING, pdFALSE, pdFALSE, pdMS_TO_TICKS(100));

        if (!(xEventGroupGetBits(player->status_) & STATUS_PLAYING)) {
            continue;
        }

        size_t read = fifo_ringbuf_read(player->audio_buffer_, mono_buffer, player->frame_size_, pdMS_TO_TICKS(100));
        if (!read) {
            continue;
        }

        size_t sample_count = read / sizeof(int16_t);
        auto *src = reinterpret_cast<int16_t *>(mono_buffer);
        auto *dst = reinterpret_cast<int16_t *>(stereo_buffer);
        for (size_t i = 0; i < sample_count; ++i) {
            dst[2 * i] = src[i];
            dst[2 * i + 1] = src[i];
        }

        size_t stereo_bytes = sample_count * sizeof(int16_t) * 2;
        if (stereo_bytes > 0) {
            if (player->speaker_lock_ && xSemaphoreTake(player->speaker_lock_, portMAX_DELAY) == pdTRUE) {
                if (player->speaker_open_) {
                    if (player->volume_ <= kMinVolume) {
                        memset(stereo_buffer, 0, stereo_bytes);
                    }
                    esp_codec_dev_write(player->speaker_, stereo_buffer, static_cast<int>(stereo_bytes));
                }
                xSemaphoreGive(player->speaker_lock_);
            }
        }
    }
}
