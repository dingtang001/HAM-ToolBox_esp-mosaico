/* Included by app_media.c: interaction-module mechanical keys for CW dot/dash. */

#include "bsp/subboard.h"
#include "driver/gpio.h"
#include "driver/i2c_master.h"

#define INTERACT_BOARD_TYPE 0x16
#define CW_KEY_DOT 1
#define CW_KEY_DASH 2
#define CW_KEY_DEBOUNCE_SAMPLES 3
#if CONFIG_IDF_TARGET_ESP32S31
#define INTERACT_LDR_ZERO_CODE 2196
#define INTERACT_LDR_HIGH_CODE 4393
#endif

static int interact_ldr_percent(adc_oneshot_unit_handle_t adc, adc_channel_t channel)
{
    if (!adc) return -1;
    int raw = 0;
    if (adc_oneshot_read(adc, channel, &raw) != ESP_OK) return -1;
#if CONFIG_IDF_TARGET_ESP32S31
    const bool inverted = (channel & 1U) == 0;
    int level = inverted ? INTERACT_LDR_ZERO_CODE - raw : raw - INTERACT_LDR_ZERO_CODE;
    const int span = inverted ? INTERACT_LDR_ZERO_CODE : INTERACT_LDR_HIGH_CODE - INTERACT_LDR_ZERO_CODE;
#else
    int level = raw;
    const int span = 4095;
#endif
    if (level < 0) level = 0;
    if (level > span) level = span;
    return span > 0 ? (level * 100 + span / 2) / span : 0;
}

static void interact_apply_brightness(void)
{
    const int target = atomic_load(&s_media.brightness_target);
    const int applied = atomic_load(&s_media.brightness_applied);
    if (target < 0 || target > 100 || target == applied) return;
    if (bsp_display_brightness_set(target) == ESP_OK) {
        atomic_store(&s_media.brightness_applied, target);
    }
}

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
    bool interaction_found = false;
    bsp_subboard_slot_t slot = BSP_SUBBOARD_SLOT_LEFT;
    gpio_num_t pins[2] = {GPIO_NUM_NC, GPIO_NUM_NC};
    const uint8_t events[2] = {CW_KEY_DOT, CW_KEY_DASH};
    bool stable[2] = {false, false};
    int debounce[2] = {0, 0};
    adc_oneshot_unit_handle_t adc = NULL;
    adc_channel_t ldr_channel = ADC_CHANNEL_0;
    bool ldr_filtered = false;
    int ldr_smoothed = 0;
    unsigned poll_count = 0;

    interaction_found = interact_detect_slot(&slot);
    if (!interaction_found) {
        ESP_LOGI(TAG, "Interaction module not detected; LDR/CW physical keys disabled");
    } else {
        const gpio_num_t dot_pin = bsp_subboard_map_gpio(slot, GPIO_NUM_13);
        const gpio_num_t dash_pin = bsp_subboard_map_gpio(slot, GPIO_NUM_12);
        pins[0] = dot_pin;
        pins[1] = dash_pin;
        const gpio_config_t config = {
            .pin_bit_mask = (1ULL << dot_pin) | (1ULL << dash_pin),
            .mode = GPIO_MODE_INPUT,
            .pull_up_en = GPIO_PULLUP_ENABLE,
            .pull_down_en = GPIO_PULLDOWN_DISABLE,
            .intr_type = GPIO_INTR_DISABLE,
        };
        if (gpio_config(&config) != ESP_OK) {
            ESP_LOGW(TAG, "Interaction CW keys GPIO setup failed");
            pins[0] = GPIO_NUM_NC;
            pins[1] = GPIO_NUM_NC;
        }
        const gpio_num_t ldr_pin = bsp_subboard_map_gpio(slot, GPIO_NUM_53);
        adc_unit_t unit = ADC_UNIT_1;
        if (adc_oneshot_io_to_channel(ldr_pin, &unit, &ldr_channel) == ESP_OK) {
            const adc_oneshot_unit_init_cfg_t unit_config = {
                .unit_id = unit,
                .ulp_mode = ADC_ULP_MODE_DISABLE,
            };
            if (adc_oneshot_new_unit(&unit_config, &adc) == ESP_OK) {
                const adc_oneshot_chan_cfg_t channel_config = {
                    .bitwidth = ADC_BITWIDTH_DEFAULT,
#if SOC_ADC_ATTEN_NUM <= 1
                    .atten = ADC_ATTEN_DB_0,
#else
                    .atten = ADC_ATTEN_DB_12,
#endif
                };
                if (adc_oneshot_config_channel(adc, ldr_channel, &channel_config) != ESP_OK) {
                    (void)adc_oneshot_del_unit(adc);
                    adc = NULL;
                }
            }
        }
        ESP_LOGI(TAG, "Interaction module ready: slot=%s CW dot=GPIO%d dash=GPIO%d LDR=GPIO%d(%s)",
                 slot == BSP_SUBBOARD_SLOT_LEFT ? "left" : "right",
                 (int)dot_pin, (int)dash_pin, (int)ldr_pin, adc ? "adc" : "unavailable");
    }

    for (;;) {
        if (interaction_found) {
            for (int i = 0; i < 2; ++i) {
                if (pins[i] == GPIO_NUM_NC) continue;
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
            if (adc && (++poll_count % 10U) == 0U) {
                const int percent = interact_ldr_percent(adc, ldr_channel);
                if (percent >= 0) {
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
            }
        }
        interact_apply_brightness();
        vTaskDelay(pdMS_TO_TICKS(10));
    }
}
