/*
 * SPDX-FileCopyrightText: 2026 Espressif Systems (Shanghai) CO LTD
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include <stdint.h>

#include <stdbool.h>

#include "esp_err.h"
#include "system_ui_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Start the system UI, display session and event task
 *
 *        Idempotent when already started. Rolls back partial initialization on error.
 *
 * @param[in] config  Optional UI configuration, or NULL for defaults
 *
 * @return
 *       - ESP_OK                 On success, or already started
 *       - ESP_ERR_NO_MEM         Out of memory or task/queue creation failed
 *       - ESP_ERR_INVALID_STATE  Display handle is NULL or resolution is invalid
 *       - ESP_ERR_TIMEOUT        Timed out acquiring internal lock
 *       - Others                 Error from display_service, vibration init, or UI creation
 */
esp_err_t system_ui_start(const system_ui_config_t *config);

/**
 * @brief Stop the system UI and tear down its event task, LVGL views and display session
 */
void system_ui_stop(void);

/**
 * @brief Cooperatively shut down the system UI within a timeout
 *
 *        Signals the UI event task to stop and waits up to timeout_ms before tearing down
 *        the UI. On timeout, retains the task and view for a later retry.
 *
 * @param[in] timeout_ms  Maximum wait time for the event task to exit, in milliseconds
 *
 * @return
 *       - ESP_OK           On success
 *       - ESP_ERR_TIMEOUT  Event task did not exit in time
 *       - Others           Error from display_service_lock() during teardown
 */
esp_err_t system_ui_quiesce(uint32_t timeout_ms);

/**
 * @brief Check whether the system UI is currently started
 *
 * @return
 *       - true   Display service and system UI are both running
 *       - false  Stopped or display service lock unavailable
 */
bool system_ui_is_started(void);

/**
 * @brief Switch the display to the system UI home screen
 *
 * @return
 *       - ESP_OK                 On success
 *       - ESP_ERR_INVALID_STATE  System UI is not started, or an exclusive display session is active
 *       - Others                 Error from display_service_lock()
 */
esp_err_t system_ui_show_home(void);

/**
 * @brief Rebuild the home screen immediately, or defer until any exclusive display session exits
 *
 * @return
 *       - ESP_OK                 Home screen reloaded, or reload deferred
 *       - ESP_ERR_INVALID_STATE  System UI is not started
 *       - Others                 Error from display_service_lock() or home screen creation
 */
esp_err_t system_ui_reload_home(void);

/**
 * @brief Register launcher integration callbacks
 *
 * @param[in] callbacks  Callback table
 * @param[in] user_ctx   Opaque context passed to all callbacks
 *
 * @return
 *       - ESP_OK                 On success
 *       - ESP_ERR_INVALID_ARG    callbacks is NULL
 *       - ESP_ERR_INVALID_STATE  System UI is not started
 *       - ESP_ERR_NO_MEM         Failed to create callback mutex
 *       - ESP_ERR_TIMEOUT        Timed out acquiring callback mutex
 */
esp_err_t system_ui_set_callbacks(const system_ui_callbacks_t *callbacks, void *user_ctx);

/**
 * @brief Queue a network state update for the system UI home screen
 *
 *        Copies all borrowed strings before queuing to the UI event task.
 *
 * @param[in] state  Current network state snapshot
 *
 * @return
 *       - ESP_OK                 On success
 *       - ESP_ERR_INVALID_ARG    state is NULL
 *       - ESP_ERR_INVALID_STATE  System UI is not started or event queue is unavailable
 *       - ESP_ERR_TIMEOUT        Event queue remained full past the internal wait limit
 */
esp_err_t system_ui_update_network(const system_ui_network_state_t *state);

/**
 * @brief Trigger a short haptic click feedback pulse if supported by the board
 */
void system_ui_click_feedback(void);

/**
 * @brief Override the animated eyes on the home screen for a limited time
 *
 *        While an override is active it takes priority over the Agent activity
 *        mapping. When hold_ms expires the eyes resume following Agent phase.
 *        A later call replaces the previous override.
 *        Available when CONFIG_SYSTEM_UI_HOME_EYES is enabled.
 *
 *        The face is one of the ready-made Otto emoji GIF expressions
 *        (see otto_emoji_gif.h, 21 names): neutral, happy, laughing, funny,
 *        sad, angry, crying, loving, embarrassed, surprised, shocked,
 *        thinking, winking, cool, relaxed, delicious, kissy, confident,
 *        sleepy, silly, confused.
 *
 * @param[in] expression  Otto emoji GIF name, e.g. "happy" or "thinking"
 * @param[in] hold_ms     Duration of the override in milliseconds; 100..60000
 *
 * @return
 *       - ESP_OK                 Override accepted
 *       - ESP_ERR_INVALID_ARG    Unknown expression or hold_ms out of range
 *       - ESP_ERR_INVALID_STATE  System UI or its eyes widget is not running
 */
esp_err_t system_ui_eyes_set_expression(const char *expression, uint32_t hold_ms);

/**
 * @brief Clear any manual eyes override and follow Agent activity again
 *
 * @return ESP_OK
 */
esp_err_t system_ui_eyes_resume_auto(void);


/**
 * @brief Show a captured JPEG above the Otto eyes as a rounded preview card
 *
 *        The request is asynchronous: a System UI timer loads and scales the
 *        photo, shrinks/moves the eyes down, and replaces any previous photo.
 *        The preview stays until the next Agent question starts after an idle
 *        gap (or until system_ui_eyes_clear_photo is called).
 *        Available when CONFIG_SYSTEM_UI_HOME_EYES is enabled.
 *
 * @param[in] path  JPEG file VFS path (absolute), or a relative DATA/SYSTEM path
 *
 * @return
 *       - ESP_OK                 Request accepted
 *       - ESP_ERR_INVALID_ARG    path is NULL, empty or too long
 *       - ESP_ERR_INVALID_STATE  System UI or its eyes widget is not running
 */
esp_err_t system_ui_eyes_show_photo(const char *path);

/**
 * @brief Remove the photo preview and restore the full-size Otto eyes
 *
 * @return ESP_OK
 */
esp_err_t system_ui_eyes_clear_photo(void);

#ifdef __cplusplus
}
#endif