// SPDX-License-Identifier: Apache-2.0
#include <stdio.h>

#include "app_ham.h"
#include "gsp_sim_bridge.h"

static struct {
    app_ham_handle_t controller;
} backend;

esp_gsp_err_t gsp_bridge_app_init(esp_gsp_handle_t ui)
{
    return app_ham_create(ui, &backend.controller);
}

void gsp_bridge_app_deinit(esp_gsp_handle_t ui)
{
    (void)ui;
    app_ham_snapshot_t snapshot;
    if (app_ham_read(backend.controller, &snapshot) == ESP_GSP_OK) {
        fprintf(stderr, "ham_backend: page=%u exam=%u/%u bank=%u last_error=%d\n",
                (unsigned)snapshot.page, (unsigned)snapshot.exam_correct,
                (unsigned)snapshot.exam_answered, (unsigned)snapshot.exam_bank,
                (int)snapshot.last_error);
    }
    const esp_gsp_err_t err = app_ham_destroy(&backend.controller);
    if (err != ESP_GSP_OK) {
        fprintf(stderr, "ham_backend: cleanup failed (%d)\n", (int)err);
    }
}
