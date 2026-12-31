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
#define HAM_FMO_MAX_ACTIVE_STATIONS 20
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

typedef enum {
    HAM_FMO_SOURCE_UNKNOWN = 0,
    HAM_FMO_SOURCE_FMO,
    HAM_FMO_SOURCE_AI_PASSPORT,
    HAM_FMO_SOURCE_SOFTWARE,
} ham_fmo_source_t;

typedef struct {
    uint16_t version;
    uint32_t vendor;
    uint32_t uid;
    char callsign[13];
    uint32_t stream_begin_utc;
    uint32_t timestamp;
    uint32_t length;
    uint16_t frame_num;
    uint32_t checksum;
    uint8_t smeter;
    uint32_t server_uid;
} ham_fmo_voice_header_t;

typedef struct {
    char current_callsign[24];
    char grid[12];
    double current_lat;
    double current_lon;
    bool current_gps;
    char last_callsign[24];
    char last_grid[12];
    double last_lat;
    double last_lon;
    bool last_gps;
    char device[32];
    char antenna[32];
    char host_device[32];
    char host_antenna[32];
    char station[64];
    char owner_callsign[24];
    char raw_event[512];
    char raw_event_callsign[24];
    int station_uid;
    uint32_t qso_count;
    uint32_t current_qso_count;
    uint32_t last_qso_count;
    uint32_t event_count;
    uint32_t callsign_seq;
    uint32_t qso_page;
    bool speaking;
    ham_fmo_source_t current_source;
    ham_fmo_source_t last_source;
    bool is_host;
    bool cross_server;
    bool station_valid;
    bool qso_count_known;
    bool current_qso_count_known;
    bool last_qso_count_known;
    bool qso_log_valid;
    uint16_t station_count;
    uint16_t active_station_count;
    uint16_t qso_log_count;
    ham_fmo_station_t stations[HAM_FMO_MAX_STATIONS];
    ham_fmo_station_t active_stations[HAM_FMO_MAX_ACTIVE_STATIONS];
    ham_fmo_qso_log_t qso_logs[HAM_FMO_MAX_QSO_LOGS];
} ham_fmo_view_t;

void ham_fmo_view_reset(ham_fmo_view_t *view);
void ham_fmo_parse_event(ham_fmo_view_t *view, const char *json);
bool ham_fmo_parse_station(ham_fmo_view_t *view, const char *json);
bool ham_fmo_parse_aprs_beacon(const char *line, char *callsign,
                               size_t callsign_capacity, char *rig,
                               size_t rig_capacity, char *antenna,
                               size_t antenna_capacity, bool *has_position,
                               double *lat, double *lon, bool *fmo_symbol);
bool ham_fmo_callsign_is_ai(const char *callsign);
void ham_fmo_normalize_callsign(const char *callsign, char *out, size_t capacity);

/** Classify an FMO voice packet source from its 32-bit vendor field. */
ham_fmo_source_t ham_fmo_source_from_vendor(uint32_t vendor);

/** Parse and validate the 64-byte FMO voice message header. */
bool ham_fmo_parse_voice_header(const uint8_t *data, size_t length,
                                ham_fmo_voice_header_t *out);

/** Update matching current/last call source from a validated voice packet. */
bool ham_fmo_apply_voice_packet(ham_fmo_view_t *view, const uint8_t *data,
                                size_t length);

int ham_fmo_build_station_current(char *out, size_t capacity);
int ham_fmo_build_user_info(char *out, size_t capacity);
int ham_fmo_build_station_list(char *out, size_t capacity, unsigned start, unsigned count);
int ham_fmo_build_pinned_station_list(char *out, size_t capacity, unsigned start, unsigned count);
int ham_fmo_build_active_station_list(char *out, size_t capacity, unsigned start, unsigned count);
int ham_fmo_build_set_station(char *out, size_t capacity, int uid);
int ham_fmo_build_qso_latest(char *out, size_t capacity);
int ham_fmo_build_qso_page(char *out, size_t capacity, unsigned page, unsigned page_size);

/** Extract page metadata from a qso/getListResponse without touching the UI view.
 * Returns true for a valid getListResponse. total is set to UINT32_MAX when absent. */
bool ham_fmo_parse_qso_page_meta(const char *json, uint32_t *page, uint32_t *page_size,
                                 uint32_t *count, uint32_t *total);

/** Count list rows whose destination callsign matches callsign (case-insensitive). */
uint32_t ham_fmo_count_qso_callsign(const char *json, const char *callsign);

#ifdef __cplusplus
}
#endif
