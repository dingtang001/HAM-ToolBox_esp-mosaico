// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    const char *name;
    double lat;
    double lon;
    double alt_m;
    float timezone_hours;
} ham_city_t;

/** Return the nearest curated Chinese city name for a coordinate. */
const char *ham_city_name(double lat, double lon);
bool ham_city_preset(size_t index, const char **name, double *lat, double *lon,
                     double *alt_m, float *timezone_hours);

/** Clamp and wrap settings to safe operating ranges. */
double ham_clamp_lat(double lat);
double ham_clamp_lon(double lon);
double ham_clamp_alt(double alt_m);
float ham_clamp_timezone(float hours);

#ifdef __cplusplus
}
#endif
