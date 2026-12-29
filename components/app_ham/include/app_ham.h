// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <stdint.h>
#include "esp_gsp.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct app_ham *app_ham_handle_t;

typedef struct {
    uint32_t page;
    uint32_t exam_answered;
    uint32_t exam_correct;
    uint32_t exam_bank;
    esp_gsp_err_t last_error;
} app_ham_snapshot_t;

/** Create the portable HAM Toolbox controller for an open GSP UI. */
esp_gsp_err_t app_ham_create(esp_gsp_handle_t ui, app_ham_handle_t *out_handle);

/** Read a small state snapshot for diagnostics and host tests. */
esp_gsp_err_t app_ham_read(app_ham_handle_t handle, app_ham_snapshot_t *out_snapshot);

/** Queue a simulator/diagnostic page fling: -1 left, +1 right, -2 up, +2 down. */
bool app_ham_inject_gesture(app_ham_handle_t handle, int direction);

/** Quiesce callbacks, delete timers and release controller state. */
esp_gsp_err_t app_ham_destroy(app_ham_handle_t *handle);

#ifdef ESP_PLATFORM
/** Attach the embedded subset CJK font for runtime FreeType fallback. */
esp_err_t app_ham_attach_font(esp_gsp_config_t *config);
#endif

#ifdef __cplusplus
}
#endif
