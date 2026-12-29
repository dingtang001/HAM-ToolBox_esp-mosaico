// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    int norad;
    const char *name;
    const char *short_name;
    const char *mode;
    const char *downlink_mhz;
    const char *uplink_mhz;
    const char *line1;
    const char *line2;
} ham_satellite_t;

typedef struct {
    double azimuth_deg;   /* North = 0, clockwise 0..360. */
    double elevation_deg; /* Horizon = 0, zenith = 90. */
    double range_km;
    double sub_lat_deg;
    double sub_lon_deg;
    double sub_alt_km;
} ham_sat_position_t;

typedef struct {
    int64_t aos_unix;
    int64_t tca_unix;
    int64_t los_unix;
    float max_elevation_deg;
    float aos_azimuth_deg;
    float tca_azimuth_deg;
    float los_azimuth_deg;
} ham_sat_pass_t;

size_t ham_satellite_count(void);
const ham_satellite_t *ham_satellite_at(size_t index);

/** Apply one CelesTrak active-CSV row when its NORAD id is in the curated set. */
bool ham_satellite_apply_csv_line(const char *csv_line);

/** Propagate a TLE with a compact J2/Kepler model and compute observer look angles.
 * Altitude is in metres; returns false for invalid input. */
bool ham_sat_position(const ham_satellite_t *sat, int64_t unix_sec,
                      double observer_lat_deg, double observer_lon_deg,
                      double observer_alt_m, ham_sat_position_t *out);

/** Predict visible passes (elevation > 0 deg) in the next hours_ahead hours.
 * Returns the number written, up to max_passes. */
size_t ham_sat_predict_passes(const ham_satellite_t *sat, int64_t from_unix,
                              int hours_ahead, double observer_lat_deg,
                              double observer_lon_deg, double observer_alt_m,
                              ham_sat_pass_t *out, size_t max_passes);

#ifdef __cplusplus
}
#endif
