// SPDX-License-Identifier: Apache-2.0
#include "ham_util.h"

#include <ctype.h>
#include <math.h>
#include <stddef.h>
#include <string.h>

#include "cJSON.h"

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

static bool append_address_part(char *out, size_t capacity, size_t *length,
                                const char *part)
{
    if (!part || !part[0]) return true;
    const size_t part_len = strlen(part);
    if (*length >= capacity - 1) return true;
    size_t take = part_len;
    const size_t room = capacity - 1 - *length;
    if (take > room) {
        take = room;
        while (take > 0 && ((unsigned char)part[take] & 0xC0u) == 0x80u) take--;
    }
    memcpy(out + *length, part, take);
    *length += take;
    out[*length] = '\0';
    return take == part_len;
}

static bool append_unique_address(char *out, size_t capacity, size_t *length,
                                  const char *seen[], size_t *seen_count,
                                  size_t seen_capacity, const char *part)
{
    if (!part || !part[0]) return true;
    for (size_t i = 0; i < *seen_count; ++i) {
        if (strcmp(seen[i], part) == 0) return true;
    }
    if (*seen_count >= seen_capacity) return true;
    seen[*seen_count] = part;
    (*seen_count)++;
    return append_address_part(out, capacity, length, part);
}

bool ham_geo_address_parse(const char *json, char *out, size_t capacity)
{
    if (!json || !out || capacity < 2) return false;
    out[0] = '\0';
    cJSON *root = cJSON_Parse(json);
    if (!root) return false;

    const char *seen[3] = {0};
    size_t seen_count = 0;
    size_t length = 0;
    cJSON *info = cJSON_GetObjectItem(root, "localityInfo");
    cJSON *admin = info ? cJSON_GetObjectItem(info, "administrative") : NULL;
    if (cJSON_IsArray(admin)) {
        cJSON *item = NULL;
        cJSON_ArrayForEach(item, admin) {
            if (!cJSON_IsObject(item)) continue;
            cJSON *level = cJSON_GetObjectItem(item, "adminLevel");
            cJSON *name = cJSON_GetObjectItem(item, "name");
            if (!cJSON_IsNumber(level) || !cJSON_IsString(name) || !name->valuestring) continue;
            if (level->valueint < 4 || level->valueint > 6) continue;
            (void)append_unique_address(out, capacity, &length, seen, &seen_count,
                                        sizeof(seen) / sizeof(seen[0]), name->valuestring);
            if (seen_count >= sizeof(seen) / sizeof(seen[0])) break;
        }
    }

    if (length == 0) {
        static const char *const fallback[] = {"principalSubdivision", "city", "locality"};
        for (size_t i = 0; i < sizeof(fallback) / sizeof(fallback[0]); ++i) {
            cJSON *item = cJSON_GetObjectItem(root, fallback[i]);
            if (!cJSON_IsString(item) || !item->valuestring) continue;
            (void)append_unique_address(out, capacity, &length, seen, &seen_count,
                                        sizeof(seen) / sizeof(seen[0]), item->valuestring);
        }
    }
    cJSON_Delete(root);
    return length > 0;
}

bool ham_grid_to_latlon(const char *grid, double *out_lat, double *out_lon)
{
    if (!grid || !out_lat || !out_lon) return false;
    char value[16];
    size_t length = 0;
    for (const char *p = grid; *p && length + 1 < sizeof(value); ++p) {
        if (*p == ' ' || *p == '\t') continue;
        value[length++] = (char)toupper((unsigned char)*p);
    }
    value[length] = '\0';
    if (length < 2 || length > 8 || (length & 1U) != 0) return false;
    if (value[0] < 'A' || value[0] > 'R' || value[1] < 'A' || value[1] > 'R') return false;
    double lon = (value[0] - 'A') * 20.0 - 180.0;
    double lat = (value[1] - 'A') * 10.0 - 90.0;
    if (length >= 4) {
        if (!isdigit((unsigned char)value[2]) || !isdigit((unsigned char)value[3])) return false;
        lon += (value[2] - '0') * 2.0;
        lat += (value[3] - '0') * 1.0;
    }
    if (length >= 6) {
        if (value[4] < 'A' || value[4] > 'X' || value[5] < 'A' || value[5] > 'X') return false;
        lon += (value[4] - 'A') * (2.0 / 24.0);
        lat += (value[5] - 'A') * (1.0 / 24.0);
    }
    if (length >= 8) {
        if (!isdigit((unsigned char)value[6]) || !isdigit((unsigned char)value[7])) return false;
        lon += (value[6] - '0') * (2.0 / 240.0);
        lat += (value[7] - '0') * (1.0 / 240.0);
    }
    if (length == 2) { lon += 10.0; lat += 5.0; }
    else if (length == 4) { lon += 1.0; lat += 0.5; }
    else if (length == 6) { lon += 1.0 / 24.0; lat += 0.5 / 24.0; }
    else if (length == 8) { lon += 1.0 / 240.0; lat += 0.5 / 240.0; }
    *out_lat = lat;
    *out_lon = lon;
    return true;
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

int ham_gravity_display_rotation(float x_g, float y_g)
{
    if (!isfinite(x_g) || !isfinite(y_g)) return -1;
    const float horizontal = sqrtf(x_g * x_g + y_g * y_g);
    if (horizontal < 0.55f) return -1;
    const float ax = fabsf(x_g);
    const float ay = fabsf(y_g);
    if (ax > ay * 1.22f) return x_g > 0.0f ? 90 : 270;
    if (ay > ax * 1.22f) return y_g > 0.0f ? 0 : 180;
    return -1;
}
