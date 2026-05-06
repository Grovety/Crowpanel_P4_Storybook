#pragma once

#include <stddef.h>
#include <stdint.h>

#include "esp_codec_dev.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#include "fifo_ringbuf.h"

class AudioPlayerP4
{
public:
    bool init(size_t frame_size);
    bool write(const uint8_t *data, size_t bytes, TickType_t ticks_to_wait);
    bool isOn() const;
    bool enable();
    bool disable();
    bool pause();
    bool resume();
    bool stop();
    bool setVolume(int volume, int *out_volume = nullptr);
    int getVolume() const;

private:
    static void controlTask(void *arg);
    static void playTask(void *arg);
    bool ensureSpeakerOpenLocked();
    bool ensureSpeakerClosedLocked();
    bool syncMuteStateLocked();
    bool syncMuteState();

private:
    static constexpr char TAG[] = "AudioPlayerP4";
    static constexpr EventBits_t STATUS_ON = BIT0;
    static constexpr EventBits_t STATUS_PLAYING = BIT1;
    static constexpr EventBits_t STATUS_PAUSED = BIT2;
    static constexpr size_t kRingBufferSize = 50;
    static constexpr size_t kPlaybackStartThreshold = 20;
    static constexpr uint8_t kPlaybackStopEmptyPolls = 4;

    fifo_ringbuf_t *audio_buffer_ = nullptr;
    esp_codec_dev_handle_t speaker_ = nullptr;
    EventGroupHandle_t status_ = nullptr;
    SemaphoreHandle_t speaker_lock_ = nullptr;
    TaskHandle_t control_task_ = nullptr;
    TaskHandle_t play_task_ = nullptr;
    size_t frame_size_ = 0;
    esp_codec_dev_sample_info_t speaker_format_ = {};
    bool speaker_open_ = false;
    int volume_ = 30;
};
