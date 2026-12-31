// SPDX-License-Identifier: Apache-2.0
#include "ham_sat_catalog.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#define PI 3.14159265358979323846
#define DEG2RAD (PI / 180.0)
#define RAD2DEG (180.0 / PI)
#define MU_KM3_S2 398600.4418
#define EARTH_RADIUS_KM 6378.137
#define HAM_SAT_CATALOG_VERSION 2u

typedef struct __attribute__((packed)) {
    char magic[4];
    uint32_t version;
    uint32_t count;
} catalog_header_t;

typedef struct __attribute__((packed)) {
    uint32_t norad;
    int64_t epoch_unix;
    float mean_motion;
    float eccentricity;
    float inclination_deg;
    float raan_deg;
    float arg_perigee_deg;
    float mean_anomaly_deg;
    char name[28];
} catalog_record_t;

static const uint8_t *s_blob;
static size_t s_blob_size;
static size_t s_count;

static void unpack_record(const catalog_record_t *src, ham_sat_gp_t *dst)
{
    memset(dst, 0, sizeof(*dst));
    dst->norad = src->norad;
    dst->epoch_unix = src->epoch_unix;
    dst->mean_motion = src->mean_motion;
    dst->eccentricity = src->eccentricity;
    dst->inclination_deg = src->inclination_deg;
    dst->raan_deg = src->raan_deg;
    dst->arg_perigee_deg = src->arg_perigee_deg;
    dst->mean_anomaly_deg = src->mean_anomaly_deg;
    memcpy(dst->name, src->name, sizeof(dst->name));
    dst->name[sizeof(dst->name) - 1] = '\0';
}

bool ham_sat_catalog_bind(const void *blob, size_t size)
{
    s_blob = NULL;
    s_blob_size = 0;
    s_count = 0;
    if (!blob || size < sizeof(catalog_header_t)) {
        return false;
    }
    catalog_header_t header;
    memcpy(&header, blob, sizeof(header));
    if (memcmp(header.magic, "HSAT", 4) != 0 ||
            header.version != HAM_SAT_CATALOG_VERSION ||
            header.count == 0 || header.count > 100000) {
        return false;
    }
    const size_t expected = sizeof(header) + (size_t)header.count * sizeof(catalog_record_t);
    if (size < expected) {
        return false;
    }
    s_blob = blob;
    s_blob_size = size;
    s_count = header.count;
    return true;
}

size_t ham_sat_catalog_count(void)
{
    return s_count;
}

static const catalog_record_t *record_at(size_t index)
{
    if (!s_blob || index >= s_count) {
        return NULL;
    }
    return (const catalog_record_t *)(s_blob + sizeof(catalog_header_t) +
                                      index * sizeof(catalog_record_t));
}

bool ham_sat_catalog_at(size_t index, ham_sat_gp_t *out)
{
    const catalog_record_t *record = record_at(index);
    if (!record || !out) {
        return false;
    }
    unpack_record(record, out);
    return true;
}

static bool contains_icase(const char *text, const char *query)
{
    if (!query || !query[0]) {
        return true;
    }
    size_t qlen = strlen(query);
    for (const char *p = text; *p; ++p) {
        size_t i = 0;
        while (i < qlen && p[i] &&
               tolower((unsigned char)p[i]) == tolower((unsigned char)query[i])) {
            i++;
        }
        if (i == qlen) {
            return true;
        }
    }
    return false;
}

static bool record_matches(const catalog_record_t *record, const char *query)
{
    if (!query || !query[0]) {
        return true;
    }
    char name[29];
    memcpy(name, record->name, 28);
    name[28] = '\0';
    if (contains_icase(name, query)) {
        return true;
    }
    char norad[12];
    snprintf(norad, sizeof(norad), "%u", (unsigned)record->norad);
    return contains_icase(norad, query);
}

size_t ham_sat_catalog_search(const char *query, size_t offset,
                              ham_sat_gp_t *out, size_t max_results,
                              size_t *total_matches)
{
    size_t total = 0;
    size_t written = 0;
    for (size_t i = 0; i < s_count; ++i) {
        const catalog_record_t *record = record_at(i);
        if (!record || !record_matches(record, query)) {
            continue;
        }
        if (total >= offset && written < max_results && out) {
            unpack_record(record, &out[written++]);
        }
        total++;
    }
    if (total_matches) {
        *total_matches = total;
    }
    return written;
}

bool ham_sat_catalog_find_norad(uint32_t norad, ham_sat_gp_t *out)
{
    size_t low = 0;
    size_t high = s_count;
    while (low < high) {
        const size_t mid = low + (high - low) / 2;
        const catalog_record_t *record = record_at(mid);
        if (!record) {
            return false;
        }
        if (record->norad == norad) {
            return out ? (unpack_record(record, out), true) : true;
        }
        if (record->norad < norad) {
            low = mid + 1;
        } else {
            high = mid;
        }
    }
    return false;
}

static double gmst_rad(double jd)
{
    double deg = fmod(280.46061837 + 360.98564736629 * (jd - 2451545.0), 360.0);
    if (deg < 0.0) deg += 360.0;
    return deg * DEG2RAD;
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

bool ham_sat_gp_position(const ham_sat_gp_t *sat, int64_t unix_sec,
                         double observer_lat_deg, double observer_lon_deg,
                         double observer_alt_m, ham_sat_position_t *out)
{
    if (!sat || !out || sat->mean_motion <= 0.0f || sat->eccentricity < 0.0f ||
            sat->eccentricity >= 0.95f || observer_lat_deg < -90.0 ||
            observer_lat_deg > 90.0 || observer_lon_deg < -180.0 || observer_lon_deg > 180.0) {
        return false;
    }
    const double jd = 2440587.5 + (double)unix_sec / 86400.0;
    const double epoch_jd = 2440587.5 + (double)sat->epoch_unix / 86400.0;
    const double elapsed = jd - epoch_jd;
    const double n_s = (double)sat->mean_motion * 2.0 * PI / 86400.0;
    const double ecc = sat->eccentricity;
    const double incl = sat->inclination_deg * DEG2RAD;
    const double a = pow(MU_KM3_S2 / (n_s * n_s), 1.0 / 3.0);
    const double raan_dot = -1.5 * 1.08262668e-3 * pow(EARTH_RADIUS_KM / a, 2.0) * n_s *
                            cos(incl) / ((1.0 - ecc * ecc) * (1.0 - ecc * ecc));
    const double raan = sat->raan_deg * DEG2RAD + raan_dot * elapsed * 86400.0;
    const double mean = sat->mean_anomaly_deg * DEG2RAD + n_s * elapsed * 86400.0;
    double e = mean;
    for (int i = 0; i < 8; ++i) {
        const double delta = (e - ecc * sin(e) - mean) / (1.0 - ecc * cos(e));
        e -= delta;
        if (fabs(delta) < 1e-10) break;
    }
    const double x_orb = a * (cos(e) - ecc);
    const double y_orb = a * sqrt(1.0 - ecc * ecc) * sin(e);
    const double argp = sat->arg_perigee_deg * DEG2RAD;
    const double cw = cos(argp), sw = sin(argp), ci = cos(incl), si = sin(incl);
    const double co = cos(raan), so = sin(raan);
    const double xi[3] = {
        (co * cw - so * sw * ci) * x_orb + (-co * sw - so * cw * ci) * y_orb,
        (so * cw + co * sw * ci) * x_orb + (-so * sw + co * cw * ci) * y_orb,
        (sw * si) * x_orb + (cw * si) * y_orb,
    };
    const double gmst = gmst_rad(jd);
    const double cg = cos(gmst), sg = sin(gmst);
    const double sat_ecef[3] = {
        cg * xi[0] + sg * xi[1],
        -sg * xi[0] + cg * xi[1],
        xi[2],
    };
    double obs[3];
    observer_ecef(observer_lat_deg, observer_lon_deg, observer_alt_m, obs);
    const double dx = sat_ecef[0] - obs[0];
    const double dy = sat_ecef[1] - obs[1];
    const double dz = sat_ecef[2] - obs[2];
    const double lat = observer_lat_deg * DEG2RAD, lon = observer_lon_deg * DEG2RAD;
    const double east = -sin(lon) * dx + cos(lon) * dy;
    const double north = -sin(lat) * cos(lon) * dx - sin(lat) * sin(lon) * dy + cos(lat) * dz;
    const double up = cos(lat) * cos(lon) * dx + cos(lat) * sin(lon) * dy + sin(lat) * dz;
    const double range = sqrt(east * east + north * north + up * up);
    double az = atan2(east, north) * RAD2DEG;
    if (az < 0.0) az += 360.0;
    out->azimuth_deg = az;
    out->elevation_deg = asin(up / range) * RAD2DEG;
    out->range_km = range;
    out->sub_lon_deg = atan2(sat_ecef[1], sat_ecef[0]) * RAD2DEG;
    out->sub_lat_deg = atan2(sat_ecef[2], sqrt(sat_ecef[0] * sat_ecef[0] +
                                               sat_ecef[1] * sat_ecef[1])) * RAD2DEG;
    out->sub_alt_km = sqrt(sat_ecef[0] * sat_ecef[0] + sat_ecef[1] * sat_ecef[1] +
                           sat_ecef[2] * sat_ecef[2]) - EARTH_RADIUS_KM;
    return true;
}

static double crossing(int64_t t0, double e0, int64_t t1, double e1)
{
    const double d = e1 - e0;
    double f = fabs(d) < 1e-9 ? 1.0 : -e0 / d;
    if (f < 0.0) f = 0.0;
    if (f > 1.0) f = 1.0;
    return (double)t0 + (double)(t1 - t0) * f;
}

size_t ham_sat_gp_predict_passes(const ham_sat_gp_t *sat, int64_t from_unix,
                                 int hours_ahead, double observer_lat_deg,
                                 double observer_lon_deg, double observer_alt_m,
                                 ham_sat_pass_t *out, size_t max_passes)
{
    if (!sat || !out || max_passes == 0 || hours_ahead <= 0 || hours_ahead > 72) return 0;
    const int64_t step = 20;
    const int64_t end = from_unix + (int64_t)hours_ahead * 3600;
    ham_sat_position_t p0, p1;
    if (!ham_sat_gp_position(sat, from_unix, observer_lat_deg, observer_lon_deg,
                             observer_alt_m, &p0)) return 0;
    bool active = p0.elevation_deg > 0.0;
    size_t count = 0;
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
        if (!ham_sat_gp_position(sat, t1, observer_lat_deg, observer_lon_deg,
                                 observer_alt_m, &p1)) break;
        if (!active && p1.elevation_deg > 0.0) {
            active = true;
            memset(&current, 0, sizeof(current));
            current.aos_unix = (int64_t)llround(crossing(t0, p0.elevation_deg, t1, p1.elevation_deg));
            current.aos_azimuth_deg = (float)p1.azimuth_deg;
            current.tca_unix = t1;
            current.max_elevation_deg = (float)p1.elevation_deg;
            current.tca_azimuth_deg = (float)p1.azimuth_deg;
        } else if (active && p1.elevation_deg > current.max_elevation_deg) {
            current.max_elevation_deg = (float)p1.elevation_deg;
            current.tca_unix = t1;
            current.tca_azimuth_deg = (float)p1.azimuth_deg;
        } else if (active && p1.elevation_deg <= 0.0) {
            current.los_unix = (int64_t)llround(crossing(t0, p0.elevation_deg, t1, p1.elevation_deg));
            current.los_azimuth_deg = (float)p1.azimuth_deg;
            if (current.los_unix > current.aos_unix + 30) out[count++] = current;
            active = false;
        }
        p0 = p1;
    }
    return count;
}

void ham_sat_catalog_encode_header(uint8_t header[12], uint32_t count)
{
    if (!header) return;
    const catalog_header_t value = {
        .magic = {'H', 'S', 'A', 'T'},
        .version = HAM_SAT_CATALOG_VERSION,
        .count = count,
    };
    memcpy(header, &value, sizeof(value));
}

void ham_sat_catalog_encode_record(const ham_sat_gp_t *sat, uint8_t record[64])
{
    if (!sat || !record) return;
    catalog_record_t value;
    memset(&value, 0, sizeof(value));
    value.norad = sat->norad;
    value.epoch_unix = sat->epoch_unix;
    value.mean_motion = sat->mean_motion;
    value.eccentricity = sat->eccentricity;
    value.inclination_deg = sat->inclination_deg;
    value.raan_deg = sat->raan_deg;
    value.arg_perigee_deg = sat->arg_perigee_deg;
    value.mean_anomaly_deg = sat->mean_anomaly_deg;
    memcpy(value.name, sat->name, sizeof(value.name));
    memcpy(record, &value, sizeof(value));
}
