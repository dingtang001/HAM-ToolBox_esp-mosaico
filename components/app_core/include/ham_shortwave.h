// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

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

typedef struct {
    bool valid;
    bool fresh;
    int sunspots;
    float solar_flux;
    int a_index;
    int k_index;
    char xray[8];
    float solar_wind_km_s;
    float magnetic_field_nt;
    char geomag[16];
    int8_t hf_day[4];
    int8_t hf_night[4];
    int64_t updated_unix;
} ham_space_weather_t;

size_t ham_hf_band_count(void);
const ham_hf_band_t *ham_hf_band_at(size_t index);

/** Approximate solar elevation in degrees for a UTC Unix timestamp. */
double ham_solar_elevation_deg(double latitude_deg, double longitude_deg, long long unix_sec);

/** Return 0 poor, 1 fair, or 2 good for a band at the given solar elevation. */
int ham_hf_condition(const ham_hf_band_t *band, double solar_elevation_deg);
int ham_hf_condition_with_weather(const ham_hf_band_t *band,
                                  double solar_elevation_deg,
                                  const ham_space_weather_t *space);
const char *ham_hf_condition_text(int condition);

/** Parse the compact HamQSL/N0NBH solar XML bulletin. */
bool ham_space_weather_parse_xml(const char *xml, ham_space_weather_t *out);

#ifdef __cplusplus
}
#endif
