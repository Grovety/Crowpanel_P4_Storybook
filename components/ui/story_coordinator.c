#include "story_coordinator.h"

#include <stdlib.h>
#include <string.h>

#include "sdkconfig.h"
#include "esp_log.h"
#include "esp_timer.h"

#if defined __has_include
#if __has_include("lvgl.h")
#include "lvgl.h"
#elif __has_include("lvgl/lvgl.h")
#include "lvgl/lvgl.h"
#else
#include "lvgl.h"
#endif
#else
#include "lvgl.h"
#endif

#include "story_presenter.h"
#include "ui_dispatch.h"

#define STORY_INTRO_DELAY_MS 2000U
#define STORY_OUTRO_DELAY_MS 1000U

typedef enum
{
    STORY_AUDIO_ROLE_NONE = 0,
    STORY_AUDIO_ROLE_INTRO,
    STORY_AUDIO_ROLE_SCENE,
    STORY_AUDIO_ROLE_OUTRO,
} story_audio_role_t;

typedef enum
{
    STORY_RESTART_MODE_WITH_INTRO = 0,
    STORY_RESTART_MODE_SKIP_INTRO,
} story_restart_mode_t;

static const char *TAG = "story_coord";

static story_engine_t s_engine;
static bool s_started = false;
static lv_timer_t *s_intro_timer = NULL;
static lv_timer_t *s_outro_timer = NULL;
static uint32_t s_active_audio_session_id = 0;
static story_audio_role_t s_audio_role = STORY_AUDIO_ROLE_NONE;

#if CONFIG_FAIRYTALE_VERBOSE_RUNTIME_LOGS
#define STORY_COORD_DIAG_LOGI(...) ESP_LOGI(TAG, __VA_ARGS__)
#else
#define STORY_COORD_DIAG_LOGI(...) do { } while (0)
#endif

static void story_coordinator_cancel_timer(lv_timer_t **timer)
{
    if (*timer) {
        lv_timer_del(*timer);
        *timer = NULL;
    }
}

static void story_coordinator_cancel_timers(void)
{
    story_coordinator_cancel_timer(&s_intro_timer);
    story_coordinator_cancel_timer(&s_outro_timer);
}

static void story_coordinator_stop_audio(void)
{
    s_active_audio_session_id = 0;
    s_audio_role = STORY_AUDIO_ROLE_NONE;
    (void)audio_session_stop();
    story_presenter_set_audio_phase(STORY_PRESENTER_AUDIO_PHASE_IDLE);
}

static void story_coordinator_refresh_model(story_view_model_t *model)
{
    story_engine_build_view_model(&s_engine, model);
}

static void story_coordinator_handle_audio_completion(story_audio_role_t role, bool had_error)
{
    story_view_model_t model = {0};

    if (had_error) {
        ESP_LOGW(TAG, "audio session finished with error, continuing flow");
    }

    switch (role) {
    case STORY_AUDIO_ROLE_INTRO:
        story_engine_set_phase(&s_engine, STORY_PHASE_SCENE);
        story_coordinator_refresh_model(&model);
        story_presenter_start_open(&model);
        break;

    case STORY_AUDIO_ROLE_SCENE:
        story_coordinator_refresh_model(&model);
        if (model.is_final) {
            story_presenter_start_close();
        } else {
            story_engine_set_phase(&s_engine, STORY_PHASE_CHOICE);
            story_coordinator_refresh_model(&model);
            story_presenter_show_choices(&model);
        }
        break;

    case STORY_AUDIO_ROLE_OUTRO:
        story_engine_set_phase(&s_engine, STORY_PHASE_COMPLETE);
        story_presenter_show_cloud();
        break;

    case STORY_AUDIO_ROLE_NONE:
    default:
        break;
    }
}

static void story_coordinator_start_audio_text(const char *text, story_audio_role_t role)
{
    uint32_t session_id = 0;

    s_active_audio_session_id = 0;
    s_audio_role = role;

    if (!text || text[0] == '\0') {
        story_coordinator_handle_audio_completion(role, false);
        return;
    }

    if (audio_session_start_text(text, &session_id) != ESP_OK) {
        ESP_LOGW(TAG, "failed to start audio session for role=%d", (int)role);
        story_coordinator_handle_audio_completion(role, true);
        return;
    }

    s_active_audio_session_id = session_id;
}

static void story_coordinator_start_intro_timer_cb(lv_timer_t *timer)
{
    story_view_model_t model = {0};

    if (s_intro_timer == timer) {
        s_intro_timer = NULL;
    }

    story_engine_set_phase(&s_engine, STORY_PHASE_INTRO);
    story_coordinator_refresh_model(&model);
    story_coordinator_start_audio_text(model.speech_text, STORY_AUDIO_ROLE_INTRO);
}

static void story_coordinator_start_outro_timer_cb(lv_timer_t *timer)
{
    story_view_model_t model = {0};

    if (s_outro_timer == timer) {
        s_outro_timer = NULL;
    }

    story_engine_set_phase(&s_engine, STORY_PHASE_OUTRO);
    story_coordinator_refresh_model(&model);
    story_coordinator_start_audio_text(model.speech_text, STORY_AUDIO_ROLE_OUTRO);
}

static void story_coordinator_schedule_intro(void)
{
    story_coordinator_cancel_timer(&s_intro_timer);
    s_intro_timer = lv_timer_create(story_coordinator_start_intro_timer_cb, STORY_INTRO_DELAY_MS, NULL);
    if (s_intro_timer) {
        lv_timer_set_repeat_count(s_intro_timer, 1);
    }
}

static void story_coordinator_schedule_outro(void)
{
    story_coordinator_cancel_timer(&s_outro_timer);
    s_outro_timer = lv_timer_create(story_coordinator_start_outro_timer_cb, STORY_OUTRO_DELAY_MS, NULL);
    if (s_outro_timer) {
        lv_timer_set_repeat_count(s_outro_timer, 1);
    }
}

static void story_coordinator_restart_story(story_restart_mode_t mode)
{
    story_action_t action = {
        .type = STORY_ACTION_RESTART_STORY,
    };
    story_view_model_t model = {0};

    story_coordinator_cancel_timers();
    story_coordinator_stop_audio();
    story_engine_apply(&s_engine, &action);
    story_presenter_reset_story();
    story_presenter_set_audio_phase(STORY_PRESENTER_AUDIO_PHASE_IDLE);

    if (mode == STORY_RESTART_MODE_WITH_INTRO) {
        story_coordinator_schedule_intro();
        return;
    }

    story_engine_set_phase(&s_engine, STORY_PHASE_SCENE);
    story_coordinator_refresh_model(&model);
    story_presenter_start_open(&model);
}

static void story_coordinator_on_scene_image_ready(void *user_ctx)
{
    story_view_model_t model = {0};

    (void)user_ctx;

    story_engine_set_phase(&s_engine, STORY_PHASE_SCENE);
    story_coordinator_refresh_model(&model);
    story_coordinator_start_audio_text(model.speech_text, STORY_AUDIO_ROLE_SCENE);
}

static void story_coordinator_on_choice_selected(int choice_index, void *user_ctx)
{
    story_action_t action = {
        .type = choice_index == 1 ? STORY_ACTION_CHOOSE_1 : STORY_ACTION_CHOOSE_2,
    };
    story_view_model_t model = {0};

    (void)user_ctx;

    story_coordinator_cancel_timers();
    story_coordinator_stop_audio();
    story_engine_apply(&s_engine, &action);
    story_engine_set_phase(&s_engine, STORY_PHASE_SCENE);
    story_coordinator_refresh_model(&model);
    story_presenter_start_swipe(&model);
}

static void story_coordinator_on_close_finished(void *user_ctx)
{
    (void)user_ctx;
    story_coordinator_schedule_outro();
}

static void story_coordinator_on_restart_requested(void *user_ctx)
{
    (void)user_ctx;
    story_coordinator_restart_story(STORY_RESTART_MODE_SKIP_INTRO);
}

void story_coordinator_init(void)
{
    story_presenter_callbacks_t callbacks = {
        .scene_image_ready = story_coordinator_on_scene_image_ready,
        .choice_selected = story_coordinator_on_choice_selected,
        .close_finished = story_coordinator_on_close_finished,
        .restart_requested = story_coordinator_on_restart_requested,
        .user_ctx = NULL,
    };

    story_engine_init(&s_engine);
    story_presenter_init(&callbacks);
    story_coordinator_cancel_timers();
    s_active_audio_session_id = 0;
    s_audio_role = STORY_AUDIO_ROLE_NONE;
    s_started = false;
}

void story_coordinator_reset(void)
{
    story_coordinator_cancel_timers();
    story_coordinator_stop_audio();
    story_engine_init(&s_engine);
    story_presenter_reset_state();
    story_presenter_set_audio_phase(STORY_PRESENTER_AUDIO_PHASE_IDLE);
    s_started = false;
}

void story_coordinator_start(void)
{
    if (s_started) {
        return;
    }

    s_started = true;
    story_coordinator_restart_story(STORY_RESTART_MODE_WITH_INTRO);
}

bool story_coordinator_is_action_allowed(story_action_type_t action_type)
{
    switch (action_type) {
    case STORY_ACTION_CHOOSE_1:
    case STORY_ACTION_CHOOSE_2:
        return s_engine.state.phase == STORY_PHASE_CHOICE;
    case STORY_ACTION_START_STORY:
    case STORY_ACTION_RESTART_STORY:
    default:
        return true;
    }
}

void story_coordinator_handle_action(const story_action_t *action)
{
    story_view_model_t model = {0};

    if (!action) {
        return;
    }

    switch (action->type) {
    case STORY_ACTION_START_STORY:
    case STORY_ACTION_RESTART_STORY:
        story_coordinator_restart_story(STORY_RESTART_MODE_WITH_INTRO);
        break;

    case STORY_ACTION_CHOOSE_1:
    case STORY_ACTION_CHOOSE_2:
        if (!story_coordinator_is_action_allowed(action->type)) {
            return;
        }

        story_coordinator_cancel_timers();
        story_coordinator_stop_audio();
        story_engine_apply(&s_engine, action);
        story_engine_set_phase(&s_engine, STORY_PHASE_SCENE);
        story_coordinator_refresh_model(&model);
        story_presenter_start_swipe(&model);
        break;
    }
}

static void story_coordinator_audio_event_on_ui_thread(void *ctx)
{
    audio_session_event_ctx_t *event = (audio_session_event_ctx_t *)ctx;
    story_audio_role_t completed_role = s_audio_role;

    if (!event) {
        return;
    }

    if (s_active_audio_session_id != 0 &&
        event->session_id != 0 &&
        event->session_id != s_active_audio_session_id) {
        return;
    }

    switch (event->event) {
    case AUDIO_SESSION_EVENT_BUFFERING:
        story_presenter_set_audio_phase(STORY_PRESENTER_AUDIO_PHASE_BUFFERING);
        break;

    case AUDIO_SESSION_EVENT_PLAYING:
        STORY_COORD_DIAG_LOGI("bird_timing stage=story_coord_playing_ui ts_us=%llu session=%u active_session=%u role=%u",
                              (unsigned long long)esp_timer_get_time(),
                              (unsigned)event->session_id,
                              (unsigned)s_active_audio_session_id,
                              (unsigned)completed_role);
        /* TALK_LOOP is switched by the low-latency playback hook in ui.c.
         * Keeping PLAYING on ui_dispatch adds ~2s of avoidable delay before
         * the bird enters its loop animation. */
        break;

    case AUDIO_SESSION_EVENT_PAUSED:
        story_presenter_set_audio_phase(STORY_PRESENTER_AUDIO_PHASE_IDLE);
        break;

    case AUDIO_SESSION_EVENT_STOPPED:
        story_presenter_set_audio_phase(STORY_PRESENTER_AUDIO_PHASE_IDLE);
        s_active_audio_session_id = 0;
        s_audio_role = STORY_AUDIO_ROLE_NONE;
        break;

    case AUDIO_SESSION_EVENT_FINISHED:
        story_presenter_set_audio_phase(STORY_PRESENTER_AUDIO_PHASE_IDLE);
        s_active_audio_session_id = 0;
        s_audio_role = STORY_AUDIO_ROLE_NONE;
        story_coordinator_handle_audio_completion(completed_role, false);
        break;

    case AUDIO_SESSION_EVENT_ERROR:
        story_presenter_set_audio_phase(STORY_PRESENTER_AUDIO_PHASE_IDLE);
        s_active_audio_session_id = 0;
        s_audio_role = STORY_AUDIO_ROLE_NONE;
        story_coordinator_handle_audio_completion(completed_role, true);
        break;
    }
}

static void story_coordinator_free_audio_event(void *ctx)
{
    free(ctx);
}

void story_coordinator_handle_audio_event(const audio_session_event_ctx_t *event, void *user_ctx)
{
    audio_session_event_ctx_t *copy = NULL;

    (void)user_ctx;

    if (!event || !ui_dispatch_is_ready()) {
        return;
    }

    copy = malloc(sizeof(*copy));
    if (!copy) {
        return;
    }

    *copy = *event;
    (void)ui_dispatch_post(story_coordinator_audio_event_on_ui_thread,
                           copy,
                           story_coordinator_free_audio_event,
                           true,
                           0);
}
