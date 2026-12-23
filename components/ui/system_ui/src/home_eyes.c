/*
 * SPDX-FileCopyrightText: 2026 SunFounder
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * Home-screen animated eyes driven by ESP-Claw agent activity.
 *
 * The shape and motion are drawn with plain LVGL objects so they work on the
 * non-touch ST7789 home screen.  Agent phase -> expression:
 *   working  : pupils look up (Thinking...)
 *   waiting  : wide round eyes (Waiting...)
 *   succeeded: happy arcs (Done!)
 *   failed   : sad arcs (Failed)
 *   not ready: sleepy line eyes (Agent not ready)
 *   idle     : normal eyes with a soft look-around + 3.4 s blink cycle
 */
#include "system_ui_private.h"

#include <math.h>
#include <stdlib.h>

#include "esp_log.h"
#include "esp_timer.h"

#if CONFIG_SYSTEM_UI_HOME_EYES

#define HOME_EYES_TIMER_MS          50
#define HOME_EYES_US_PER_SECOND     1000000.0f
#define HOME_EYES_BLINK_PERIOD_US   3400000
#define HOME_EYES_BLINK_US          220000
#define HOME_EYES_RESULT_HOLD_US    1750000
#define HOME_EYES_RESULT_FRESH_US   2000000

#define HOME_EYES_EYE_W             88
#define HOME_EYES_EYE_H             116
#define HOME_EYES_EYE_GAP           20
#define HOME_EYES_EYE_RADIUS        34
#define HOME_EYES_PUPIL_W           38
#define HOME_EYES_GLINT_W           10

typedef enum {
    HOME_EYES_IDLE = 0,
    HOME_EYES_WORKING,
    HOME_EYES_WAITING,
    HOME_EYES_HAPPY,
    HOME_EYES_FAILED,
    HOME_EYES_SLEEPY,
} home_eyes_expr_t;

struct system_ui_home_eyes_t {
    lv_timer_t *timer;
    lv_obj_t *root;
    lv_obj_t *eye[2];
    lv_obj_t *pupil[2];
    lv_obj_t *glint[2];
    lv_obj_t *mask[2];
    lv_obj_t *caption;
    int32_t cx[2];
    int32_t cy;
    int64_t started_us;
    bool seen_activity;
    bool ever_ready;
    uint32_t last_completion_seq;
    int64_t result_until_us;
    home_eyes_expr_t result_expr;
    int last_expr;
};

static const char *const k_expr_names[] = {
    [HOME_EYES_IDLE] = "idle",
    [HOME_EYES_WORKING] = "working",
    [HOME_EYES_WAITING] = "waiting",
    [HOME_EYES_HAPPY] = "happy",
    [HOME_EYES_FAILED] = "failed",
    [HOME_EYES_SLEEPY] = "sleepy",
};

static const char *const k_expr_captions[] = {
    [HOME_EYES_IDLE] = "Agent idle",
    [HOME_EYES_WORKING] = "Thinking...",
    [HOME_EYES_WAITING] = "Waiting...",
    [HOME_EYES_HAPPY] = "Done!",
    [HOME_EYES_FAILED] = "Failed",
    [HOME_EYES_SLEEPY] = "Agent not ready",
};

static void home_eyes_show(lv_obj_t *obj, bool show)
{
    if (show) {
        lv_obj_remove_flag(obj, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(obj, LV_OBJ_FLAG_HIDDEN);
    }
}

static void home_eyes_set_eye_rect(system_ui_home_eyes_handle_t view, int i, int32_t w, int32_t h, int32_t radius)
{
    lv_obj_set_size(view->eye[i], w, h);
    lv_obj_set_pos(view->eye[i], view->cx[i] - w / 2, view->cy - h / 2);
    lv_obj_set_style_radius(view->eye[i], radius, 0);
}

static void home_eyes_set_mask(system_ui_home_eyes_handle_t view, int i, bool show,
                               int32_t w, int32_t h, int32_t y)
{
    home_eyes_show(view->mask[i], show);
    if (show) {
        lv_obj_set_size(view->mask[i], w, h);
        lv_obj_set_pos(view->mask[i], view->cx[i] - w / 2, y);
    }
}

static void home_eyes_hide_masks(system_ui_home_eyes_handle_t view)
{
    home_eyes_show(view->mask[0], false);
    home_eyes_show(view->mask[1], false);
}

static int32_t home_eyes_look_x(float seconds)
{
    return (int32_t)(sinf(seconds * 0.9f) * 13.0f);
}

static int32_t home_eyes_look_y(float seconds)
{
    return (int32_t)(sinf(seconds * 0.55f + 1.2f) * 8.0f);
}

static float home_eyes_blink_open(int64_t now_us, int64_t started_us)
{
    int64_t phase = (now_us - started_us) % HOME_EYES_BLINK_PERIOD_US;
    if (phase < 0) {
        phase += HOME_EYES_BLINK_PERIOD_US;
    }
    if (phase >= HOME_EYES_BLINK_US) {
        return 1.0f;
    }
    float p = (float)phase / (float)HOME_EYES_BLINK_US;
    float close = p < 0.5f ? p / 0.5f : (1.0f - p) / 0.5f;
    return 1.0f - 0.93f * close;
}

static void home_eyes_draw_normal(system_ui_home_eyes_handle_t view, float seconds, float open,
                                  int32_t look_x, int32_t look_y)
{
    int32_t h = (int32_t)(HOME_EYES_EYE_H * open);
    if (h < 8) {
        h = 8;
    }
    int32_t radius = HOME_EYES_EYE_RADIUS;
    if (radius > h / 2) {
        radius = h / 2;
    }
    bool show_pupil = open > 0.55f;
    for (int i = 0; i < 2; i++) {
        home_eyes_set_eye_rect(view, i, HOME_EYES_EYE_W, h, radius);
        lv_obj_set_size(view->pupil[i], HOME_EYES_PUPIL_W, HOME_EYES_PUPIL_W);
        lv_obj_set_pos(view->pupil[i], view->cx[i] - HOME_EYES_PUPIL_W / 2 + look_x,
                       view->cy - HOME_EYES_PUPIL_W / 2 + look_y);
        home_eyes_show(view->pupil[i], show_pupil);
        home_eyes_show(view->glint[i], show_pupil);
    }
    home_eyes_hide_masks(view);
}

static void home_eyes_draw_wide(system_ui_home_eyes_handle_t view)
{
    for (int i = 0; i < 2; i++) {
        home_eyes_set_eye_rect(view, i, 96, 96, LV_RADIUS_CIRCLE);
        lv_obj_set_size(view->pupil[i], 26, 26);
        lv_obj_set_pos(view->pupil[i], view->cx[i] - 13, view->cy - 13);
        home_eyes_show(view->pupil[i], true);
        home_eyes_show(view->glint[i], false);
    }
    home_eyes_hide_masks(view);
}

static void home_eyes_draw_sleepy(system_ui_home_eyes_handle_t view)
{
    for (int i = 0; i < 2; i++) {
        home_eyes_set_eye_rect(view, i, HOME_EYES_EYE_W, 12, 6);
        home_eyes_show(view->pupil[i], false);
        home_eyes_show(view->glint[i], false);
    }
    home_eyes_hide_masks(view);
}

static void home_eyes_draw_arc_eyes(system_ui_home_eyes_handle_t view, bool happy)
{
    for (int i = 0; i < 2; i++) {
        home_eyes_set_eye_rect(view, i, 96, 96, LV_RADIUS_CIRCLE);
        home_eyes_show(view->pupil[i], false);
        home_eyes_show(view->glint[i], false);
        home_eyes_set_mask(view, i, true, 96, 48, happy ? view->cy : view->cy - 48);
    }
}

static home_eyes_expr_t home_eyes_pick_expr(system_ui_home_eyes_handle_t view,
                                            const system_ui_agent_activity_t *activity, int64_t now_us)
{
    if (!view->seen_activity) {
        view->seen_activity = true;
        view->last_completion_seq = activity->completion_seq;
    }
    if (activity->completion_seq != view->last_completion_seq) {
        view->last_completion_seq = activity->completion_seq;
        bool fresh = activity->completed_at_us > 0 && activity->completed_at_us <= now_us &&
                     now_us - activity->completed_at_us <= HOME_EYES_RESULT_FRESH_US;
        if (fresh && activity->last_result == SYSTEM_UI_AGENT_RESULT_SUCCEEDED) {
            view->result_expr = HOME_EYES_HAPPY;
            view->result_until_us = now_us + HOME_EYES_RESULT_HOLD_US;
        } else if (fresh && activity->last_result == SYSTEM_UI_AGENT_RESULT_FAILED) {
            view->result_expr = HOME_EYES_FAILED;
            view->result_until_us = now_us + HOME_EYES_RESULT_HOLD_US;
        } else {
            view->result_expr = HOME_EYES_IDLE;
            view->result_until_us = 0;
        }
    }
    if (activity->phase == SYSTEM_UI_AGENT_NOT_READY) {
        return view->ever_ready ? (home_eyes_expr_t)view->last_expr : HOME_EYES_SLEEPY;
    }
    view->ever_ready = true;
    if (activity->phase == SYSTEM_UI_AGENT_WORKING) {
        return HOME_EYES_WORKING;
    }
    if (activity->phase == SYSTEM_UI_AGENT_WAITING) {
        return HOME_EYES_WAITING;
    }
    if (now_us < view->result_until_us) {
        return view->result_expr;
    }
    return HOME_EYES_IDLE;
}

static void home_eyes_render(system_ui_home_eyes_handle_t view, home_eyes_expr_t expr, int64_t now_us)
{
    float seconds = (float)(now_us - view->started_us) / HOME_EYES_US_PER_SECOND;
    if (expr != view->last_expr) {
        view->last_expr = expr;
        ESP_LOGI(SYSTEM_UI_TAG, "Home eyes expression: %s", k_expr_names[expr]);
        lv_label_set_text(view->caption, k_expr_captions[expr]);
    }

    if (expr == HOME_EYES_WORKING) {
        int32_t look_x = 10 + (int32_t)(sinf(seconds * 5.0f) * 5.0f);
        int32_t look_y = -16 + (int32_t)(cosf(seconds * 5.0f) * 4.0f);
        home_eyes_draw_normal(view, seconds, 1.0f, look_x, look_y);
    } else if (expr == HOME_EYES_WAITING) {
        home_eyes_draw_wide(view);
    } else if (expr == HOME_EYES_HAPPY) {
        home_eyes_draw_arc_eyes(view, true);
    } else if (expr == HOME_EYES_FAILED) {
        home_eyes_draw_arc_eyes(view, false);
    } else if (expr == HOME_EYES_SLEEPY) {
        home_eyes_draw_sleepy(view);
    } else {
        float open = home_eyes_blink_open(now_us, view->started_us);
        home_eyes_draw_normal(view, seconds, open, home_eyes_look_x(seconds), home_eyes_look_y(seconds));
    }
}

static void home_eyes_timer_cb(lv_timer_t *timer)
{
    system_ui_home_eyes_handle_t view = lv_timer_get_user_data(timer);
    if (!view) {
        return;
    }
    if (!s_ui.started || lv_obj_get_screen(view->root) != lv_screen_active() ||
            lv_tileview_get_tile_active(s_ui.tileview) != s_ui.home_tile ||
            display_service_has_exclusive_session() || !s_ui.get_agent_activity) {
        system_ui_home_eyes_set_visible_locked(false);
        return;
    }

    system_ui_agent_activity_t activity;
    esp_err_t err = s_ui.get_agent_activity(&activity, s_ui.agent_activity_ctx);
    int64_t now_us = esp_timer_get_time();
    home_eyes_expr_t expr;
    if (err == ESP_OK) {
        expr = home_eyes_pick_expr(view, &activity, now_us);
    } else {
        /* Activity polling can fail briefly while the agent host is busy. Keep the last face. */
        expr = view->last_expr >= 0 ? (home_eyes_expr_t)view->last_expr : HOME_EYES_IDLE;
    }
    home_eyes_render(view, expr, now_us);
}

void system_ui_home_eyes_set_visible_locked(bool visible)
{
    system_ui_home_eyes_handle_t view = s_ui.home_eyes;
    if (!view) {
        return;
    }
    if (visible) {
        lv_obj_remove_flag(view->root, LV_OBJ_FLAG_HIDDEN);
        lv_timer_resume(view->timer);
        lv_timer_ready(view->timer);
    } else {
        lv_obj_add_flag(view->root, LV_OBJ_FLAG_HIDDEN);
        lv_timer_pause(view->timer);
    }
}

void system_ui_home_eyes_delete_locked(void)
{
    system_ui_home_eyes_handle_t view = s_ui.home_eyes;
    if (!view) {
        return;
    }
    if (view->timer) {
        lv_timer_delete(view->timer);
    }
    if (view->root) {
        lv_obj_delete(view->root);
    }
    free(view);
    s_ui.home_eyes = NULL;
}

static lv_obj_t *home_eyes_make_box(lv_obj_t *parent, uint32_t color)
{
    lv_obj_t *obj = lv_obj_create(parent);
    if (!obj) {
        return NULL;
    }
    lv_obj_remove_style_all(obj);
    lv_obj_set_style_bg_color(obj, lv_color_hex(color), 0);
    lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, 0);
    lv_obj_remove_flag(obj, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    return obj;
}

esp_err_t system_ui_home_eyes_create_locked(int32_t top, int32_t pad)
{
    (void)pad;
    if (!s_ui.get_agent_activity) {
        return ESP_ERR_NOT_SUPPORTED;
    }
    if (top < 0 || top >= (int32_t)s_ui.height - 120) {
        return ESP_ERR_NOT_SUPPORTED;
    }
    system_ui_home_eyes_handle_t view = calloc(1, sizeof(*view));
    if (!view) {
        return ESP_ERR_NO_MEM;
    }
    view->started_us = esp_timer_get_time();
    view->last_expr = -1;
    view->cx[0] = (int32_t)s_ui.width / 2 - (HOME_EYES_EYE_W + HOME_EYES_EYE_GAP) / 2;
    view->cx[1] = (int32_t)s_ui.width / 2 + (HOME_EYES_EYE_W + HOME_EYES_EYE_GAP) / 2;
    view->cy = ((int32_t)s_ui.height - top - 28) / 2;

    view->root = lv_obj_create(s_ui.home_tile);
    if (!view->root) {
        goto no_memory;
    }
    lv_obj_remove_style_all(view->root);
    lv_obj_set_pos(view->root, 0, top);
    lv_obj_set_size(view->root, s_ui.width, s_ui.height - top);
    lv_obj_remove_flag(view->root, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);

    for (int i = 0; i < 2; i++) {
        view->eye[i] = home_eyes_make_box(view->root, 0xffffff);
        view->pupil[i] = home_eyes_make_box(view->root, 0x000000);
        view->mask[i] = home_eyes_make_box(view->root, 0x000000);
        if (!view->eye[i] || !view->pupil[i] || !view->mask[i]) {
            goto no_memory;
        }
        lv_obj_set_style_radius(view->pupil[i], LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_radius(view->mask[i], 0, 0);
        home_eyes_show(view->mask[i], false);

        view->glint[i] = home_eyes_make_box(view->pupil[i], 0xffffff);
        if (!view->glint[i]) {
            goto no_memory;
        }
        lv_obj_set_size(view->glint[i], HOME_EYES_GLINT_W, HOME_EYES_GLINT_W);
        lv_obj_set_pos(view->glint[i], 11, 8);
        lv_obj_set_style_radius(view->glint[i], LV_RADIUS_CIRCLE, 0);
    }

    view->caption = lv_label_create(view->root);
    if (!view->caption) {
        goto no_memory;
    }
    lv_obj_set_width(view->caption, s_ui.width);
    lv_obj_set_style_text_align(view->caption, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_color(view->caption, system_ui_color(SYSTEM_UI_COLOR_MUTED), 0);
    system_ui_apply_font(view->caption);
    lv_obj_align(view->caption, LV_ALIGN_BOTTOM_MID, 0, -4);
    lv_label_set_text(view->caption, k_expr_captions[HOME_EYES_IDLE]);
    lv_obj_add_flag(view->root, LV_OBJ_FLAG_HIDDEN);

    view->timer = lv_timer_create(home_eyes_timer_cb, HOME_EYES_TIMER_MS, view);
    if (!view->timer) {
        goto no_memory;
    }
    s_ui.home_eyes = view;
    lv_obj_set_style_bg_color(s_ui.home_tile, lv_color_black(), 0);
    ESP_LOGI(SYSTEM_UI_TAG, "Home eyes created");
    return ESP_OK;

no_memory:
    if (view->root) {
        lv_obj_delete(view->root);
    }
    free(view);
    return ESP_ERR_NO_MEM;
}

#endif /* CONFIG_SYSTEM_UI_HOME_EYES */