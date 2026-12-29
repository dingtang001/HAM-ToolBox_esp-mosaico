// SPDX-License-Identifier: Apache-2.0
/* Built-in fallback snapshot from CelesTrak GROUP=amateur, 2026-12-29 UTC.
 * get_gp.php?GROUP=active&FORMAT=csv overrides these rows daily on device. */
#include "ham_sat.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SAT_COUNT 8
#define TLE_LEN 512

static ham_satellite_t s_satellites[] = {
    {25544, "ISS (ZARYA)", "ISS", "FM/APRS", "145.800", "145.990",
     "1 25544U 98067A   26363.44199439  .00005721  00000+0  10797-3 0  9994",
     "2 25544  51.6327  53.6515 0006433 180.3438 179.7547 15.50043346602025"},
    {27607, "SAUDISAT 1C (SO-50)", "SO-50", "FM", "436.795", "145.850",
     "1 27607U 02058C   26363.07801436  .00000349  00000+0  59319-4 0  9992",
     "2 27607  64.5516 245.8336 0064028 226.0795 133.5017 14.83416105293369"},
    {43017, "RADFXSAT (AO-91)", "AO-91", "FM", "145.960", "435.250",
     "1 43017U 17073E   26363.37381659  .00005368  00000+0  22214-3 0  9990",
     "2 43017  97.4409 226.6056 0143820  13.5932 346.9109 15.15336835494928"},
    {39444, "FUNCUBE-1 (AO-73)", "AO-73", "线性", "145.935", "435.150",
     "1 39444U 13066AE  26363.38931608  .00003494  00000+0  20592-3 0  9998",
     "2 39444  97.8522 339.5397 0032631 258.4366 101.3199 15.11856392709132"},
    {44909, "RS-44 & BREEZE-KM R/B", "RS-44", "线性", "145.965", "435.640",
     "1 44909U 19096E   26362.98612822  .00000008  00000+0 -18140-4 0  9994",
     "2 44909  82.5196 210.2582 0218235  49.0705 312.9064 12.79751162327261"},
    {50466, "XW-3 (CAS-9)", "XW-3", "线性/FM", "145.725", "435.575",
     "1 50466U 21131B   26363.52892057  .00000251  00000+0  90788-4 0  9990",
     "2 50466  98.4947  94.8482 0003331 219.3668 140.7279 14.41503114263256"},
    {53109, "GREENCUBE (IO-117)", "IO-117", "数字", "435.310", "435.310",
     "1 53109U 22080E   26361.95151912 -.00000003  00000+0  00000+0 0  9993",
     "2 53109  70.1195 230.8382 0008595 249.3849 110.5889  6.42583764104513"},
    {61781, "ASRTU-1 (AO-123)", "AO-123", "FM/线性", "435.200", "145.925",
     "1 61781U 24199AY  26363.47728778  .00006370  00000+0  16986-3 0  9996",
     "2 61781  97.2702 230.3896 0012207 333.6425  26.4198 15.38428517163926"},
};

static char s_tle1[SAT_COUNT][TLE_LEN];
static char s_tle2[SAT_COUNT][TLE_LEN];
static bool s_overridden[SAT_COUNT];

static bool csv_field(const char *line, int wanted, char *out, size_t capacity)
{
    if (!line || !out || capacity < 2) {
        return false;
    }
    int field = 0;
    const char *start = line;
    while (*start) {
        const char *end = strchr(start, ',');
        if (!end) {
            end = start + strlen(start);
        }
        if (field == wanted) {
            size_t length = (size_t)(end - start);
            if (length >= capacity) {
                return false;
            }
            memcpy(out, start, length);
            out[length] = '\0';
            return true;
        }
        if (*end == '\0') {
            break;
        }
        field++;
        start = end + 1;
    }
    return false;
}

static bool epoch_to_year_doy(const char *iso, int *year, double *doy)
{
    int mon = 0, day = 0, hour = 0, minute = 0;
    double second = 0.0;
    if (sscanf(iso, "%d-%d-%dT%d:%d:%lf", year, &mon, &day, &hour, &minute, &second) != 6 ||
            mon < 1 || mon > 12 || day < 1 || day > 31) {
        return false;
    }
    static const int days_before[] = {0, 0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334};
    const bool leap = (*year % 4 == 0 && *year % 100 != 0) || *year % 400 == 0;
    const int days = days_before[mon] + day - 1 + ((leap && mon > 2) ? 1 : 0);
    *doy = 1.0 + (double)days + (hour * 3600.0 + minute * 60.0 + second) / 86400.0;
    return true;
}

bool ham_satellite_apply_csv_line(const char *csv_line)
{
    char norad_buf[16], epoch[36], motion_buf[24], ecc_buf[24];
    char incl_buf[24], raan_buf[24], argp_buf[24], mean_buf[24];
    if (!csv_field(csv_line, 11, norad_buf, sizeof(norad_buf)) ||
            !csv_field(csv_line, 2, epoch, sizeof(epoch)) ||
            !csv_field(csv_line, 3, motion_buf, sizeof(motion_buf)) ||
            !csv_field(csv_line, 4, ecc_buf, sizeof(ecc_buf)) ||
            !csv_field(csv_line, 5, incl_buf, sizeof(incl_buf)) ||
            !csv_field(csv_line, 6, raan_buf, sizeof(raan_buf)) ||
            !csv_field(csv_line, 7, argp_buf, sizeof(argp_buf)) ||
            !csv_field(csv_line, 8, mean_buf, sizeof(mean_buf))) {
        return false;
    }
    const int norad = atoi(norad_buf);
    size_t index = SAT_COUNT;
    for (size_t i = 0; i < SAT_COUNT; ++i) {
        if (s_satellites[i].norad == norad) {
            index = i;
            break;
        }
    }
    int year = 0;
    double doy = 0.0;
    if (index == SAT_COUNT || !epoch_to_year_doy(epoch, &year, &doy)) {
        return false;
    }
    const double motion = strtod(motion_buf, NULL);
    const double ecc = strtod(ecc_buf, NULL);
    const double incl = strtod(incl_buf, NULL);
    const double raan = strtod(raan_buf, NULL);
    const double argp = strtod(argp_buf, NULL);
    const double mean = strtod(mean_buf, NULL);
    if (motion <= 0.0 || ecc < 0.0 || ecc >= 1.0) {
        return false;
    }
    snprintf(s_tle1[index], TLE_LEN,
             "1 %05dU 00000A   %02d%012.8f  .00000000  00000+0  00000-0 0  9990",
             norad, year % 100, doy);
    snprintf(s_tle2[index], TLE_LEN,
             "2 %05d %8.4f %8.4f %07.0f %8.4f %8.4f %11.8f00000",
             norad, incl, raan, ecc * 1e7, argp, mean, motion);
    s_overridden[index] = true;
    return true;
}

size_t ham_satellite_count(void)
{
    return SAT_COUNT;
}

const ham_satellite_t *ham_satellite_at(size_t index)
{
    if (index >= SAT_COUNT) {
        return NULL;
    }
    if (s_overridden[index]) {
        s_satellites[index].line1 = s_tle1[index];
        s_satellites[index].line2 = s_tle2[index];
    }
    return &s_satellites[index];
}
