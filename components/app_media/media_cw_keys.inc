/* Included by app_media.c: interaction-module keys, LDR and LEDs. */

#define CW_KEY_DOT 1
#define CW_KEY_DASH 2
#define CW_KEY_DEBOUNCE_SAMPLES 3
#define INTERACT_DISCOVERY_MS 100
#define INTERACT_RETRY_MS 500

static void interact_worker(void *arg)
{
    (void)arg;
    mosaico_interact_handle_t interact = NULL;
    mosaico_interact_info_t info = {0};
    const uint8_t events[2] = {CW_KEY_DOT, CW_KEY_DASH};
    bool stable[2] = {false, false};
    int debounce[2] = {0, 0};
    bool ldr_filtered = false;
    int ldr_smoothed = 0;
    unsigned poll_count = 0;
    bool absence_logged = false;

    for (;;) {
        if (!interact) {
            mosaico_interact_config_t config = MOSAICO_INTERACT_DEFAULT_CONFIG();
            config.discovery_timeout_ms = INTERACT_DISCOVERY_MS;
            config.button_mode = MOSAICO_INTERACT_BUTTON_MODE_GPIO;
            /* This module has no functional LED output; keep all six WS2812s dark. */
            config.led_brightness = 0;
            esp_err_t err = mosaico_interact_open(&config, &interact);
            if (err != ESP_OK) {
                if (interact) {
                    (void)mosaico_interact_close(interact);
                    interact = NULL;
                }
                if (!absence_logged) {
                    ESP_LOGI(TAG, "Interaction module not detected; LDR/CW keys and LEDs inactive");
                    absence_logged = true;
                }
                vTaskDelay(pdMS_TO_TICKS(INTERACT_RETRY_MS));
                continue;
            }
            absence_logged = false;
            memset(&info, 0, sizeof(info));
            if (mosaico_interact_get_info(interact, &info) != ESP_OK) {
                (void)mosaico_interact_close(interact);
                interact = NULL;
                vTaskDelay(pdMS_TO_TICKS(INTERACT_RETRY_MS));
                continue;
            }
            (void)mosaico_interact_led_clear(interact);
            memset(stable, 0, sizeof(stable));
            memset(debounce, 0, sizeof(debounce));
            ldr_filtered = false;
            ldr_smoothed = 0;
            poll_count = 0;
            ESP_LOGI(TAG, "Interaction module ready: slot=%s mode=GPIO LEDs off",
                     info.slot == MOSAICO_MODULE_MGR_SLOT_LEFT ? "left" : "right");
        }

        mosaico_module_mgr_info_t module;
        if (mosaico_module_mgr_get_info(info.slot, &module) == ESP_OK &&
                module.presence == MOSAICO_MODULE_PRESENCE_ABSENT) {
            (void)mosaico_interact_close(interact);
            interact = NULL;
            vTaskDelay(pdMS_TO_TICKS(INTERACT_RETRY_MS));
            continue;
        }

        mosaico_interact_inputs_t inputs;
        if (mosaico_interact_read_inputs(interact, &inputs) != ESP_OK) {
            vTaskDelay(pdMS_TO_TICKS(50));
            continue;
        }

        const bool pressed[2] = {inputs.left_pressed, inputs.right_pressed};
        for (int i = 0; i < 2; ++i) {
            if (pressed[i] != stable[i]) {
                if (++debounce[i] >= CW_KEY_DEBOUNCE_SAMPLES) {
                    stable[i] = pressed[i];
                    debounce[i] = 0;
                    if (pressed[i] && s_media.cw_key_events) {
                        const uint8_t event = events[i];
                        (void)xQueueSend(s_media.cw_key_events, &event, 0);
                    }
                }
            } else {
                debounce[i] = 0;
            }
        }

        if ((++poll_count % 5U) == 0U) {
            const int percent = inputs.light_level;
            ldr_smoothed = ldr_filtered ? (ldr_smoothed * 3 + percent + 2) / 4 : percent;
            ldr_filtered = true;
            if (!atomic_load(&s_media.brightness_manual)) {
                int bright = 25 + (ldr_smoothed * 70 + 50) / 100;
                bright = ((bright + 2) / 5) * 5;
                if (bright < 20) bright = 20;
                if (bright > 95) bright = 95;
                atomic_store(&s_media.brightness_target, bright);
            }
        }
        vTaskDelay(pdMS_TO_TICKS(10));
    }
}
