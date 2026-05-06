#include "ui.h"

#include "esp_err.h"
#include "esp_log.h"
#include "audio_session.h"
#include "settings_store.h"
#include "softap_provisioning.h"
#include "story_coordinator.h"
#include "ui_TitleScreen.h"
#include "ui_dual_gif_screen.h"
#include "ui_provision_screen.h"
#include "user_name_store.h"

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

#if LV_COLOR_DEPTH != 16
#error "LV_COLOR_DEPTH should be 16bit to match the UI asset format"
#endif

#if LV_COLOR_16_SWAP != 0
#error "LV_COLOR_16_SWAP should be 0 to match the UI asset format"
#endif

#define UI_TITLESCREEN_TOTAL_MS 5000U
#define UI_TITLESCREEN_FADE_OUT_MS 700U
#define UI_MAINSCREEN_FADE_IN_MS 700U

static const char *TAG = "ui";

typedef enum
{
    UI_STAGE_NONE = 0,
    UI_STAGE_TITLE,
    UI_STAGE_PROVISION,
    UI_STAGE_STORY,
} ui_stage_t;

static lv_timer_t *s_title_transition_timer = NULL;
static lv_timer_t *s_stage_prepare_timer = NULL;
static lv_obj_t *s_transition_overlay = NULL;
static bool s_story_started = false;
static bool s_story_reset_pending = false;
static ui_stage_t s_current_stage = UI_STAGE_NONE;
static ui_stage_t s_pending_stage = UI_STAGE_NONE;

static void ui_cancel_title_transition_timer(void);
static void ui_title_transition_timer_cb(lv_timer_t *timer);

static void ui_start_title_sequence(void)
{
    ui_cancel_title_transition_timer();
    s_story_started = false;
    ui_TitleScreen_start_intro_animation();
    ui_dual_gif_screen_preload_initial_media();
    s_title_transition_timer = lv_timer_create(ui_title_transition_timer_cb, UI_TITLESCREEN_TOTAL_MS, NULL);
    if (s_title_transition_timer) {
        lv_timer_set_repeat_count(s_title_transition_timer, 1);
    } else {
        ui_title_transition_timer_cb(NULL);
    }
}

static void ui_cancel_title_transition_timer(void)
{
    if (s_title_transition_timer) {
        lv_timer_del(s_title_transition_timer);
        s_title_transition_timer = NULL;
    }
}

static void ui_cancel_stage_prepare_timer(void)
{
    if (s_stage_prepare_timer) {
        lv_timer_del(s_stage_prepare_timer);
        s_stage_prepare_timer = NULL;
    }
}

static void ui_transition_overlay_set_opa_cb(void *obj, int32_t value)
{
    if (!obj) {
        return;
    }

    lv_obj_set_style_opa((lv_obj_t *)obj, (lv_opa_t)value, 0);
}

static lv_obj_t *ui_ensure_transition_overlay(void)
{
    lv_obj_t *parent = NULL;

    if (s_transition_overlay) {
        return s_transition_overlay;
    }

    parent = lv_layer_top();
    if (!parent) {
        return NULL;
    }

    s_transition_overlay = lv_obj_create(parent);
    lv_obj_remove_style_all(s_transition_overlay);
    lv_obj_set_size(s_transition_overlay, lv_pct(100), lv_pct(100));
    lv_obj_set_align(s_transition_overlay, LV_ALIGN_CENTER);
    lv_obj_clear_flag(s_transition_overlay, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(s_transition_overlay, LV_OBJ_FLAG_IGNORE_LAYOUT | LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_style_bg_color(s_transition_overlay, lv_color_black(), LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_bg_opa(s_transition_overlay, LV_OPA_COVER, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_opa(s_transition_overlay, LV_OPA_TRANSP, 0);
    lv_obj_move_foreground(s_transition_overlay);

    return s_transition_overlay;
}

static void ui_reset_transition_overlay(void)
{
    if (!s_transition_overlay) {
        return;
    }

    lv_anim_del(s_transition_overlay, ui_transition_overlay_set_opa_cb);
    ui_transition_overlay_set_opa_cb(s_transition_overlay, LV_OPA_TRANSP);
    lv_obj_add_flag(s_transition_overlay, LV_OBJ_FLAG_HIDDEN);
}

static bool ui_should_show_provision_screen(void)
{
    char user_name[SETTINGS_STORE_USER_NAME_MAX_LEN + 1] = {0};
    bool found = false;

    if (settings_store_get_user_name(user_name, sizeof(user_name), &found) != ESP_OK) {
        return true;
    }

    return !found || user_name[0] == '\0';
}

static void ui_story_start_if_needed(void)
{
    if (s_story_started) {
        return;
    }

    user_name_reset_cache();
    s_story_started = true;
    story_coordinator_start();
}

static void ui_transition_fade_in_ready_cb(lv_anim_t *anim)
{
    LV_UNUSED(anim);

    ui_reset_transition_overlay();
    if (s_current_stage == UI_STAGE_TITLE) {
        ui_start_title_sequence();
    } else if (s_current_stage == UI_STAGE_STORY) {
        ui_story_start_if_needed();
    }
}

static void ui_provision_continue_requested(void *user_ctx);
static esp_err_t ui_prepare_stage(ui_stage_t stage);
static void ui_stage_prepare_timer_cb(lv_timer_t *timer);
static void ui_finish_stage_transition(void);

static lv_obj_t *ui_create_stage_screen(ui_stage_t stage)
{
    switch (stage) {
    case UI_STAGE_TITLE:
        ui_TitleScreen_screen_init();
        return ui_TitleScreen;
    case UI_STAGE_PROVISION: {
        ui_provision_screen_callbacks_t callbacks = {
            .continue_requested = ui_provision_continue_requested,
            .user_ctx = NULL,
        };
        ui_provision_screen_init();
        ui_provision_screen_register_callbacks(&callbacks);
        return ui_provision_screen_root();
    }
    case UI_STAGE_STORY:
        ui_dual_gif_screen_init();
        return ui_dual_gif_screen_root();
    case UI_STAGE_NONE:
    default:
        return NULL;
    }
}

static esp_err_t ui_prepare_stage(ui_stage_t stage)
{
    if (stage != UI_STAGE_PROVISION) {
        return ESP_OK;
    }

    if (softap_provisioning_is_running()) {
        return ESP_OK;
    }

    if (softap_provisioning_is_stopping()) {
        return ESP_ERR_INVALID_STATE;
    }

    return softap_provisioning_start();
}

static void ui_transition_start_fade_in(void)
{
    lv_anim_t anim;
    lv_obj_t *overlay = ui_ensure_transition_overlay();

    if (!overlay) {
        if (s_current_stage == UI_STAGE_TITLE) {
            ui_start_title_sequence();
        } else if (s_current_stage == UI_STAGE_STORY) {
            ui_story_start_if_needed();
        }
        return;
    }

    lv_obj_clear_flag(overlay, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(overlay);
    lv_anim_del(overlay, ui_transition_overlay_set_opa_cb);
    ui_transition_overlay_set_opa_cb(overlay, LV_OPA_COVER);

    lv_anim_init(&anim);
    lv_anim_set_var(&anim, overlay);
    lv_anim_set_exec_cb(&anim, ui_transition_overlay_set_opa_cb);
    lv_anim_set_values(&anim, LV_OPA_COVER, LV_OPA_TRANSP);
    lv_anim_set_time(&anim, UI_MAINSCREEN_FADE_IN_MS);
    lv_anim_set_path_cb(&anim, lv_anim_path_ease_in_out);
    lv_anim_set_ready_cb(&anim, ui_transition_fade_in_ready_cb);
    lv_anim_start(&anim);
}

static void ui_transition_fade_out_ready_cb(lv_anim_t *anim)
{
    LV_UNUSED(anim);

    if (s_transition_overlay) {
        ui_transition_overlay_set_opa_cb(s_transition_overlay, LV_OPA_COVER);
    }

    if (s_story_reset_pending) {
        story_coordinator_reset();
        s_story_reset_pending = false;
    }

    ui_cancel_stage_prepare_timer();
    s_stage_prepare_timer = lv_timer_create(ui_stage_prepare_timer_cb, 1, NULL);
    if (s_stage_prepare_timer) {
        lv_timer_set_repeat_count(s_stage_prepare_timer, 1);
    } else {
        ui_finish_stage_transition();
    }
}

static void ui_finish_stage_transition(void)
{
    lv_obj_t *previous_screen = lv_scr_act();
    lv_obj_t *next_screen = NULL;
    esp_err_t prep_err = ESP_OK;

    prep_err = ui_prepare_stage(s_pending_stage);
    if (prep_err != ESP_OK) {
        ESP_LOGE(TAG, "Failed to prepare UI stage %d: %s", (int)s_pending_stage, esp_err_to_name(prep_err));
    }

    next_screen = ui_create_stage_screen(s_pending_stage);
    if (!next_screen) {
        ui_reset_transition_overlay();
        return;
    }

    s_current_stage = s_pending_stage;
    lv_disp_load_scr(next_screen);

    if (previous_screen && previous_screen != next_screen) {
        lv_obj_del(previous_screen);
    }

    ui_transition_start_fade_in();
}

static void ui_stage_prepare_timer_cb(lv_timer_t *timer)
{
    LV_UNUSED(timer);
    s_stage_prepare_timer = NULL;
    ui_finish_stage_transition();
}

static void ui_transition_to_stage(ui_stage_t stage)
{
    lv_anim_t anim;
    lv_obj_t *overlay = NULL;

    s_pending_stage = stage;
    overlay = ui_ensure_transition_overlay();
    if (!overlay) {
        ui_transition_fade_out_ready_cb(NULL);
        return;
    }

    lv_obj_clear_flag(overlay, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(overlay);
    lv_anim_del(overlay, ui_transition_overlay_set_opa_cb);
    ui_transition_overlay_set_opa_cb(overlay, LV_OPA_TRANSP);

    lv_anim_init(&anim);
    lv_anim_set_var(&anim, overlay);
    lv_anim_set_exec_cb(&anim, ui_transition_overlay_set_opa_cb);
    lv_anim_set_values(&anim, LV_OPA_TRANSP, LV_OPA_COVER);
    lv_anim_set_time(&anim, UI_TITLESCREEN_FADE_OUT_MS);
    lv_anim_set_path_cb(&anim, lv_anim_path_ease_in_out);
    lv_anim_set_ready_cb(&anim, ui_transition_fade_out_ready_cb);
    lv_anim_start(&anim);
}

static void ui_title_transition_timer_cb(lv_timer_t *timer)
{
    LV_UNUSED(timer);

    s_title_transition_timer = NULL;
    ui_transition_to_stage(ui_should_show_provision_screen() ? UI_STAGE_PROVISION : UI_STAGE_STORY);
}

static void ui_provision_continue_requested(void *user_ctx)
{
    LV_UNUSED(user_ctx);
    ui_dual_gif_screen_preload_initial_media();
    ui_transition_to_stage(UI_STAGE_STORY);
}

void ui_init(void)
{
    lv_disp_t *disp = lv_disp_get_default();

    if (disp) {
        lv_disp_set_theme(disp, NULL);
    }

    s_story_started = false;
    s_current_stage = UI_STAGE_TITLE;
    s_pending_stage = UI_STAGE_NONE;
    s_story_reset_pending = false;
    ui_cancel_title_transition_timer();
    ui_cancel_stage_prepare_timer();
    ui_reset_transition_overlay();

    ui_TitleScreen_screen_init();
    lv_disp_load_scr(ui_TitleScreen);
    ui_start_title_sequence();
}

void ui_destroy(void)
{
    ui_cancel_title_transition_timer();
    ui_cancel_stage_prepare_timer();
    ui_reset_transition_overlay();
    ui_TitleScreen_screen_destroy();
    ui_provision_screen_destroy();
    ui_dual_gif_screen_destroy();
    s_story_started = false;
    s_current_stage = UI_STAGE_NONE;
    s_pending_stage = UI_STAGE_NONE;
    s_story_reset_pending = false;
}

void ui_request_restart_to_title(void)
{
    ui_cancel_title_transition_timer();
    if (s_current_stage == UI_STAGE_STORY || s_pending_stage == UI_STAGE_STORY) {
        s_story_reset_pending = true;
    }
    s_story_started = false;
    ui_transition_to_stage(UI_STAGE_TITLE);
}

void ui_story_bird_talk_anim_start(void)
{
    if (audio_session_is_muted()) {
        ui_dual_gif_screen_request_bird_state(UI_DUAL_GIF_BIRD_STATE_IDLE);
        return;
    }

    /* Playback starts outside the UI thread, so only request TALK_LOOP here.
     * The lightweight bird timer applies it on the next frame boundary. */
    ui_dual_gif_screen_request_bird_state(UI_DUAL_GIF_BIRD_STATE_TALK_LOOP);
}

void ui_story_bird_talk_anim_stop(void)
{
    ui_dual_gif_screen_request_bird_state(UI_DUAL_GIF_BIRD_STATE_IDLE);
}

void ui_notify_tts_finished(void)
{
    /* Legacy compatibility no-op. Story flow advances from audio_session
     * completion events on the UI thread. */
}

void ui_notify_audio_playback_finished(void)
{
    /* Legacy compatibility no-op. */
}
