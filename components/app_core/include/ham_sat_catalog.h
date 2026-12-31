// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "ham_sat.h"

#ifdef __cplusplus
extern "C" {
#endif

#define HAM_SAT_CATALOG_MAX_RESULTS 16

typedef struct {
    uint32_t norad;
    int64_t epoch_unix;
    float mean_motion;
    float eccentricity;
    float inclination_deg;
    float raan_deg;
    float arg_perigee_deg;
    float mean_anomaly_deg;
    char name[28];
} ham_sat_gp_t;

/** Bind a compact HSAT v2 curated-amateur catalog; the buffer must remain valid. */
bool ham_sat_catalog_bind(const void *blob, size_t size);
size_t ham_sat_catalog_count(void);
bool ham_sat_catalog_at(size_t index, ham_sat_gp_t *out);
bool ham_sat_catalog_find_norad(uint32_t norad, ham_sat_gp_t *out);

/** Case-insensitive substring search over name and NORAD number.
 * Writes up to max_results starting at match offset and reports total matches. */
size_t ham_sat_catalog_search(const char *query, size_t offset,
                              ham_sat_gp_t *out, size_t max_results,
                              size_t *total_matches);

bool ham_sat_gp_position(const ham_sat_gp_t *sat, int64_t unix_sec,
                         double observer_lat_deg, double observer_lon_deg,
                         double observer_alt_m, ham_sat_position_t *out);

size_t ham_sat_gp_predict_passes(const ham_sat_gp_t *sat, int64_t from_unix,
                                 int hours_ahead, double observer_lat_deg,
                                 double observer_lon_deg, double observer_alt_m,
                                 ham_sat_pass_t *out, size_t max_passes);

void ham_sat_catalog_encode_header(uint8_t header[12], uint32_t count);
void ham_sat_catalog_encode_record(const ham_sat_gp_t *sat, uint8_t record[64]);

#ifdef __cplusplus
}
#endif
