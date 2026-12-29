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
                if (view->speaking && view->current_callsign[0] &&
                        strcmp(view->current_callsign, call) != 0) {
                    copy_field(view->last_callsign, sizeof(view->last_callsign),
                               view->current_callsign);
                }
                copy_field(view->current_callsign, sizeof(view->current_callsign), call);
                copy_field(view->grid, sizeof(view->grid), grid);
                view->speaking = true;
                view->event_count++;
            } else {
                if (view->current_callsign[0]) {
                    copy_field(view->last_callsign, sizeof(view->last_callsign),
                               view->current_callsign);
                } else if (call && call[0]) {
                    copy_field(view->last_callsign, sizeof(view->last_callsign), call);
                }
                view->speaking = false;
                view->event_count++;
            }
        } else if (strcmp(sub, "getListResponse") == 0) {
            double value = 0.0;
            if (json_number(data, "total", &value) || json_number(data, "totalCount", &value)) {
                view->qso_count = value > 0.0 ? (uint32_t)value : 0;
            } else {
                double page = 0.0, size = 0.0, count = 0.0;
                if (json_number(data, "page", &page) && json_number(data, "pageSize", &size) &&
                        json_number(data, "count", &count) && page == 0.0 && size >= count) {
                    view->qso_count = (uint32_t)count;
                }
            }
        }
    }
    cJSON_Delete(root);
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
        } else if (strcmp(sub, "getListResponse") == 0 ||
                   strcmp(sub, "getListRangeResponse") == 0) {
            cJSON *list = cJSON_GetObjectItem(data, "list");
            cJSON *first = cJSON_IsArray(list) ? cJSON_GetArrayItem(list, 0) : NULL;
            if (cJSON_IsObject(first)) {
                const char *name = json_string(first, "name");
                double uid = -1.0;
                if (name && name[0]) {
                    copy_field(view->station, sizeof(view->station), name);
                    view->station_uid = json_number(first, "uid", &uid) ? (int)uid : -1;
                    view->station_valid = true;
                }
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

int ham_fmo_build_set_station(char *out, size_t capacity, int uid)
{
    if (!out || capacity == 0 || uid < 0) return -1;
    const int n = snprintf(out, capacity,
                           "{\"type\":\"station\",\"subType\":\"setCurrent\",\"data\":{\"uid\":%d}}",
                           uid);
    return n > 0 && (size_t)n < capacity ? n : -1;
}

int ham_fmo_build_qso_latest(char *out, size_t capacity)
{
    return build(out, capacity,
                 "{\"type\":\"qso\",\"subType\":\"getList\",\"data\":{\"page\":0,\"pageSize\":1}}");
}
