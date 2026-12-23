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
#include "esp_jpeg_dec.h"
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

#define HOME_EYES_PHOTO_LAYER_H     164
#define HOME_EYES_PHOTO_X           16
#define HOME_EYES_PHOTO_Y           4
#define HOME_EYES_PHOTO_W           208
#define HOME_EYES_PHOTO_H           156
#define HOME_EYES_PHOTO_PAD         0
#define HOME_EYES_PHOTO_RADIUS      18
#define HOME_EYES_PHOTO_IMG_W       208
#define HOME_EYES_PHOTO_IMG_H       156
#define HOME_EYES_PHOTO_EYES_SCALE  160
#define HOME_EYES_PHOTO_EYES_Y      121

struct system_ui_home_eyes_t {
    lv_timer_t *timer;
    lv_obj_t *gif;
    lv_image_dsc_t dsc[2];
    int dsc_slot;
    uint8_t *gif_data;
    size_t gif_data_size;
    int current_index;
    int64_t started_us;
    int32_t normal_x;
    int32_t normal_y;
    bool seen_activity;
    bool ever_ready;
    bool photo_visible;
    bool photo_ready_to_clear;
    uint32_t photo_seen_generation;
    lv_obj_t *photo_layer;
    lv_obj_t *photo_frame;
    lv_obj_t *photo_image;
    lv_image_dsc_t photo_dsc;
    uint8_t *photo_pixels;
    uint32_t last_completion_seq;
    int result_index;
    int64_t result_until_us;
};

static portMUX_TYPE s_manual_lock = portMUX_INITIALIZER_UNLOCKED;
static int s_manual_index = -1;
static int64_t s_manual_until_us;
static char s_photo_path[SYSTEM_UI_PATH_MAX];
static uint32_t s_photo_generation;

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

static bool home_eyes_read_photo_file(const char *path, uint8_t **out_data, size_t *out_size)
{
    if (!path || !path[0] || !out_data || !out_size) {
        return false;
    }
    *out_data = NULL;
    *out_size = 0;
    FILE *fp = fopen(path, "rb");
    char full_path[SYSTEM_UI_PATH_MAX];
    if (!fp) {
        const char *relative = path;
        while (*relative == '/' || *relative == '\\') {
            relative++;
        }
        for (int pass = 0; relative[0] && pass < 2; pass++) {
            claw_path_root_t root = pass == 0 ? CLAW_PATH_DATA : CLAW_PATH_SYSTEM;
            if (claw_paths_join(root, relative, full_path, sizeof(full_path)) == ESP_OK) {
                fp = fopen(full_path, "rb");
                if (fp) {
                    break;
                }
            }
        }
    }
    if (!fp) {
        ESP_LOGW(SYSTEM_UI_TAG, "Photo preview file not found: %s", path);
        return false;
    }
    if (fseek(fp, 0, SEEK_END) != 0) {
        fclose(fp);
        return false;
    }
    long file_size = ftell(fp);
    if (file_size <= 0 || fseek(fp, 0, SEEK_SET) != 0) {
        fclose(fp);
        return false;
    }
    size_t size = (size_t)file_size;
    uint8_t *data = (uint8_t *)heap_caps_malloc(size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!data) {
        data = (uint8_t *)malloc(size);
    }
    if (!data) {
        fclose(fp);
        ESP_LOGW(SYSTEM_UI_TAG, "Photo preview allocation failed: %lu bytes", (unsigned long)size);
        return false;
    }
    if (fread(data, 1, size, fp) != size) {
        fclose(fp);
        free(data);
        return false;
    }
    fclose(fp);
    *out_data = data;
    *out_size = size;
    return true;
}

static void home_eyes_scale_photo_rgb565(const uint16_t *src, uint32_t src_w, uint32_t src_h,
                                         uint16_t *dst, uint32_t dst_w, uint32_t dst_h)
{
    for (uint32_t y = 0; y < dst_h; y++) {
        uint32_t y0 = (y * src_h) / dst_h;
        uint32_t y1 = ((y + 1) * src_h + dst_h - 1) / dst_h;
        if (y1 <= y0) {
            y1 = y0 + 1;
        }
        if (y1 > src_h) {
            y1 = src_h;
        }
        for (uint32_t x = 0; x < dst_w; x++) {
            uint32_t x0 = (x * src_w) / dst_w;
            uint32_t x1 = ((x + 1) * src_w + dst_w - 1) / dst_w;
            if (x1 <= x0) {
                x1 = x0 + 1;
            }
            if (x1 > src_w) {
                x1 = src_w;
            }
            uint32_t r_sum = 0;
            uint32_t g_sum = 0;
            uint32_t b_sum = 0;
            uint32_t count = (y1 - y0) * (x1 - x0);
            for (uint32_t sy = y0; sy < y1; sy++) {
                const uint16_t *row = src + (size_t)sy * src_w;
                for (uint32_t sx = x0; sx < x1; sx++) {
                    uint16_t px = row[sx];
                    r_sum += (px >> 11) & 0x1FU;
                    g_sum += (px >> 5) & 0x3FU;
                    b_sum += px & 0x1FU;
                }
            }
            uint32_t half = count / 2;
            uint32_t r = (r_sum + half) / count;
            uint32_t g = (g_sum + half) / count;
            uint32_t b = (b_sum + half) / count;
            dst[(size_t)y * dst_w + x] = (uint16_t)((r << 11) | (g << 5) | b);
        }
    }
}

static esp_err_t home_eyes_decode_photo(const uint8_t *jpeg_data, size_t jpeg_size, uint8_t **out_pixels)
{
    if (!jpeg_data || jpeg_size == 0 || !out_pixels) {
        return ESP_ERR_INVALID_ARG;
    }
    *out_pixels = NULL;
    jpeg_dec_config_t config = DEFAULT_JPEG_DEC_CONFIG();
    config.output_type = JPEG_PIXEL_FORMAT_RGB565_LE;
    /* Decode 640x480 at 1/2 scale: 320x240 RGB565 is only 153600 bytes, small enough
     * to fit in the fragmented PSRAM left while the 240x240 Otto GIF is live. */
    config.scale.width = 320;
    config.scale.height = 240;
    jpeg_dec_handle_t decoder = NULL;
    jpeg_dec_io_t io = {0};
    jpeg_dec_header_info_t header = {0};
    if (jpeg_dec_open(&config, &decoder) != JPEG_ERR_OK) {
        return ESP_FAIL;
    }
    io.inbuf = (uint8_t *)jpeg_data;
    io.inbuf_len = (int)jpeg_size;
    jpeg_error_t jpeg_err = jpeg_dec_parse_header(decoder, &io, &header);
    if (jpeg_err != JPEG_ERR_OK || header.width == 0 || header.height == 0) {
        ESP_LOGW(SYSTEM_UI_TAG, "Photo preview header invalid: err=%d size=%ux%u", jpeg_err,
                 (unsigned)header.width, (unsigned)header.height);
        jpeg_dec_close(decoder);
        return ESP_ERR_INVALID_ARG;
    }
    int decoded_len = 0;
    if (jpeg_dec_get_outbuf_len(decoder, &decoded_len) != JPEG_ERR_OK || decoded_len <= 0) {
        jpeg_dec_close(decoder);
        return ESP_ERR_INVALID_ARG;
    }
    size_t decoded_size = (size_t)decoded_len;
    uint8_t *decoded = heap_caps_aligned_alloc(16, decoded_size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!decoded) {
        decoded = heap_caps_aligned_alloc(16, decoded_size, MALLOC_CAP_DEFAULT);
    }
    if (!decoded) {
        ESP_LOGW(SYSTEM_UI_TAG, "Photo preview decode allocation failed: %lu bytes", (unsigned long)decoded_size);
        jpeg_dec_close(decoder);
        return ESP_ERR_NO_MEM;
    }
    io.outbuf = decoded;
    jpeg_err = jpeg_dec_process(decoder, &io);
    jpeg_dec_close(decoder);
    if (jpeg_err != JPEG_ERR_OK) {
        ESP_LOGW(SYSTEM_UI_TAG, "Photo preview JPEG decode failed: %d", jpeg_err);
        free(decoded);
        return ESP_FAIL;
    }
    size_t scaled_size = (size_t)HOME_EYES_PHOTO_IMG_W * HOME_EYES_PHOTO_IMG_H * sizeof(uint16_t);
    uint16_t *scaled = (uint16_t *)calloc(1, scaled_size);
    if (!scaled) {
        free(decoded);
        return ESP_ERR_NO_MEM;
    }
    home_eyes_scale_photo_rgb565((const uint16_t *)decoded,
                                 config.scale.width ? config.scale.width : header.width,
                                 config.scale.height ? config.scale.height : header.height,
                                 scaled, HOME_EYES_PHOTO_IMG_W, HOME_EYES_PHOTO_IMG_H);
    free(decoded);
    *out_pixels = (uint8_t *)scaled;
    return ESP_OK;
}

static void home_eyes_apply_layout(system_ui_home_eyes_handle_t view)
{
    if (view->photo_visible) {
        lv_image_set_scale(view->gif, HOME_EYES_PHOTO_EYES_SCALE);
        lv_obj_set_pos(view->gif, (int32_t)s_ui.width / 2 - HOME_EYES_SIDE / 2, HOME_EYES_PHOTO_EYES_Y);
    } else {
        lv_image_set_scale(view->gif, LV_SCALE_NONE);
        lv_obj_set_pos(view->gif, view->normal_x, view->normal_y);
    }
}

static void home_eyes_clear_photo_locked(system_ui_home_eyes_handle_t view)
{
    if (!view->photo_visible && !view->photo_layer) {
        return;
    }
    if (view->photo_layer) {
        lv_obj_delete(view->photo_layer);
    }
    view->photo_layer = NULL;
    view->photo_frame = NULL;
    view->photo_image = NULL;
    free(view->photo_pixels);
    view->photo_pixels = NULL;
    view->photo_visible = false;
    view->photo_ready_to_clear = false;
    home_eyes_apply_layout(view);
    ESP_LOGI(SYSTEM_UI_TAG, "Photo preview cleared");
}

static bool home_eyes_create_photo_layer(system_ui_home_eyes_handle_t view)
{
    view->photo_layer = lv_obj_create(s_ui.home_tile);
    if (!view->photo_layer) {
        return false;
    }
    lv_obj_remove_style_all(view->photo_layer);
    lv_obj_set_pos(view->photo_layer, 0, 0);
    lv_obj_set_size(view->photo_layer, (int32_t)s_ui.width, HOME_EYES_PHOTO_LAYER_H);
    lv_obj_set_style_bg_color(view->photo_layer, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(view->photo_layer, LV_OPA_COVER, 0);
    lv_obj_remove_flag(view->photo_layer, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);

    view->photo_frame = lv_obj_create(view->photo_layer);
    if (!view->photo_frame) {
        return false;
    }
    lv_obj_remove_style_all(view->photo_frame);
    lv_obj_set_pos(view->photo_frame, HOME_EYES_PHOTO_X, HOME_EYES_PHOTO_Y);
    lv_obj_set_size(view->photo_frame, HOME_EYES_PHOTO_W, HOME_EYES_PHOTO_H);
    lv_obj_set_style_bg_opa(view->photo_frame, LV_OPA_TRANSP, 0);
    lv_obj_set_style_radius(view->photo_frame, HOME_EYES_PHOTO_RADIUS, 0);
    lv_obj_set_style_border_width(view->photo_frame, 0, 0);
    lv_obj_set_style_clip_corner(view->photo_frame, true, 0);
    lv_obj_remove_flag(view->photo_frame, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);

    view->photo_image = lv_image_create(view->photo_frame);
    if (!view->photo_image) {
        return false;
    }
    lv_obj_remove_flag(view->photo_image, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_pos(view->photo_image, HOME_EYES_PHOTO_PAD, HOME_EYES_PHOTO_PAD);
    lv_obj_set_size(view->photo_image, HOME_EYES_PHOTO_IMG_W, HOME_EYES_PHOTO_IMG_H);
    lv_obj_set_style_radius(view->photo_image, HOME_EYES_PHOTO_RADIUS, 0);
    lv_obj_set_style_clip_corner(view->photo_image, true, 0);
    return true;
}

static void home_eyes_show_photo_locked(system_ui_home_eyes_handle_t view, const char *path)
{
    uint8_t *jpeg = NULL;
    size_t jpeg_size = 0;
    if (!home_eyes_read_photo_file(path, &jpeg, &jpeg_size)) {
        return;
    }
    uint8_t *pixels = NULL;
    esp_err_t err = home_eyes_decode_photo(jpeg, jpeg_size, &pixels);
    free(jpeg);
    if (err != ESP_OK) {
        ESP_LOGW(SYSTEM_UI_TAG, "Photo preview decode failed: %s", esp_err_to_name(err));
        return;
    }

    if (!view->photo_layer && !home_eyes_create_photo_layer(view)) {
        ESP_LOGW(SYSTEM_UI_TAG, "Photo preview layer allocation failed");
        free(pixels);
        if (view->photo_layer) {
            lv_obj_delete(view->photo_layer);
            view->photo_layer = NULL;
        }
        view->photo_frame = NULL;
        view->photo_image = NULL;
        return;
    }
    free(view->photo_pixels);
    view->photo_pixels = pixels;
    memset(&view->photo_dsc, 0, sizeof(view->photo_dsc));
    view->photo_dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
    view->photo_dsc.header.cf = LV_COLOR_FORMAT_RGB565;
    view->photo_dsc.header.w = HOME_EYES_PHOTO_IMG_W;
    view->photo_dsc.header.h = HOME_EYES_PHOTO_IMG_H;
    view->photo_dsc.header.stride = HOME_EYES_PHOTO_IMG_W * sizeof(uint16_t);
    view->photo_dsc.data_size = HOME_EYES_PHOTO_IMG_W * HOME_EYES_PHOTO_IMG_H * sizeof(uint16_t);
    view->photo_dsc.data = pixels;
    lv_image_set_src(view->photo_image, &view->photo_dsc);

    view->photo_visible = true;
    view->photo_ready_to_clear = false;
    home_eyes_apply_layout(view);
    ESP_LOGI(SYSTEM_UI_TAG, "Photo preview shown: %s (%dx%d)", path, HOME_EYES_PHOTO_IMG_W, HOME_EYES_PHOTO_IMG_H);
}

static void home_eyes_process_photo_request(system_ui_home_eyes_handle_t view)
{
    char path[SYSTEM_UI_PATH_MAX];
    uint32_t generation;
    bool pending = false;
    taskENTER_CRITICAL(&s_manual_lock);
    generation = s_photo_generation;
    if (generation != view->photo_seen_generation) {
        memcpy(path, s_photo_path, sizeof(path));
        pending = true;
    }
    taskEXIT_CRITICAL(&s_manual_lock);
    if (!pending) {
        return;
    }
    view->photo_seen_generation = generation;
    if (path[0]) {
        home_eyes_show_photo_locked(view, path);
    } else {
        home_eyes_clear_photo_locked(view);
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

    home_eyes_process_photo_request(view);

    system_ui_agent_activity_t activity;
    esp_err_t err = s_ui.get_agent_activity(&activity, s_ui.agent_activity_ctx);
    if (err != ESP_OK) {
        /* Keep the current face while activity polling is transiently unavailable. */
        return;
    }
    if (view->photo_visible) {
        if (activity.phase == SYSTEM_UI_AGENT_IDLE) {
            view->photo_ready_to_clear = true;
        } else if (view->photo_ready_to_clear &&
                   (activity.phase == SYSTEM_UI_AGENT_WORKING || activity.phase == SYSTEM_UI_AGENT_WAITING)) {
            home_eyes_clear_photo_locked(view);
        }
    }
    int index = home_eyes_pick_index(view, &activity, esp_timer_get_time());
    home_eyes_show_index(view, index);
    home_eyes_apply_layout(view);
}

void system_ui_home_eyes_set_visible_locked(bool visible)
{
    system_ui_home_eyes_handle_t view = s_ui.home_eyes;
    if (!view) {
        return;
    }
    if (visible) {
        lv_obj_remove_flag(view->gif, LV_OBJ_FLAG_HIDDEN);
        if (view->photo_layer) {
            lv_obj_remove_flag(view->photo_layer, LV_OBJ_FLAG_HIDDEN);
        }
        lv_timer_resume(view->timer);
        lv_timer_ready(view->timer);
        if (lv_gif_is_loaded(view->gif)) {
            lv_gif_resume(view->gif);
        }
    } else {
        lv_obj_add_flag(view->gif, LV_OBJ_FLAG_HIDDEN);
        if (view->photo_layer) {
            lv_obj_add_flag(view->photo_layer, LV_OBJ_FLAG_HIDDEN);
        }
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
    if (view->photo_layer) {
        lv_obj_delete(view->photo_layer);
    }
    free(view->photo_pixels);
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

    view->photo_seen_generation = s_photo_generation;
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
    view->normal_x = gif_x;
    view->normal_y = gif_y;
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

esp_err_t system_ui_eyes_show_photo(const char *path)
{
    if (!path || !path[0] || strlen(path) >= SYSTEM_UI_PATH_MAX) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!s_ui.started || !s_ui.home_eyes) {
        return ESP_ERR_INVALID_STATE;
    }
    taskENTER_CRITICAL(&s_manual_lock);
    memcpy(s_photo_path, path, strlen(path) + 1);
    s_photo_generation++;
    taskEXIT_CRITICAL(&s_manual_lock);
    ESP_LOGI(SYSTEM_UI_TAG, "Photo preview requested: %s", path);
    return ESP_OK;
}

esp_err_t system_ui_eyes_clear_photo(void)
{
    taskENTER_CRITICAL(&s_manual_lock);
    s_photo_path[0] = '\0';
    s_photo_generation++;
    taskEXIT_CRITICAL(&s_manual_lock);
    return ESP_OK;
}

#endif /* CONFIG_SYSTEM_UI_HOME_EYES */