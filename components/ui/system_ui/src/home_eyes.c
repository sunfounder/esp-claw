/*
 * SPDX-FileCopyrightText: 2026 SunFounder
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * Home-screen Otto eyes. The animated faces are the ready-made 240x240 GIFs
 * from txp666/otto-emoji-gif-component (MIT) -- not a hand-drawn face.
 *
 * Automatic mapping: idle -> neutral, working/waiting -> thinking,
 * success -> happy, failure -> sad, not ready -> sleepy.
 * A timed manual expression (eyes.set from Lua) overrides the automatic
 * mapping and resumes it when the timer expires.
 */
#include "system_ui_private.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "claw_paths.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "otto_emoji_gif.h"

#if CONFIG_SYSTEM_UI_HOME_EYES

#define HOME_EYES_TIMER_MS          100
#define HOME_EYES_GIF_DIR           "otto_emoji"
#define HOME_EYES_RESULT_HOLD_US    4000000
#define HOME_EYES_RESULT_FRESH_US   2000000
#define HOME_EYES_MANUAL_MIN_MS     100
#define HOME_EYES_MANUAL_MAX_MS     60000
#define HOME_EYES_SIDE              240

struct system_ui_home_eyes_t {
    lv_timer_t *timer;
    lv_obj_t *gif;
    lv_image_dsc_t dsc[2];
    int dsc_slot;
    uint8_t *gif_data;
    size_t gif_data_size;
    int current_index;
    int64_t started_us;
    bool seen_activity;
    bool ever_ready;
    uint32_t last_completion_seq;
    int result_index;
    int64_t result_until_us;
};

static portMUX_TYPE s_manual_lock = portMUX_INITIALIZER_UNLOCKED;
static int s_manual_index = -1;
static int64_t s_manual_until_us;

static int home_eyes_find_name(const char *name)
{
    if (!name) {
        return -1;
    }
    int count = otto_emoji_gif_get_count();
    for (int i = 0; i < count; i++) {
        const char *candidate = otto_emoji_gif_get_name(i);
        if (candidate && strcmp(candidate, name) == 0) {
            return i;
        }
    }
    return -1;
}

static int home_eyes_index_or_neutral(const char *name)
{
    int index = home_eyes_find_name(name);
    if (index >= 0) {
        return index;
    }
    int neutral = home_eyes_find_name("neutral");
    return neutral >= 0 ? neutral : 0;
}

static uint8_t *home_eyes_load_gif(const char *name, size_t *out_size)
{
    char relative[64];
    int written = snprintf(relative, sizeof(relative), "%s/%s.gif", HOME_EYES_GIF_DIR, name);
    if (written <= 0 || (size_t)written >= sizeof(relative)) {
        return NULL;
    }

    for (int pass = 0; pass < 2; pass++) {
        claw_path_root_t root = pass == 0 ? CLAW_PATH_DATA : CLAW_PATH_SYSTEM;
        char path[SYSTEM_UI_PATH_MAX];
        if (claw_paths_join(root, relative, path, sizeof(path)) != ESP_OK) {
            continue;
        }
        FILE *fp = fopen(path, "rb");
        if (!fp) {
            continue;
        }
        if (fseek(fp, 0, SEEK_END) != 0) {
            fclose(fp);
            continue;
        }
        long file_size = ftell(fp);
        if (file_size <= 0 || fseek(fp, 0, SEEK_SET) != 0) {
            fclose(fp);
            continue;
        }
        size_t size = (size_t)file_size;
        uint8_t *data = (uint8_t *)heap_caps_malloc(size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!data) {
            data = (uint8_t *)malloc(size);
        }
        if (!data) {
            fclose(fp);
            ESP_LOGW(SYSTEM_UI_TAG, "Otto GIF allocation failed: %s (%lu bytes)", name, (unsigned long)size);
            return NULL;
        }
        size_t got = fread(data, 1, size, fp);
        fclose(fp);
        if (got != size || size < 6 || memcmp(data, "GIF8", 4) != 0) {
            ESP_LOGW(SYSTEM_UI_TAG, "Otto GIF invalid: %s", path);
            free(data);
            continue;
        }
        *out_size = size;
        return data;
    }
    ESP_LOGW(SYSTEM_UI_TAG, "Otto GIF not found: %s (put %s.gif in DATA " HOME_EYES_GIF_DIR "/ or SYSTEM " HOME_EYES_GIF_DIR "/)",
             name, name);
    return NULL;
}

static bool home_eyes_apply_index(system_ui_home_eyes_handle_t view, int index)
{
    int count = otto_emoji_gif_get_count();
    if (index < 0 || index >= count) {
        return false;
    }
    if (index == view->current_index) {
        return true;
    }
    const char *name = otto_emoji_gif_get_name(index);
    size_t size = 0;
    uint8_t *data = home_eyes_load_gif(name, &size);
    if (!data) {
        return false;
    }

    int slot = view->dsc_slot ^ 1;
    lv_image_dsc_t *dsc = &view->dsc[slot];
    memset(dsc, 0, sizeof(*dsc));
    dsc->header.magic = LV_IMAGE_HEADER_MAGIC;
    dsc->header.cf = LV_COLOR_FORMAT_ARGB8888;
    dsc->header.w = HOME_EYES_SIDE;
    dsc->header.h = HOME_EYES_SIDE;
    dsc->data_size = (uint32_t)size;
    dsc->data = data;

    uint8_t *old_data = view->gif_data;
    lv_gif_set_src(view->gif, dsc);
    lv_gif_set_loop_count(view->gif, -1);
    if (!lv_gif_is_loaded(view->gif)) {
        ESP_LOGW(SYSTEM_UI_TAG, "Otto GIF did not load: %s (%lu bytes)", name, (unsigned long)size);
        lv_gif_set_src(view->gif, NULL);
        free(data);
        free(old_data);
        view->gif_data = NULL;
        view->gif_data_size = 0;
        view->current_index = -1;
        return false;
    }
    view->gif_data = data;
    view->gif_data_size = size;
    view->dsc_slot = slot;
    view->current_index = index;
    free(old_data);
    ESP_LOGI(SYSTEM_UI_TAG, "Home Otto GIF: %s (%lu bytes)", name, (unsigned long)size);
    return true;
}

static void home_eyes_show_index(system_ui_home_eyes_handle_t view, int index)
{
    if (index < 0) {
        return;
    }
    if (index == view->current_index) {
        return;
    }
    if (!home_eyes_apply_index(view, index)) {
        int neutral = home_eyes_find_name("neutral");
        if (index != neutral) {
            home_eyes_apply_index(view, neutral);
        }
    }
}

static int home_eyes_pick_index(system_ui_home_eyes_handle_t view,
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
            view->result_index = home_eyes_find_name("happy");
            view->result_until_us = now_us + HOME_EYES_RESULT_HOLD_US;
        } else if (fresh && activity->last_result == SYSTEM_UI_AGENT_RESULT_FAILED) {
            view->result_index = home_eyes_find_name("sad");
            view->result_until_us = now_us + HOME_EYES_RESULT_HOLD_US;
        } else {
            view->result_index = -1;
            view->result_until_us = 0;
        }
    }

    int manual = -1;
    taskENTER_CRITICAL(&s_manual_lock);
    if (s_manual_index >= 0 && now_us >= s_manual_until_us) {
        s_manual_index = -1;
    }
    if (s_manual_index >= 0) {
        manual = s_manual_index;
    }
    taskEXIT_CRITICAL(&s_manual_lock);
    if (manual >= 0) {
        return manual;
    }

    if (activity->phase == SYSTEM_UI_AGENT_WORKING || activity->phase == SYSTEM_UI_AGENT_WAITING) {
        return home_eyes_index_or_neutral("thinking");
    }
    if (activity->phase == SYSTEM_UI_AGENT_NOT_READY) {
        if (!view->ever_ready) {
            return home_eyes_index_or_neutral("sleepy");
        }
        return view->current_index >= 0 ? view->current_index : home_eyes_index_or_neutral("neutral");
    }
    view->ever_ready = true;
    if (now_us < view->result_until_us && view->result_index >= 0) {
        return view->result_index;
    }
    return home_eyes_index_or_neutral("neutral");
}

static void home_eyes_timer_cb(lv_timer_t *timer)
{
    system_ui_home_eyes_handle_t view = lv_timer_get_user_data(timer);
    if (!view) {
        return;
    }
    if (!s_ui.started || lv_obj_get_screen(view->gif) != lv_screen_active() ||
            lv_tileview_get_tile_active(s_ui.tileview) != s_ui.home_tile ||
            display_service_has_exclusive_session() || !s_ui.get_agent_activity) {
        system_ui_home_eyes_set_visible_locked(false);
        return;
    }

    system_ui_agent_activity_t activity;
    esp_err_t err = s_ui.get_agent_activity(&activity, s_ui.agent_activity_ctx);
    if (err != ESP_OK) {
        /* Keep the current face while activity polling is transiently unavailable. */
        return;
    }
    int index = home_eyes_pick_index(view, &activity, esp_timer_get_time());
    home_eyes_show_index(view, index);
}

void system_ui_home_eyes_set_visible_locked(bool visible)
{
    system_ui_home_eyes_handle_t view = s_ui.home_eyes;
    if (!view) {
        return;
    }
    if (visible) {
        lv_obj_remove_flag(view->gif, LV_OBJ_FLAG_HIDDEN);
        lv_timer_resume(view->timer);
        lv_timer_ready(view->timer);
        if (lv_gif_is_loaded(view->gif)) {
            lv_gif_resume(view->gif);
        }
    } else {
        lv_obj_add_flag(view->gif, LV_OBJ_FLAG_HIDDEN);
        lv_timer_pause(view->timer);
        if (lv_gif_is_loaded(view->gif)) {
            lv_gif_pause(view->gif);
        }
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
    if (view->gif) {
        lv_obj_delete(view->gif);
    }
    free(view->gif_data);
    free(view);
    s_ui.home_eyes = NULL;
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
    if (otto_emoji_gif_get_count() != 21) {
        ESP_LOGE(SYSTEM_UI_TAG, "Otto GIF catalog has %d entries, expected 21", otto_emoji_gif_get_count());
        return ESP_ERR_NOT_FOUND;
    }

    system_ui_home_eyes_handle_t view = calloc(1, sizeof(*view));
    if (!view) {
        return ESP_ERR_NO_MEM;
    }
    view->started_us = esp_timer_get_time();
    view->current_index = -1;
    view->result_index = -1;
    view->dsc_slot = 0;

    view->gif = lv_gif_create(s_ui.home_tile);
    if (!view->gif) {
        free(view);
        return ESP_ERR_NO_MEM;
    }
    lv_obj_remove_flag(view->gif, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_gif_set_auto_pause_invisible(view->gif, true);
    int32_t gif_x = ((int32_t)s_ui.width - HOME_EYES_SIDE) / 2;
    if (gif_x < 0) {
        gif_x = 0;
    }
    int32_t remaining = (int32_t)s_ui.height - top;
    int32_t gif_y = top + (remaining > HOME_EYES_SIDE ? (remaining - HOME_EYES_SIDE) / 2 : 0);
    lv_obj_set_pos(view->gif, gif_x, gif_y);

    view->timer = lv_timer_create(home_eyes_timer_cb, HOME_EYES_TIMER_MS, view);
    if (!view->timer) {
        lv_obj_delete(view->gif);
        free(view);
        return ESP_ERR_NO_MEM;
    }
    lv_timer_pause(view->timer);
    lv_obj_add_flag(view->gif, LV_OBJ_FLAG_HIDDEN);
    s_ui.home_eyes = view;
    lv_obj_set_style_bg_color(s_ui.home_tile, lv_color_black(), 0);
    ESP_LOGI(SYSTEM_UI_TAG, "Home Otto eyes ready (%s, %d expressions)", otto_emoji_gif_get_version(), otto_emoji_gif_get_count());
    return ESP_OK;
}

esp_err_t system_ui_eyes_set_expression(const char *expression, uint32_t hold_ms)
{
    if (!expression) {
        return ESP_ERR_INVALID_ARG;
    }
    int index = home_eyes_find_name(expression);
    if (index < 0) {
        return ESP_ERR_INVALID_ARG;
    }
    if (hold_ms < HOME_EYES_MANUAL_MIN_MS || hold_ms > HOME_EYES_MANUAL_MAX_MS) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!s_ui.started || !s_ui.home_eyes) {
        return ESP_ERR_INVALID_STATE;
    }
    int64_t until_us = esp_timer_get_time() + (int64_t)hold_ms * 1000;
    taskENTER_CRITICAL(&s_manual_lock);
    s_manual_index = index;
    s_manual_until_us = until_us;
    taskEXIT_CRITICAL(&s_manual_lock);
    ESP_LOGI(SYSTEM_UI_TAG, "Home eyes manual expression: %s (%lu ms)", expression, (unsigned long)hold_ms);
    return ESP_OK;
}

esp_err_t system_ui_eyes_resume_auto(void)
{
    taskENTER_CRITICAL(&s_manual_lock);
    s_manual_index = -1;
    s_manual_until_us = 0;
    taskEXIT_CRITICAL(&s_manual_lock);
    return ESP_OK;
}

#endif /* CONFIG_SYSTEM_UI_HOME_EYES */