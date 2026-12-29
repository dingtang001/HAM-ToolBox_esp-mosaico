// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    char current_callsign[24];
    char grid[12];
    char last_callsign[24];
    char station[64];
    int station_uid;
    uint32_t qso_count;
    uint32_t event_count;
    bool speaking;
    bool station_valid;
} ham_fmo_view_t;

void ham_fmo_view_reset(ham_fmo_view_t *view);
void ham_fmo_parse_event(ham_fmo_view_t *view, const char *json);
bool ham_fmo_parse_station(ham_fmo_view_t *view, const char *json);

int ham_fmo_build_station_current(char *out, size_t capacity);
int ham_fmo_build_set_station(char *out, size_t capacity, int uid);
int ham_fmo_build_qso_latest(char *out, size_t capacity);

#ifdef __cplusplus
}
#endif
