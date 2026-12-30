// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define HAM_FMO_MAX_STATIONS 40
#define HAM_FMO_MAX_REGULAR_STATIONS 16
#define HAM_FMO_MAX_QSO_LOGS 5

typedef struct {
    int uid;
    char name[64];
    bool favorite;
} ham_fmo_station_t;

typedef struct {
    uint32_t log_id;
    int64_t timestamp;
    char callsign[24];
    char grid[12];
} ham_fmo_qso_log_t;

typedef struct {
    char current_callsign[24];
    char grid[12];
    char last_callsign[24];
    char last_grid[12];
    char station[64];
    int station_uid;
    uint32_t qso_count;
    uint32_t event_count;
    uint32_t callsign_seq;
    uint32_t qso_page;
    bool speaking;
    bool station_valid;
    bool qso_count_known;
    bool qso_log_valid;
    uint16_t station_count;
    uint16_t qso_log_count;
    ham_fmo_station_t stations[HAM_FMO_MAX_STATIONS];
    ham_fmo_qso_log_t qso_logs[HAM_FMO_MAX_QSO_LOGS];
} ham_fmo_view_t;

void ham_fmo_view_reset(ham_fmo_view_t *view);
void ham_fmo_parse_event(ham_fmo_view_t *view, const char *json);
bool ham_fmo_parse_station(ham_fmo_view_t *view, const char *json);

int ham_fmo_build_station_current(char *out, size_t capacity);
int ham_fmo_build_station_list(char *out, size_t capacity, unsigned start, unsigned count);
int ham_fmo_build_pinned_station_list(char *out, size_t capacity, unsigned start, unsigned count);
int ham_fmo_build_set_station(char *out, size_t capacity, int uid);
int ham_fmo_build_qso_latest(char *out, size_t capacity);
int ham_fmo_build_qso_page(char *out, size_t capacity, unsigned page, unsigned page_size);

/** Extract page metadata from a qso/getListResponse without touching the UI view.
 * Returns true for a valid getListResponse. total is set to UINT32_MAX when absent. */
bool ham_fmo_parse_qso_page_meta(const char *json, uint32_t *page, uint32_t *page_size,
                                 uint32_t *count, uint32_t *total);

#ifdef __cplusplus
}
#endif
