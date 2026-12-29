// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    const char *name;
    const char *range_mhz;
    const char *usage;
    float low_mhz;
    float high_mhz;
    float day_score;   /* 0 poor .. 1 good */
    float night_score; /* 0 poor .. 1 good */
} ham_hf_band_t;

size_t ham_hf_band_count(void);
const ham_hf_band_t *ham_hf_band_at(size_t index);

/** Approximate solar elevation in degrees for a UTC Unix timestamp. */
double ham_solar_elevation_deg(double latitude_deg, double longitude_deg, long long unix_sec);

/** Return 0 poor, 1 fair, or 2 good for a band at the given solar elevation. */
int ham_hf_condition(const ham_hf_band_t *band, double solar_elevation_deg);
const char *ham_hf_condition_text(int condition);

#ifdef __cplusplus
}
#endif
