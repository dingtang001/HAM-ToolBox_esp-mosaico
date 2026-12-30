// SPDX-License-Identifier: Apache-2.0
#include "ham_fmo.h"

#include <stdio.h>
#include <string.h>

#include "cJSON.h"

static void copy_field(char *dst, size_t capacity, const char *src)
{
    if (!dst || capacity == 0) return;
    if (!src) {
        dst[0] = '\0';
        return;
    }
    snprintf(dst, capacity, "%s", src);
}

void ham_fmo_view_reset(ham_fmo_view_t *view)
{
    if (view) memset(view, 0, sizeof(*view));
}

static const char *json_string(cJSON *obj, const char *name)
{
    cJSON *item = obj ? cJSON_GetObjectItem(obj, name) : NULL;
    return cJSON_IsString(item) ? item->valuestring : NULL;
}

static bool json_number(cJSON *obj, const char *name, double *out)
{
    cJSON *item = obj ? cJSON_GetObjectItem(obj, name) : NULL;
    if (!cJSON_IsNumber(item)) return false;
    *out = item->valuedouble;
    return true;
}

static bool parse_qso_list_data(cJSON *data, uint32_t *page, uint32_t *page_size,
                                uint32_t *count, uint32_t *total)
{
    if (!cJSON_IsObject(data)) return false;
    double p = 0.0, size = 0.0, c = 0.0, t = 0.0;
    (void)json_number(data, "page", &p);
    (void)json_number(data, "pageSize", &size);
    (void)json_number(data, "count", &c);
    if (page) *page = p > 0.0 ? (uint32_t)p : 0;
    if (page_size) *page_size = size > 0.0 ? (uint32_t)size : 0;
    if (count) *count = c > 0.0 ? (uint32_t)c : 0;
    if (total) {
        if (json_number(data, "total", &t) || json_number(data, "totalCount", &t)) {
            *total = t > 0.0 ? (uint32_t)t : 0;
        } else {
            *total = UINT32_MAX;
        }
    }
    return true;
}

bool ham_fmo_parse_qso_page_meta(const char *json, uint32_t *page, uint32_t *page_size,
                                 uint32_t *count, uint32_t *total)
{
    if (!json) return false;
    cJSON *root = cJSON_Parse(json);
    if (!root) return false;
    const char *type = json_string(root, "type");
    const char *sub = json_string(root, "subType");
    cJSON *data = cJSON_GetObjectItem(root, "data");
    bool ok = false;
    if (type && sub && strcmp(type, "qso") == 0 && strcmp(sub, "getListResponse") == 0) {
        ok = parse_qso_list_data(data, page, page_size, count, total);
    }
    cJSON_Delete(root);
    return ok;
}

void ham_fmo_parse_event(ham_fmo_view_t *view, const char *json)
{
    if (!view || !json) return;
    cJSON *root = cJSON_Parse(json);
    if (!root) return;
    const char *type = json_string(root, "type");
    const char *sub = json_string(root, "subType");
    cJSON *data = cJSON_GetObjectItem(root, "data");
    if (type && sub && cJSON_IsObject(data) && strcmp(type, "qso") == 0) {
        if (strcmp(sub, "callsign") == 0) {
            const char *call = json_string(data, "callsign");
            const char *grid = json_string(data, "grid");
            cJSON *speak = cJSON_GetObjectItem(data, "isSpeaking");
            const bool speaking = cJSON_IsBool(speak) ? cJSON_IsTrue(speak) : false;
            if (speaking && call && call[0]) {
                if (view->current_callsign[0] && strcmp(view->current_callsign, call) != 0) {
                    copy_field(view->last_callsign, sizeof(view->last_callsign),
                               view->current_callsign);
                    copy_field(view->last_grid, sizeof(view->last_grid), view->grid);
                }
                copy_field(view->current_callsign, sizeof(view->current_callsign), call);
                copy_field(view->grid, sizeof(view->grid), grid);
                view->speaking = true;
                view->callsign_seq++;
                view->event_count++;
            } else {
                if (!view->current_callsign[0] && call && call[0]) {
                    copy_field(view->last_callsign, sizeof(view->last_callsign), call);
                    copy_field(view->last_grid, sizeof(view->last_grid), grid);
                }
                view->speaking = false;
                view->event_count++;
            }
        } else if (strcmp(sub, "getListResponse") == 0) {
            uint32_t page = 0, page_size = 0, count = 0, total = UINT32_MAX;
            if (parse_qso_list_data(data, &page, &page_size, &count, &total)) {
                view->qso_page = page;
                view->qso_log_count = 0;
                view->qso_log_valid = true;
                if (total != UINT32_MAX) {
                    view->qso_count = total;
                    view->qso_count_known = true;
                }
                cJSON *list = cJSON_GetObjectItem(data, "list");
                if (cJSON_IsArray(list)) {
                    cJSON *item = NULL;
                    cJSON_ArrayForEach(item, list) {
                        if (view->qso_log_count >= HAM_FMO_MAX_QSO_LOGS || !cJSON_IsObject(item)) break;
                        ham_fmo_qso_log_t *log = &view->qso_logs[view->qso_log_count];
                        memset(log, 0, sizeof(*log));
                        double value = 0.0;
                        if (json_number(item, "logId", &value) || json_number(item, "logID", &value))
                            log->log_id = value > 0.0 ? (uint32_t)value : 0;
                        if (json_number(item, "timestamp", &value))
                            log->timestamp = (int64_t)value;
                        const char *call = json_string(item, "toCallsign");
                        if (!call) call = json_string(item, "callsign");
                        copy_field(log->callsign, sizeof(log->callsign), call);
                        copy_field(log->grid, sizeof(log->grid), json_string(item, "grid"));
                        if (log->callsign[0]) view->qso_log_count++;
                    }
                }
            }
        }
    }
    cJSON_Delete(root);
}

static bool station_uid_in_prefix(const ham_fmo_view_t *view, size_t end, int uid)
{
    if (!view || uid < 0) return false;
    if (end > HAM_FMO_MAX_STATIONS) end = HAM_FMO_MAX_STATIONS;
    for (size_t i = 0; i < end; ++i) {
        if (view->stations[i].uid == uid) return true;
    }
    return false;
}

static size_t count_valid_pinned(cJSON *list)
{
    if (!cJSON_IsArray(list)) return 0;
    size_t count = 0;
    cJSON *item = NULL;
    cJSON_ArrayForEach(item, list) {
        if (count >= HAM_FMO_MAX_STATIONS) break;
        if (!cJSON_IsObject(item)) continue;
        const char *name = json_string(item, "name");
        double uid = -1.0;
        if (!name || !name[0] || !json_number(item, "uid", &uid)) continue;
        count++;
    }
    return count;
}

static size_t apply_regular_stations(ham_fmo_view_t *view, cJSON *list,
                                     size_t pinned_count)
{
    size_t count = pinned_count;
    if (cJSON_IsArray(list)) {
        cJSON *item = NULL;
        cJSON_ArrayForEach(item, list) {
            if (count >= HAM_FMO_MAX_STATIONS || !cJSON_IsObject(item)) break;
            const char *name = json_string(item, "name");
            double uid = -1.0;
            if (!name || !name[0] || !json_number(item, "uid", &uid)) continue;
            if (station_uid_in_prefix(view, count, (int)uid)) continue;
            ham_fmo_station_t *station = &view->stations[count++];
            memset(station, 0, sizeof(*station));
            station->uid = (int)uid;
            copy_field(station->name, sizeof(station->name), name);
            station->favorite = false;
        }
    }
    view->station_count = (uint16_t)count;
    return count;
}

static size_t apply_pinned_stations(ham_fmo_view_t *view, cJSON *list)
{
    /* Keep the most recent regular list while rebuilding the favorite prefix. */
    size_t regular_count = 0;
    for (size_t i = 0; i < view->station_count; ++i) {
        if (view->stations[i].favorite) continue;
        if (regular_count != i) view->stations[regular_count] = view->stations[i];
        regular_count++;
    }

    const size_t pinned_slots = count_valid_pinned(list);
    size_t keep_regular = regular_count;
    if (keep_regular > HAM_FMO_MAX_STATIONS - pinned_slots) {
        keep_regular = HAM_FMO_MAX_STATIONS - pinned_slots;
    }
    for (size_t i = keep_regular; i > 0; --i) {
        view->stations[pinned_slots + i - 1] = view->stations[i - 1];
    }

    size_t pinned_count = 0;
    if (cJSON_IsArray(list)) {
        cJSON *item = NULL;
        cJSON_ArrayForEach(item, list) {
            if (pinned_count >= pinned_slots || !cJSON_IsObject(item)) break;
            const char *name = json_string(item, "name");
            double uid = -1.0;
            if (!name || !name[0] || !json_number(item, "uid", &uid)) continue;
            if (station_uid_in_prefix(view, pinned_count, (int)uid)) continue;
            ham_fmo_station_t *station = &view->stations[pinned_count++];
            memset(station, 0, sizeof(*station));
            station->uid = (int)uid;
            copy_field(station->name, sizeof(station->name), name);
            station->favorite = true;
        }
    }

    if (pinned_count < pinned_slots && keep_regular > 0) {
        memmove(&view->stations[pinned_count],
                &view->stations[pinned_slots],
                keep_regular * sizeof(view->stations[0]));
    }

    size_t total = pinned_count + keep_regular;
    size_t write = pinned_count;
    for (size_t i = pinned_count; i < total; ++i) {
        if (station_uid_in_prefix(view, pinned_count, view->stations[i].uid)) continue;
        if (write != i) view->stations[write] = view->stations[i];
        write++;
    }
    view->station_count = (uint16_t)write;
    return write;
}

bool ham_fmo_parse_station(ham_fmo_view_t *view, const char *json)
{
    if (!view || !json) return false;
    cJSON *root = cJSON_Parse(json);
    if (!root) return false;
    const char *type = json_string(root, "type");
    const char *sub = json_string(root, "subType");
    cJSON *data = cJSON_GetObjectItem(root, "data");
    bool recognized = false;
    if (type && sub && strcmp(type, "station") == 0 && cJSON_IsObject(data)) {
        if (strcmp(sub, "getCurrentResponse") == 0) {
            const char *name = json_string(data, "name");
            double uid = -1.0;
            if (name && name[0]) {
                copy_field(view->station, sizeof(view->station), name);
                view->station_uid = json_number(data, "uid", &uid) ? (int)uid : -1;
                view->station_valid = true;
            }
            recognized = true;
        } else if (strcmp(sub, "getPinnedListResponse") == 0) {
            cJSON *list = cJSON_GetObjectItem(data, "list");
            (void)apply_pinned_stations(view, list);
            if (!view->station_valid && view->station_count > 0) {
                copy_field(view->station, sizeof(view->station), view->stations[0].name);
                view->station_uid = view->stations[0].uid;
                view->station_valid = true;
            }
            recognized = true;
        } else if (strcmp(sub, "getListResponse") == 0 ||
                   strcmp(sub, "getListRangeResponse") == 0) {
            cJSON *list = cJSON_GetObjectItem(data, "list");
            size_t pinned_count = 0;
            while (pinned_count < view->station_count &&
                   view->stations[pinned_count].favorite) {
                pinned_count++;
            }
            (void)apply_regular_stations(view, list, pinned_count);
            if (!view->station_valid && view->station_count > 0) {
                copy_field(view->station, sizeof(view->station), view->stations[0].name);
                view->station_uid = view->stations[0].uid;
                view->station_valid = true;
            }
            recognized = true;
        } else if (strcmp(sub, "setCurrentResponse") == 0) {
            recognized = true;
        }
    }
    cJSON_Delete(root);
    return recognized;
}

static int build(char *out, size_t capacity, const char *text)
{
    if (!out || capacity == 0) return -1;
    const int n = snprintf(out, capacity, "%s", text);
    return n > 0 && (size_t)n < capacity ? n : -1;
}

int ham_fmo_build_station_current(char *out, size_t capacity)
{
    return build(out, capacity,
                 "{\"type\":\"station\",\"subType\":\"getCurrent\",\"data\":{}}");
}

int ham_fmo_build_station_list(char *out, size_t capacity, unsigned start, unsigned count)
{
    if (!out || capacity == 0) return -1;
    const int n = snprintf(out, capacity,
                           "{\"type\":\"station\",\"subType\":\"getListRange\","
                           "\"data\":{\"start\":%u,\"count\":%u}}", start, count);
    return n > 0 && (size_t)n < capacity ? n : -1;
}

int ham_fmo_build_pinned_station_list(char *out, size_t capacity, unsigned start, unsigned count)
{
    if (!out || capacity == 0) return -1;
    const int n = snprintf(out, capacity,
                           "{\"type\":\"station\",\"subType\":\"getPinnedList\","
                           "\"data\":{\"start\":%u,\"count\":%u}}", start, count);
    return n > 0 && (size_t)n < capacity ? n : -1;
}

int ham_fmo_build_set_station(char *out, size_t capacity, int uid)
{
    if (!out || capacity == 0 || uid < 0) return -1;
    const int n = snprintf(out, capacity,
                           "{\"type\":\"station\",\"subType\":\"setCurrent\",\"data\":{\"uid\":%d}}",
                           uid);
    return n > 0 && (size_t)n < capacity ? n : -1;
}

int ham_fmo_build_qso_page(char *out, size_t capacity, unsigned page, unsigned page_size)
{
    if (!out || capacity == 0) return -1;
    const int n = snprintf(out, capacity,
                           "{\"type\":\"qso\",\"subType\":\"getList\","
                           "\"data\":{\"page\":%u,\"pageSize\":%u}}", page, page_size);
    return n > 0 && (size_t)n < capacity ? n : -1;
}

int ham_fmo_build_qso_latest(char *out, size_t capacity)
{
    return ham_fmo_build_qso_page(out, capacity, 0, HAM_FMO_MAX_QSO_LOGS);
}
