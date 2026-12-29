// SPDX-License-Identifier: Apache-2.0
#include "ham_sat.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define PI 3.14159265358979323846
#define DEG2RAD (PI / 180.0)
#define RAD2DEG (180.0 / PI)
#define MU_KM3_S2 398600.4418
#define EARTH_RADIUS_KM 6378.137

typedef struct {
    double epoch_jd;
    double inclination_rad;
    double raan_rad;
    double eccentricity;
    double arg_perigee_rad;
    double mean_anomaly_rad;
    double mean_motion_rad_s;
} tle_elements_t;

static bool parse_field(const char *line, size_t start, size_t length, double *out)
{
    char buf[24];
    if (length >= sizeof(buf) || !line || strlen(line) < start + length) {
        return false;
    }
    memcpy(buf, line + start, length);
    buf[length] = '\0';
    char *end = NULL;
    const double value = strtod(buf, &end);
    if (end == buf) {
        return false;
    }
    *out = value;
    return true;
}

static bool parse_tle(const ham_satellite_t *sat, tle_elements_t *out)
{
    if (!sat || !sat->line1 || !sat->line2 || !out) {
        return false;
    }
    char epoch_year_buf[4] = {0};
    if (strlen(sat->line1) < 63 || strlen(sat->line2) < 63) {
        return false;
    }
    memcpy(epoch_year_buf, sat->line1 + 18, 2);
    double year = strtod(epoch_year_buf, NULL);
    year += year < 57.0 ? 2000.0 : 1900.0;
    double day_of_year = 0.0;
    double incl = 0.0, raan = 0.0, ecc = 0.0, argp = 0.0, mean = 0.0, motion = 0.0;
    if (!parse_field(sat->line1, 20, 12, &day_of_year) ||
            !parse_field(sat->line2, 8, 8, &incl) ||
            !parse_field(sat->line2, 17, 8, &raan) ||
            !parse_field(sat->line2, 26, 7, &ecc) ||
            !parse_field(sat->line2, 34, 8, &argp) ||
            !parse_field(sat->line2, 43, 8, &mean) ||
            !parse_field(sat->line2, 52, 11, &motion) || motion <= 0.0) {
        return false;
    }
    /* Julian day at Jan 1 00:00 UTC of the TLE epoch year. */
    int y = (int)year;
    int m = 1;
    int d = 1;
    if (m <= 2) {
        y -= 1;
        m += 12;
    }
    const int a = y / 100;
    const int b = 2 - a + a / 4;
    const double jan0 = floor(365.25 * (y + 4716)) + floor(30.6001 * (m + 1)) + d + b - 1524.5;
    out->epoch_jd = jan0 + (day_of_year - 1.0);
    out->inclination_rad = incl * DEG2RAD;
    out->raan_rad = raan * DEG2RAD;
    out->eccentricity = ecc * 1e-7;
    out->arg_perigee_rad = argp * DEG2RAD;
    out->mean_anomaly_rad = mean * DEG2RAD;
    out->mean_motion_rad_s = motion * 2.0 * PI / 86400.0;
    return out->eccentricity >= 0.0 && out->eccentricity < 0.95;
}

static double gmst_rad(double jd)
{
    double deg = 280.46061837 + 360.98564736629 * (jd - 2451545.0);
    deg = fmod(deg, 360.0);
    if (deg < 0.0) {
        deg += 360.0;
    }
    return deg * DEG2RAD;
}

static void eci_to_ecef(const double eci[3], double gmst, double ecef[3])
{
    const double c = cos(gmst);
    const double s = sin(gmst);
    ecef[0] = c * eci[0] + s * eci[1];
    ecef[1] = -s * eci[0] + c * eci[1];
    ecef[2] = eci[2];
}

static void observer_ecef(double lat_deg, double lon_deg, double alt_m, double out[3])
{
    const double lat = lat_deg * DEG2RAD;
    const double lon = lon_deg * DEG2RAD;
    const double f = 1.0 / 298.257223563;
    const double e2 = f * (2.0 - f);
    const double n = EARTH_RADIUS_KM / sqrt(1.0 - e2 * sin(lat) * sin(lat));
    const double h = alt_m / 1000.0;
    out[0] = (n + h) * cos(lat) * cos(lon);
    out[1] = (n + h) * cos(lat) * sin(lon);
    out[2] = (n * (1.0 - e2) + h) * sin(lat);
}

bool ham_sat_position(const ham_satellite_t *sat, int64_t unix_sec,
                      double observer_lat_deg, double observer_lon_deg,
                      double observer_alt_m, ham_sat_position_t *out)
{
    tle_elements_t t;
    if (!out || !parse_tle(sat, &t) || observer_lat_deg < -90.0 || observer_lat_deg > 90.0 ||
            observer_lon_deg < -180.0 || observer_lon_deg > 180.0) {
        return false;
    }
    const double jd = 2440587.5 + (double)unix_sec / 86400.0;
    const double elapsed = jd - t.epoch_jd;
    /* Linear RAAN drift from J2 captures the dominant secular TLE effect. */
    const double n = sqrt(MU_KM3_S2 / pow(t.mean_motion_rad_s == 0.0 ? 1.0 :
                                         MU_KM3_S2 / pow(t.mean_motion_rad_s, 2.0), 3.0));
    const double a = pow(MU_KM3_S2 / (t.mean_motion_rad_s * t.mean_motion_rad_s), 1.0 / 3.0);
    (void)n;
    const double raan_dot = -1.5 * 1.08262668e-3 * pow(EARTH_RADIUS_KM / a, 2.0) *
                            t.mean_motion_rad_s * cos(t.inclination_rad) /
                            ((1.0 - t.eccentricity * t.eccentricity) * (1.0 - t.eccentricity * t.eccentricity));
    const double raan = t.raan_rad + raan_dot * elapsed * 86400.0;
    const double mean = t.mean_anomaly_rad + t.mean_motion_rad_s * elapsed * 86400.0;
    double ecc_anom = mean;
    for (int i = 0; i < 8; ++i) {
        const double delta = (ecc_anom - t.eccentricity * sin(ecc_anom) - mean) /
                             (1.0 - t.eccentricity * cos(ecc_anom));
        ecc_anom -= delta;
        if (fabs(delta) < 1e-10) {
            break;
        }
    }
    const double cos_e = cos(ecc_anom);
    const double sin_e = sin(ecc_anom);
    const double r = a * (1.0 - t.eccentricity * cos_e);
    const double x_orb = a * (cos_e - t.eccentricity);
    const double y_orb = a * sqrt(1.0 - t.eccentricity * t.eccentricity) * sin_e;
    const double cos_w = cos(t.arg_perigee_rad), sin_w = sin(t.arg_perigee_rad);
    const double cos_i = cos(t.inclination_rad), sin_i = sin(t.inclination_rad);
    const double cos_o = cos(raan), sin_o = sin(raan);
    double eci[3];
    eci[0] = (cos_o * cos_w - sin_o * sin_w * cos_i) * x_orb +
             (-cos_o * sin_w - sin_o * cos_w * cos_i) * y_orb;
    eci[1] = (sin_o * cos_w + cos_o * sin_w * cos_i) * x_orb +
             (-sin_o * sin_w + cos_o * cos_w * cos_i) * y_orb;
    eci[2] = (sin_w * sin_i) * x_orb + (cos_w * sin_i) * y_orb;
    const double gmst = gmst_rad(jd);
    double sat_ecef[3];
    eci_to_ecef(eci, gmst, sat_ecef);
    double obs[3];
    observer_ecef(observer_lat_deg, observer_lon_deg, observer_alt_m, obs);
    const double dx = sat_ecef[0] - obs[0];
    const double dy = sat_ecef[1] - obs[1];
    const double dz = sat_ecef[2] - obs[2];
    const double lat = observer_lat_deg * DEG2RAD;
    const double lon = observer_lon_deg * DEG2RAD;
    const double east = -sin(lon) * dx + cos(lon) * dy;
    const double north = -sin(lat) * cos(lon) * dx - sin(lat) * sin(lon) * dy + cos(lat) * dz;
    const double up = cos(lat) * cos(lon) * dx + cos(lat) * sin(lon) * dy + sin(lat) * dz;
    const double range = sqrt(east * east + north * north + up * up);
    double az = atan2(east, north) * RAD2DEG;
    if (az < 0.0) {
        az += 360.0;
    }
    out->azimuth_deg = az;
    out->elevation_deg = asin(up / range) * RAD2DEG;
    out->range_km = range;
    out->sub_lon_deg = atan2(sat_ecef[1], sat_ecef[0]) * RAD2DEG;
    out->sub_lat_deg = atan2(sat_ecef[2], sqrt(sat_ecef[0] * sat_ecef[0] + sat_ecef[1] * sat_ecef[1])) * RAD2DEG;
    out->sub_alt_km = r - EARTH_RADIUS_KM;
    return true;
}

static double crossing_fraction(double t0, double e0, double t1, double e1)
{
    const double denom = e1 - e0;
    if (fabs(denom) < 1e-9) {
        return 1.0;
    }
    double f = -e0 / denom;
    if (f < 0.0) {
        f = 0.0;
    } else if (f > 1.0) {
        f = 1.0;
    }
    return t0 + (t1 - t0) * f;
}

size_t ham_sat_predict_passes(const ham_satellite_t *sat, int64_t from_unix,
                              int hours_ahead, double observer_lat_deg,
                              double observer_lon_deg, double observer_alt_m,
                              ham_sat_pass_t *out, size_t max_passes)
{
    if (!sat || !out || max_passes == 0 || hours_ahead <= 0 || hours_ahead > 168) {
        return 0;
    }
    const int64_t step = 20;
    const int64_t end = from_unix + (int64_t)hours_ahead * 3600;
    ham_sat_position_t p0, p1;
    if (!ham_sat_position(sat, from_unix, observer_lat_deg, observer_lon_deg, observer_alt_m, &p0)) {
        return 0;
    }
    size_t count = 0;
    bool active = p0.elevation_deg > 0.0;
    ham_sat_pass_t current;
    memset(&current, 0, sizeof(current));
    if (active) {
        current.aos_unix = from_unix;
        current.tca_unix = from_unix;
        current.max_elevation_deg = (float)p0.elevation_deg;
        current.aos_azimuth_deg = (float)p0.azimuth_deg;
        current.tca_azimuth_deg = (float)p0.azimuth_deg;
    }
    for (int64_t t0 = from_unix; t0 + step <= end && count < max_passes; t0 += step) {
        const int64_t t1 = t0 + step;
        p1 = p0;
        if (!ham_sat_position(sat, t1, observer_lat_deg, observer_lon_deg, observer_alt_m, &p1)) {
            break;
        }
        if (!active && p1.elevation_deg > 0.0) {
            active = true;
            memset(&current, 0, sizeof(current));
            current.aos_unix = (int64_t)llround(crossing_fraction((double)t0, p0.elevation_deg,
                                                                  (double)t1, p1.elevation_deg));
            current.aos_azimuth_deg = (float)p1.azimuth_deg;
            current.tca_unix = t1;
            current.max_elevation_deg = (float)p1.elevation_deg;
            current.tca_azimuth_deg = (float)p1.azimuth_deg;
        } else if (active && p1.elevation_deg > current.max_elevation_deg) {
            current.max_elevation_deg = (float)p1.elevation_deg;
            current.tca_unix = t1;
            current.tca_azimuth_deg = (float)p1.azimuth_deg;
        } else if (active && p1.elevation_deg <= 0.0) {
            current.los_unix = (int64_t)llround(crossing_fraction((double)t0, p0.elevation_deg,
                                                                  (double)t1, p1.elevation_deg));
            current.los_azimuth_deg = (float)p1.azimuth_deg;
            if (current.los_unix > current.aos_unix + 30) {
                out[count++] = current;
            }
            active = false;
        }
        p0 = p1;
    }
    return count;
}
