/* Included by app_media.c: interaction-module mechanical keys for CW dot/dash. */

#include "bsp/subboard.h"
#include "driver/gpio.h"
#include "driver/i2c_master.h"

#define INTERACT_BOARD_TYPE 0x16
#define CW_KEY_DOT 1
#define CW_KEY_DASH 2
#define CW_KEY_DEBOUNCE_SAMPLES 3

static bool interact_detect_slot(bsp_subboard_slot_t *out_slot)
{
    if (!out_slot) return false;
    if (bsp_subboard_init() != ESP_OK) return false;
    i2c_master_bus_handle_t bus = bsp_subboard_get_i2c_bus();
    if (!bus) return false;
    for (int slot = 0; slot < BSP_SUBBOARD_SLOT_COUNT; ++slot) {
        uint8_t address = 0;
        if (bsp_subboard_eeprom_addr_from_slot((bsp_subboard_slot_t)slot, &address) != ESP_OK) {
            continue;
        }
        const i2c_device_config_t device_config = {
            .dev_addr_length = I2C_ADDR_BIT_LEN_7,
            .device_address = address,
            .scl_speed_hz = 100000,
        };
        i2c_master_dev_handle_t device = NULL;
        if (i2c_master_bus_add_device(bus, &device_config, &device) != ESP_OK) continue;
        uint8_t reg = 0;
        uint8_t descriptor[4] = {0};
        const esp_err_t err = i2c_master_transmit_receive(
            device, &reg, 1, descriptor, sizeof(descriptor), 100);
        (void)i2c_master_bus_rm_device(device);
        if (err == ESP_OK && memcmp(descriptor, "ESP", 3) == 0 &&
                descriptor[3] == INTERACT_BOARD_TYPE) {
            *out_slot = (bsp_subboard_slot_t)slot;
            return true;
        }
    }
    return false;
}

static void interact_worker(void *arg)
{
    (void)arg;
    bsp_subboard_slot_t slot;
    if (!interact_detect_slot(&slot)) {
        ESP_LOGI(TAG, "Interaction module not detected; CW physical keys disabled");
        s_media.interact_task = NULL;
        vTaskDelete(NULL);
        return;
    }
    const gpio_num_t dot_pin = bsp_subboard_map_gpio(slot, GPIO_NUM_13);
    const gpio_num_t dash_pin = bsp_subboard_map_gpio(slot, GPIO_NUM_12);
    const gpio_config_t config = {
        .pin_bit_mask = (1ULL << dot_pin) | (1ULL << dash_pin),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    if (gpio_config(&config) != ESP_OK) {
        ESP_LOGW(TAG, "Interaction CW keys GPIO setup failed");
        s_media.interact_task = NULL;
        vTaskDelete(NULL);
        return;
    }
    ESP_LOGI(TAG, "CW physical keys ready: slot=%s dot=GPIO%d dash=GPIO%d",
             slot == BSP_SUBBOARD_SLOT_LEFT ? "left" : "right",
             (int)dot_pin, (int)dash_pin);
    const gpio_num_t pins[2] = {dot_pin, dash_pin};
    const uint8_t events[2] = {CW_KEY_DOT, CW_KEY_DASH};
    bool stable[2] = {false, false};
    int debounce[2] = {0, 0};
    for (;;) {
        for (int i = 0; i < 2; ++i) {
            const bool pressed = gpio_get_level(pins[i]) == 0;
            if (pressed != stable[i]) {
                if (++debounce[i] >= CW_KEY_DEBOUNCE_SAMPLES) {
                    stable[i] = pressed;
                    debounce[i] = 0;
                    if (pressed && s_media.cw_key_events) {
                        const uint8_t event = events[i];
                        (void)xQueueSend(s_media.cw_key_events, &event, 0);
                    }
                }
            } else {
                debounce[i] = 0;
            }
        }
        vTaskDelay(pdMS_TO_TICKS(10));
    }
}
