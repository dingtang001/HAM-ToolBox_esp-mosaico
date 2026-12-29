// SPDX-License-Identifier: Apache-2.0
#include "ham_util.h"

#include <math.h>
#include <stddef.h>

static const ham_city_t s_cities[] = {
    {"哈尔滨", 45.8038, 126.5349, 150.0, 8.0f},
    {"北京", 39.9042, 116.4074, 50.0, 8.0f},
    {"上海", 31.2304, 121.4737, 10.0, 8.0f},
    {"广州", 23.1291, 113.2644, 20.0, 8.0f},
    {"成都", 30.5728, 104.0668, 500.0, 8.0f},
    {"西安", 34.3416, 108.9398, 400.0, 8.0f},
    {"乌鲁木齐", 43.8256, 87.6168, 800.0, 8.0f},
};

const char *ham_city_name(double lat, double lon)
{
    const ham_city_t *best = &s_cities[0];
    double best_d = 1e30;
    for (size_t i = 0; i < sizeof(s_cities) / sizeof(s_cities[0]); ++i) {
        const double dlat = lat - s_cities[i].lat;
        const double dlon = lon - s_cities[i].lon;
        const double d = dlat * dlat + dlon * dlon;
        if (d < best_d) {
            best_d = d;
            best = &s_cities[i];
        }
    }
    return best->name;
}

bool ham_city_preset(size_t index, const char **name, double *lat, double *lon,
                     double *alt_m, float *timezone_hours)
{
    if (index >= sizeof(s_cities) / sizeof(s_cities[0])) return false;
    const ham_city_t *city = &s_cities[index];
    if (name) *name = city->name;
    if (lat) *lat = city->lat;
    if (lon) *lon = city->lon;
    if (alt_m) *alt_m = city->alt_m;
    if (timezone_hours) *timezone_hours = city->timezone_hours;
    return true;
}

double ham_clamp_lat(double lat)
{
    if (!isfinite(lat)) {
        return 0.0;
    }
    return lat < -90.0 ? -90.0 : (lat > 90.0 ? 90.0 : lat);
}

double ham_clamp_lon(double lon)
{
    if (!isfinite(lon)) {
        return 0.0;
    }
    while (lon > 180.0) {
        lon -= 360.0;
    }
    while (lon < -180.0) {
        lon += 360.0;
    }
    return lon;
}

double ham_clamp_alt(double alt_m)
{
    if (!isfinite(alt_m)) {
        return 0.0;
    }
    return alt_m < -100.0 ? -100.0 : (alt_m > 9000.0 ? 9000.0 : alt_m);
}

float ham_clamp_timezone(float hours)
{
    if (!isfinite(hours)) {
        return 0.0f;
    }
    return hours < -12.0f ? -12.0f : (hours > 14.0f ? 14.0f : hours);
}
