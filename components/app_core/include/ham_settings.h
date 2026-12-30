// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define HAM_SETTINGS_MAGIC 0x48414D31u
#define HAM_SETTINGS_URL_MAX 260

typedef struct {
    double lat, lon, alt_m;
    float timezone_hours;
    int volume, tone_hz, wpm;
    char custom_url[HAM_SETTINGS_URL_MAX];
} ham_settings_t;

typedef struct {
    uint32_t magic;
    ham_settings_t settings;
} stored_ham_settings_t;

#ifdef __cplusplus
}
#endif
