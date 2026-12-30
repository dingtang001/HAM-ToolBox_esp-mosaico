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

/** Build a simplified Chinese province/city/county address from a
 * BigDataCloud reverse-geocode JSON response. */
bool ham_geo_address_parse(const char *json, char *out, size_t capacity);

/** Convert a Maidenhead locator (2, 4, 6, or 8 characters) to the center of
 * its grid square. Whitespace and case are ignored. */
bool ham_grid_to_latlon(const char *grid, double *out_lat, double *out_lon);

/** Clamp and wrap settings to safe operating ranges. */
double ham_clamp_lat(double lat);
double ham_clamp_lon(double lon);
double ham_clamp_alt(double alt_m);
float ham_clamp_timezone(float hours);

/** Return the Mosaico display rotation (0/90/180/270 degrees) that keeps
 * the square panel upright for a filtered BMI270 X/Y gravity vector.
 * Returns -1 while the board is nearly flat or diagonal. */
int ham_gravity_display_rotation(float x_g, float y_g);

#ifdef __cplusplus
}
#endif
