/* Included by app_media.c: BMI270 directional fling detector. */
#if CONFIG_HAM_IMU_GESTURE_ENABLE
#include "bsp/imu.h"

static void imu_gesture_task(void *arg)
{
    (void)arg;
    if (bsp_imu_init() != ESP_OK || bsp_imu_start(&(bsp_imu_config_t)BSP_IMU_CONFIG_DEFAULT()) != ESP_OK) {
        ESP_LOGW(TAG, "BMI270 unavailable; IMU page gestures disabled");
        s_media.imu_task = NULL;
        vTaskDelete(NULL);
        return;
    }
    vTaskDelay(pdMS_TO_TICKS(120));
    float base_ax = 0.0f, base_ay = 0.0f, base_az = 0.0f;
    int calibrated = 0;
    for (int i = 0; i < 16; ++i) {
        float ax, ay, az;
        if (bsp_imu_get_accel(&ax, &ay, &az) == ESP_OK) {
            base_ax += ax; base_ay += ay; base_az += az; calibrated++;
        }
        vTaskDelay(pdMS_TO_TICKS(25));
    }
    if (calibrated > 0) {
        base_ax /= calibrated; base_ay /= calibrated; base_az /= calibrated;
    }
    TickType_t cooldown_until = 0;
    TickType_t last_wake = xTaskGetTickCount();
    for (;;) {
        float ax = 0, ay = 0, az = 0, gx = 0, gy = 0, gz = 0;
        const esp_err_t accel_err = bsp_imu_get_accel(&ax, &ay, &az);
        const esp_err_t gyro_err = bsp_imu_get_gyro(&gx, &gy, &gz);
        (void)az;
        const float dx = ax - base_ax;
        const float dy = ay - base_ay;
        const float score_x = fmaxf(fabsf(dx) / 0.95f, fabsf(gz) / 170.0f);
        const float score_y = fmaxf(fabsf(dy) / 0.95f, fabsf(gy) / 170.0f);
        const TickType_t now = xTaskGetTickCount();
        if ((accel_err == ESP_OK || gyro_err == ESP_OK) && now >= cooldown_until &&
                fmaxf(score_x, score_y) >= 1.0f) {
            int direction = 0;
            if (score_x >= score_y) {
                const float signed_x = fabsf(dx) > 0.35f ? dx : gz;
                direction = signed_x > 0.0f ? 1 : -1;
            } else {
                const float signed_y = fabsf(dy) > 0.35f ? dy : gy;
                direction = signed_y > 0.0f ? 2 : -2;
            }
            if (direction != 0) {
                atomic_store(&s_media.imu_gesture, direction);
                cooldown_until = now + pdMS_TO_TICKS(900);
            }
        }
        xTaskDelayUntil(&last_wake, pdMS_TO_TICKS(25));
    }
}
#endif

bool app_media_gesture_get(int *direction)
{
    if (!direction) return false;
#if CONFIG_HAM_IMU_GESTURE_ENABLE
    const int value = atomic_exchange(&s_media.imu_gesture, 0);
    if (value == 0) return false;
    *direction = value;
    return true;
#else
    (void)s_media;
    return false;
#endif
}
