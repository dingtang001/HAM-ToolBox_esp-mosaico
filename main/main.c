// SPDX-License-Identifier: Apache-2.0
#include <string.h>

#include "app_config.h"
#include "app_display.h"
#include "app_ham.h"
#include "app_media.h"
#include "esp_iris.h"
#include "esp_iris_service_profiles.h"
#include "esp_log.h"
#include "esp_gsp_debug.h"
#include "iris_ota_support.h"
#include "iris_screen_mirror.h"
#include "mbedtls/platform_util.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "ui_bundle.h"

static const char *TAG = "ham_toolbox";

static struct {
    esp_gsp_handle_t ui;
    app_ham_handle_t controller;
} application;

static esp_err_t pointer_rpc(const esp_iris_rpc_request_t *request,
                             uint8_t *response, size_t response_capacity,
                             size_t *response_size, void *user_ctx)
{
    if (!request || !response || !response_size ||
            request->payload_size != ESP_IRIS_POINTER_MESSAGE_SIZE ||
            response_capacity < ESP_IRIS_POINTER_MESSAGE_SIZE) {
        return ESP_ERR_INVALID_SIZE;
    }
    const uint8_t *payload = request->payload;
    if (payload[0] > 2 || payload[1] != 0 || payload[6] != 0 || payload[7] != 0) {
        return ESP_ERR_INVALID_ARG;
    }
    const int16_t x = (int16_t)((uint16_t)payload[2] | ((uint16_t)payload[3] << 8));
    const int16_t y = (int16_t)((uint16_t)payload[4] | ((uint16_t)payload[5] << 8));
    if (esp_gsp_inject_touch((esp_gsp_handle_t)user_ctx, x, y, payload[0] != 2) != ESP_OK) {
        return ESP_FAIL;
    }
    memcpy(response, payload, ESP_IRIS_POINTER_MESSAGE_SIZE);
    *response_size = ESP_IRIS_POINTER_MESSAGE_SIZE;
    return ESP_OK;
}

void app_main(void)
{
    ESP_ERROR_CHECK_WITHOUT_ABORT(esp_iris_boot_probe());
    ESP_ERROR_CHECK(nvs_flash_init());
    iris_ota_support_start();

    esp_gsp_config_t config;
    const esp_err_t err = ui_bundle_open(&config);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "GSP UI unavailable (0x%x); Recovery RPC remains active", err);
        return;
    }
    ESP_ERROR_CHECK_WITHOUT_ABORT(app_ham_attach_font(&config));
    (void)esp_gsp_config_set(&config, ESP_GSP_FIELD_FREETYPE_CACHE_GLYPHS, 12);
    (void)esp_gsp_config_set(&config, ESP_GSP_FIELD_FREETYPE_GLYPH_MAX_PX, 96);

    esp_gsp_esp_lcd_config_t display;
    const esp_err_t display_err = app_display_init(&display);
    if (display_err != ESP_OK) {
        ESP_LOGE(TAG, "Display unavailable (0x%x); Recovery RPC remains active", display_err);
        return;
    }
    /* Chinese question text, satellite names and decoded CW use FreeType. */
    display.task_stack_size_freetype = 65536;
    display.task_stack_psram = false;
    ESP_ERROR_CHECK(iris_screen_mirror_init());
    ESP_ERROR_CHECK(esp_gsp_esp_lcd_start(&config, &display, &application.ui));
    ESP_ERROR_CHECK(iris_screen_mirror_attach(application.ui));
    const esp_err_t pointer_err = esp_iris_rpc_register(
        ESP_IRIS_POINTER_SERVICE_ID, ESP_IRIS_POINTER_METHOD_ID,
        pointer_rpc, application.ui);
    if (pointer_err != ESP_OK) {
        ESP_LOGW(TAG, "Pointer RPC unavailable (%s)", esp_err_to_name(pointer_err));
    }

    /* Start Wi-Fi, media workers and the IMU only after GSP owns its DMA2D
     * resources. GSP's DMA2D init allocates internal-RAM locks; bringing up
     * the network stack first can exhaust that heap and abort recovery. */
    app_config_wifi_t wifi;
    const esp_err_t wifi_err = app_config_load_wifi(&wifi);
    if (wifi_err == ESP_OK) {
        ESP_LOGI(TAG, "Shared Wi-Fi configuration available");
    } else if (wifi_err == ESP_ERR_NVS_NOT_FOUND) {
        ESP_LOGI(TAG, "Wi-Fi unconfigured; configure it in Vibe Mode");
    } else {
        ESP_LOGW(TAG, "Shared Wi-Fi configuration unavailable (%s)", esp_err_to_name(wifi_err));
    }
    ESP_ERROR_CHECK_WITHOUT_ABORT(app_media_start(
        wifi_err == ESP_OK ? wifi.ssid : NULL,
        wifi_err == ESP_OK ? wifi.password : NULL));
    mbedtls_platform_zeroize(&wifi, sizeof(wifi));

    ESP_ERROR_CHECK(app_ham_create(application.ui, &application.controller));
    ESP_LOGI(TAG, "HAM Toolbox ready");
}
