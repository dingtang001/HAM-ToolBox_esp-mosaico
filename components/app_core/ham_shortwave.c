// SPDX-License-Identifier: Apache-2.0
#include "ham_shortwave.h"

#include <ctype.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PI 3.14159265358979323846
#define DEG2RAD (PI / 180.0)
#define RAD2DEG (180.0 / PI)

static const ham_hf_band_t s_bands[] = {
    {"160m", "1.800-2.000 MHz", "夜间近距 / 数字模式", 1.80f, 2.00f, 0.15f, 0.85f},
    {"80m", "3.500-3.900 MHz", "夜间中近距 / CW·SSB", 3.50f, 3.90f, 0.35f, 0.95f},
    {"60m", "5.3515-5.3665 MHz", "黄昏夜间 / 窄带", 5.3515f, 5.3665f, 0.35f, 0.85f},
    {"40m", "7.000-7.200 MHz", "全天可用 / 早晚更佳", 7.00f, 7.20f, 0.65f, 0.90f},
    {"30m", "10.100-10.150 MHz", "日间 DX / CW·数字", 10.10f, 10.15f, 0.90f, 0.55f},
    {"20m", "14.000-14.350 MHz", "日间远距主力 / CW·SSB", 14.00f, 14.35f, 1.00f, 0.35f},
    {"17m", "18.068-18.168 MHz", "日间 DX / 黄昏补充", 18.068f, 18.168f, 0.95f, 0.30f},
    {"15m", "21.000-21.450 MHz", "日间远距 / 高太阳活动更佳", 21.00f, 21.45f, 0.90f, 0.15f},
    {"12m", "24.890-24.990 MHz", "日间高速 DX", 24.89f, 24.99f, 0.80f, 0.08f},
    {"10m", "28.000-29.700 MHz", "日间 / 高活动期强传播", 28.00f, 29.70f, 0.75f, 0.05f},
    {"6m", "50.000–54.000 MHz", "日间 / Es 偶发传播", 50.00f, 54.00f, 0.50f, 0.02f},
};

size_t ham_hf_band_count(void)
{
    return sizeof(s_bands) / sizeof(s_bands[0]);
}

const ham_hf_band_t *ham_hf_band_at(size_t index)
{
    return index < ham_hf_band_count() ? &s_bands[index] : NULL;
}

double ham_solar_elevation_deg(double latitude_deg, double longitude_deg, long long unix_sec)
{
    /* NOAA low-precision solar position; adequate for day/night band guidance. */
    const double jd = 2440587.5 + (double)unix_sec / 86400.0;
    const double n = jd - 2451545.0;
    const double mean_lon = fmod(280.460 + 0.9856474 * n, 360.0);
    const double g = fmod(357.528 + 0.9856003 * n, 360.0) * DEG2RAD;
    const double ecliptic_lon = (mean_lon + 1.915 * sin(g) + 0.020 * sin(2.0 * g)) * DEG2RAD;
    const double obliquity = (23.439 - 0.0000004 * n) * DEG2RAD;
    const double decl = asin(sin(obliquity) * sin(ecliptic_lon));
    double ra = atan2(cos(obliquity) * sin(ecliptic_lon), cos(ecliptic_lon));
    const double gmst_deg = fmod(280.46061837 + 360.98564736629 * n, 360.0);
    const double hour_angle = gmst_deg * DEG2RAD + longitude_deg * DEG2RAD - ra;
    const double lat = latitude_deg * DEG2RAD;
    double sin_el = sin(lat) * sin(decl) + cos(lat) * cos(decl) * cos(hour_angle);
    if (sin_el > 1.0) {
        sin_el = 1.0;
    } else if (sin_el < -1.0) {
        sin_el = -1.0;
    }
    return asin(sin_el) * RAD2DEG;
}

int ham_hf_condition(const ham_hf_band_t *band, double solar_elevation_deg)
{
    if (!band) {
        return 0;
    }
    /* Smooth transition around sunrise/sunset instead of a hard binary switch. */
    double day_weight = (solar_elevation_deg + 6.0) / 12.0;
    if (day_weight < 0.0) {
        day_weight = 0.0;
    } else if (day_weight > 1.0) {
        day_weight = 1.0;
    }
    const double score = band->night_score * (1.0 - day_weight) + band->day_score * day_weight;
    if (score >= 0.68) {
        return 2;
    }
    if (score >= 0.32) {
        return 1;
    }
    return 0;
}

int ham_hf_condition_with_weather(const ham_hf_band_t *band,
                                  double solar_elevation_deg,
                                  const ham_space_weather_t *space)
{
    int condition = ham_hf_condition(band, solar_elevation_deg);
    if (!band || !space || !space->valid) return condition;
    int adjustment = 0;
    if (space->k_index >= 7) adjustment -= 2;
    else if (space->k_index >= 5) adjustment -= 1;

    if (space->k_index <= 3 && band->low_mhz >= 14.0f) {
        if (space->sunspots >= 100 || space->solar_flux >= 120.0f) adjustment += 1;
        else if (space->sunspots < 50 && space->solar_flux < 80.0f) adjustment -= 1;
    }

    if (solar_elevation_deg > 20.0 && band->low_mhz < 10.0f &&
            space->k_index < 5 &&
            (space->xray[0] == 'M' || space->xray[0] == 'X')) {
        adjustment -= 1;
    }
    condition += adjustment;
    if (condition < 0) condition = 0;
    if (condition > 2) condition = 2;
    return condition;
}

static void xml_trim_copy(char *out, size_t capacity, const char *start,
                          const char *end)
{
    if (!out || capacity == 0) return;
    out[0] = '\0';
    if (!start || !end || end < start) return;
    while (start < end && isspace((unsigned char)*start)) start++;
    while (end > start && isspace((unsigned char)end[-1])) end--;
    size_t length = (size_t)(end - start);
    if (length + 1 > capacity) length = capacity - 1;
    memcpy(out, start, length);
    out[length] = '\0';
}

static bool xml_simple_text(const char *xml, const char *tag, char *out,
                            size_t capacity)
{
    if (!xml || !tag || !out || capacity == 0) return false;
    char open[40], close[44];
    const int open_length = snprintf(open, sizeof(open), "<%s>", tag);
    const int close_length = snprintf(close, sizeof(close), "</%s>", tag);
    if (open_length <= 0 || close_length <= 0 ||
            (size_t)open_length >= sizeof(open) ||
            (size_t)close_length >= sizeof(close)) return false;
    const char *start = strstr(xml, open);
    if (!start) return false;
    start += (size_t)open_length;
    const char *end = strstr(start, close);
    if (!end) return false;
    xml_trim_copy(out, capacity, start, end);
    return out[0] != '\0';
}

static bool xml_int_value(const char *xml, const char *tag, int *out)
{
    char text[40];
    if (!xml_simple_text(xml, tag, text, sizeof(text)) || !out) return false;
    char *end = NULL;
    const long value = strtol(text, &end, 10);
    if (end == text) return false;
    *out = (int)value;
    return true;
}

static bool xml_float_value(const char *xml, const char *tag, float *out)
{
    char text[48];
    if (!xml_simple_text(xml, tag, text, sizeof(text)) || !out) return false;
    char *end = NULL;
    const float value = strtof(text, &end);
    if (end == text) return false;
    *out = value;
    return true;
}

static int xml_band_condition(const char *xml, const char *name, const char *time)
{
    if (!xml || !name || !time) return -1;
    char open[96];
    const int length = snprintf(open, sizeof(open),
                                "<band name=\"%s\" time=\"%s\">", name, time);
    if (length <= 0 || (size_t)length >= sizeof(open)) return -1;
    const char *start = strstr(xml, open);
    if (!start) return -1;
    start += (size_t)length;
    const char *end = strchr(start, '<');
    char text[24];
    xml_trim_copy(text, sizeof(text), start, end ? end : start + strlen(start));
    if (!text[0]) return -1;
    const char first = (char)tolower((unsigned char)text[0]);
    if (first == 'g') return 2;
    if (first == 'f') return 1;
    if (first == 'p') return 0;
    return -1;
}

bool ham_space_weather_parse_xml(const char *xml, ham_space_weather_t *out)
{
    if (!xml || !out) return false;
    ham_space_weather_t parsed;
    memset(&parsed, 0, sizeof(parsed));
    for (int i = 0; i < 4; ++i) {
        parsed.hf_day[i] = -1;
        parsed.hf_night[i] = -1;
    }
    if (!xml_int_value(xml, "sunspots", &parsed.sunspots) ||
            !xml_float_value(xml, "solarflux", &parsed.solar_flux) ||
            !xml_int_value(xml, "aindex", &parsed.a_index) ||
            !xml_int_value(xml, "kindex", &parsed.k_index) ||
            !xml_float_value(xml, "solarwind", &parsed.solar_wind_km_s) ||
            !xml_float_value(xml, "magneticfield", &parsed.magnetic_field_nt)) {
        return false;
    }
    (void)xml_simple_text(xml, "xray", parsed.xray, sizeof(parsed.xray));
    (void)xml_simple_text(xml, "geomagfield", parsed.geomag, sizeof(parsed.geomag));
    static const char *const groups[4] = {"80m-40m", "30m-20m", "17m-15m", "12m-10m"};
    for (int i = 0; i < 4; ++i) {
        parsed.hf_day[i] = (int8_t)xml_band_condition(xml, groups[i], "day");
        parsed.hf_night[i] = (int8_t)xml_band_condition(xml, groups[i], "night");
    }
    parsed.valid = true;
    *out = parsed;
    return true;
}

const char *ham_hf_condition_text(int condition)
{
    static const char *const names[] = {"差", "一般", "良好"};
    return condition >= 0 && condition <= 2 ? names[condition] : names[0];
}
