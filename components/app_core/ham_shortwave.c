// SPDX-License-Identifier: Apache-2.0
#include "ham_shortwave.h"

#include <math.h>
#include <stdint.h>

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

const char *ham_hf_condition_text(int condition)
{
    static const char *const names[] = {"差", "一般", "良好"};
    return condition >= 0 && condition <= 2 ? names[condition] : names[0];
}
