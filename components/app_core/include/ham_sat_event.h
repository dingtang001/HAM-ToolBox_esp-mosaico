// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define HAM_SAT_EVENT_MAX 4

typedef struct {
    uint32_t norad;
    int64_t announced_unix;
    int64_t end_unix;
    char satellite[28];
} ham_sat_event_t;

/** Parse ISS SSTV event announcements from the ARISS WordPress RSS feed. */
size_t ham_sat_events_parse_ariss_rss(const char *rss, size_t length,
                                      ham_sat_event_t *out, size_t max_events);

/** True from the announcement timestamp through the announced transmission end. */
bool ham_sat_event_active(const ham_sat_event_t *event, int64_t now_unix);

#ifdef __cplusplus
}
#endif
