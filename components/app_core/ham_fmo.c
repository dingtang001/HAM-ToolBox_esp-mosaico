// SPDX-License-Identifier: Apache-2.0
#include "ham_fmo.h"

#include <ctype.h>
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

static uint16_t read_le16(const uint8_t *data)
{
    return (uint16_t)((uint16_t)data[0] | ((uint16_t)data[1] << 8));
}

static uint32_t read_le32(const uint8_t *data)
{
    return (uint32_t)read_le16(data) | ((uint32_t)read_le16(data + 2) << 16);
}

static uint32_t crc32_bytes(const uint8_t *data, size_t length)
{
    uint32_t crc = 0xFFFFFFFFu;
    while (length--) {
        crc ^= *data++;
        for (int bit = 0; bit < 8; ++bit) {
            crc = (crc >> 1) ^ ((0u - (crc & 1u)) & 0xEDB88320u);
        }
    }
    return ~crc;
}

static const char *json_first_string(cJSON *obj, const char *const *names, size_t count)
{
    if (!obj) return NULL;
    for (size_t i = 0; i < count; ++i) {
        const char *value = json_string(obj, names[i]);
        if (value && value[0]) return value;
    }
    return NULL;
}

static bool json_coordinate_pair(cJSON *obj, double *lat, double *lon)
{
    if (!cJSON_IsObject(obj) || !lat || !lon) return false;
    static const char *const lat_names[] = {
        "latitude", "lat", "latDeg", "gpsLat", "gps_lat", "Latitude"
    };
    static const char *const lon_names[] = {
        "longitude", "lon", "lng", "lonDeg", "gpsLon", "gps_lon", "Longitude"
    };
    double latitude = 0.0, longitude = 0.0;
    bool have_lat = false, have_lon = false;
    for (size_t i = 0; i < sizeof(lat_names) / sizeof(lat_names[0]); ++i) {
        if (json_number(obj, lat_names[i], &latitude)) { have_lat = true; break; }
    }
    for (size_t i = 0; i < sizeof(lon_names) / sizeof(lon_names[0]); ++i) {
        if (json_number(obj, lon_names[i], &longitude)) { have_lon = true; break; }
    }
    if (!have_lat || !have_lon || latitude < -90.0 || latitude > 90.0 ||
            longitude < -180.0 || longitude > 180.0) return false;
    *lat = latitude;
    *lon = longitude;
    return true;
}

static bool json_extract_gps(cJSON *data, double *lat, double *lon)
{
    if (json_coordinate_pair(data, lat, lon)) return true;
    static const char *const containers[] = {
        "gps", "location", "position", "coordinates", "coords", "geo"
    };
    for (size_t i = 0; i < sizeof(containers) / sizeof(containers[0]); ++i) {
        cJSON *child = cJSON_GetObjectItem(data, containers[i]);
        if (json_coordinate_pair(child, lat, lon)) return true;
    }
    return false;
}

static const char *json_reachability_string(cJSON *data, const char *const *keys,
                                            size_t key_count)
{
    const char *value = json_first_string(data, keys, key_count);
    if (value) return value;
    static const char *const containers[] = {
        "reachability", "reachable", "physical", "phy", "beacon", "info", "user",
    };
    for (size_t i = 0; i < sizeof(containers) / sizeof(containers[0]); ++i) {
        cJSON *child = cJSON_GetObjectItem(data, containers[i]);
        if (!cJSON_IsObject(child)) continue;
        value = json_first_string(child, keys, key_count);
        if (value) return value;
    }
    return NULL;
}

static const char *skip_json_spaces(const char *text)
{
    while (text && (*text == ' ' || *text == '\t')) text++;
    return text;
}

static bool callsign_has_ai_prefix(const char *callsign)
{
    const char *text = skip_json_spaces(callsign);
    return text && (text[0] == 'P' || text[0] == 'p') &&
           (text[1] == '-' || text[1] == '.');
}

static const char *callsign_without_ai_prefix(const char *callsign)
{
    const char *text = skip_json_spaces(callsign);
    if (text && (text[0] == 'P' || text[0] == 'p') &&
            (text[1] == '-' || text[1] == '.')) {
        text = skip_json_spaces(text + 2);
    }
    return text;
}

bool ham_fmo_callsign_is_ai(const char *callsign)
{
    return callsign_has_ai_prefix(callsign);
}

void ham_fmo_normalize_callsign(const char *callsign, char *out, size_t capacity)
{
    copy_field(out, capacity, callsign_without_ai_prefix(callsign));
}

static void copy_aprs_value(char *dst, size_t capacity, const char *src, size_t length)
{
    if (!dst || capacity == 0) return;
    while (length > 0 && (*src == ' ' || *src == '\t')) {
        src++;
        length--;
    }
    while (length > 0 && (src[length - 1] == ' ' || src[length - 1] == '\t' ||
                          src[length - 1] == '\r' || src[length - 1] == '\n')) {
        length--;
    }
    if (length >= capacity) length = capacity - 1;
    memcpy(dst, src, length);
    dst[length] = '\0';
}

static bool parse_aprs_position(const char *payload, double *lat, double *lon,
                                bool *fmo_symbol)
{
    if (!payload || !lat || !lon) return false;
    if (fmo_symbol) *fmo_symbol = false;
    const char *p = payload;
    if (*p == '!' || *p == '=') {
        p++;
    } else if (*p == '@' || *p == '/') {
        p += 8;
    } else {
        return false;
    }
    for (int i = 0; i < 7; ++i) {
        if (i == 4) {
            if (p[i] != '.') return false;
        } else if (!isdigit((unsigned char)p[i])) {
            return false;
        }
    }
    if (p[7] != 'N' && p[7] != 'S') return false;
    const int lat_deg = (p[0] - '0') * 10 + (p[1] - '0');
    const double lat_min = (p[2] - '0') * 10 + (p[3] - '0') +
                           ((p[5] - '0') * 10 + (p[6] - '0')) / 100.0;
    if (lat_deg > 90 || lat_min >= 60.0) return false;
    double latitude = lat_deg + lat_min / 60.0;
    if (p[7] == 'S') latitude = -latitude;
    const bool f_table = p[8] == 'F' || p[8] == 'f';
    p += 9;
    for (int i = 0; i < 8; ++i) {
        if (i == 5) {
            if (p[i] != '.') return false;
        } else if (!isdigit((unsigned char)p[i])) {
            return false;
        }
    }
    if (p[8] != 'E' && p[8] != 'W') return false;
    const int lon_deg = (p[0] - '0') * 100 + (p[1] - '0') * 10 + (p[2] - '0');
    const double lon_min = (p[3] - '0') * 10 + (p[4] - '0') +
                           ((p[6] - '0') * 10 + (p[7] - '0')) / 100.0;
    if (lon_deg > 180 || lon_min >= 60.0) return false;
    double longitude = lon_deg + lon_min / 60.0;
    if (p[8] == 'W') longitude = -longitude;
    *lat = latitude;
    *lon = longitude;
    if (fmo_symbol) *fmo_symbol = f_table;
    return true;
}

bool ham_fmo_parse_aprs_beacon(const char *line, char *callsign,
                               size_t callsign_capacity, char *rig,
                               size_t rig_capacity, char *antenna,
                               size_t antenna_capacity, bool *has_position,
                               double *lat, double *lon, bool *fmo_symbol)
{
    if (callsign && callsign_capacity) callsign[0] = '\0';
    if (rig && rig_capacity) rig[0] = '\0';
    if (antenna && antenna_capacity) antenna[0] = '\0';
    if (has_position) *has_position = false;
    if (lat) *lat = 0.0;
    if (lon) *lon = 0.0;
    if (fmo_symbol) *fmo_symbol = false;
    if (!line || !callsign || callsign_capacity == 0) return false;
    const char *gt = strchr(line, '>');
    if (!gt) return false;
    const char *src = line;
    while (src < gt && (*src == ' ' || *src == '\t')) src++;
    size_t length = 0;
    while (src < gt && *src != ' ' && *src != '\t' &&
           length + 1 < callsign_capacity) {
        callsign[length++] = (char)toupper((unsigned char)*src++);
    }
    callsign[length] = '\0';
    if (length == 0) return false;
    const char *dest = gt + 1;
    if (strncmp(dest, "APFMO4", 6) != 0) return false;
    if (dest[6] != ',' && dest[6] != ':' && dest[6] != '\0') return false;
    const char *colon = strchr(dest, ':');
    if (!colon) return false;
    const char *beacon = strstr(colon + 1, "FMO-V4,BEACON,");
    if (!beacon) return false;
    double parsed_lat = 0.0, parsed_lon = 0.0;
    bool parsed_fmo_symbol = false;
    if (parse_aprs_position(colon + 1, &parsed_lat, &parsed_lon,
                            &parsed_fmo_symbol)) {
        if (has_position) *has_position = true;
        if (lat) *lat = parsed_lat;
        if (lon) *lon = parsed_lon;
    }
    if (fmo_symbol) *fmo_symbol = parsed_fmo_symbol;
    const char *p = beacon;
    while (*p) {
        const char *end = strchr(p, ',');
        const size_t token_length = end ? (size_t)(end - p) : strlen(p);
        if (token_length > 4 && strncmp(p, "RIG:", 4) == 0) {
            if (rig && rig_capacity)
                copy_aprs_value(rig, rig_capacity, p + 4, token_length - 4);
        } else if (token_length > 4 && strncmp(p, "ANT:", 4) == 0) {
            if (antenna && antenna_capacity)
                copy_aprs_value(antenna, antenna_capacity, p + 4, token_length - 4);
        }
        if (!end) break;
        p = end + 1;
    }
    return true;
}

static bool callsigns_equal(const char *a, const char *b)
{
    if (!a || !b) return false;
    a = callsign_without_ai_prefix(a);
    b = callsign_without_ai_prefix(b);
    while (*a && *b) {
        while (*a == ' ' || *a == '\t') a++;
        while (*b == ' ' || *b == '\t') b++;
        if (!*a || !*b) break;
        if (toupper((unsigned char)*a) != toupper((unsigned char)*b)) return false;
        a++;
        b++;
    }
    while (*a == ' ' || *a == '\t') a++;
    while (*b == ' ' || *b == '\t') b++;
    return *a == '\0' && *b == '\0';
}

static bool callsign_is_owner(const ham_fmo_view_t *view, const char *call)
{
    return view && view->owner_callsign[0] && callsigns_equal(call, view->owner_callsign);
}

static void retire_active_callsign(ham_fmo_view_t *view)
{
    if (!view) return;
    if (view->speaking && view->current_callsign[0] &&
            !callsign_is_owner(view, view->current_callsign)) {
        copy_field(view->last_callsign, sizeof(view->last_callsign),
                   view->current_callsign);
        copy_field(view->last_grid, sizeof(view->last_grid), view->grid);
        view->last_qso_count = view->current_qso_count;
        view->last_qso_count_known = view->current_qso_count_known;
        view->last_source = view->current_source;
    }
    view->speaking = false;
    view->is_host = false;
    view->cross_server = false;
}

static void remove_owner_from_view(ham_fmo_view_t *view)
{
    if (!view || !view->owner_callsign[0]) return;
    if (callsign_is_owner(view, view->current_callsign)) {
        view->current_callsign[0] = '\0';
        view->grid[0] = '\0';
        view->current_lat = 0.0;
        view->current_lon = 0.0;
        view->current_gps = false;
        view->current_source = HAM_FMO_SOURCE_UNKNOWN;
        view->current_qso_count = 0;
        view->current_qso_count_known = false;
        view->speaking = false;
        view->is_host = false;
        view->cross_server = false;
    }
    if (callsign_is_owner(view, view->last_callsign)) {
        view->last_callsign[0] = '\0';
        view->last_grid[0] = '\0';
        view->last_lat = 0.0;
        view->last_lon = 0.0;
        view->last_gps = false;
        view->last_source = HAM_FMO_SOURCE_UNKNOWN;
        view->last_qso_count = 0;
        view->last_qso_count_known = false;
    }
    if (callsign_is_owner(view, view->raw_event_callsign)) {
        view->raw_event[0] = '\0';
        view->raw_event_callsign[0] = '\0';
    }
    size_t write = 0;
    for (size_t i = 0; i < view->qso_log_count; ++i) {
        if (callsign_is_owner(view, view->qso_logs[i].callsign)) continue;
        if (write != i) view->qso_logs[write] = view->qso_logs[i];
        write++;
    }
    view->qso_log_count = (uint16_t)write;
}

static bool ascii_contains_ci(const char *text, const char *needle)
{
    if (!text || !needle || !needle[0]) return false;
    for (const char *start = text; *start; ++start) {
        const char *a = start;
        const char *b = needle;
        while (*a && *b &&
               tolower((unsigned char)*a) == tolower((unsigned char)*b)) {
            a++;
            b++;
        }
        if (!*b) return true;
    }
    return false;
}

static bool native_fmo_grid(const char *grid)
{
    if (!grid) return false;
    const size_t length = strlen(grid);
    if (length != 6 && length != 8) return false;
    if (grid[0] < 'A' || grid[0] > 'R' || grid[1] < 'A' || grid[1] > 'R') return false;
    if (!isdigit((unsigned char)grid[2]) || !isdigit((unsigned char)grid[3])) return false;
    if (grid[4] < 'a' || grid[4] > 'x' || grid[5] < 'a' || grid[5] > 'x') return false;
    if (length == 8 &&
            (!isdigit((unsigned char)grid[6]) || !isdigit((unsigned char)grid[7]))) return false;
    return true;
}

ham_fmo_source_t ham_fmo_source_from_vendor(uint32_t vendor)
{
    /* FMO voice protocol: reserved (0x0000-0x0FFF) and formal/radio
     * (0x3000-0xFFFFFFFF) vendors are RF/FMO hardware; experimental
     * (0x1000-0x1FFF) and software (0x2000-0x2FFF) vendors are community
     * clients. */
    return vendor <= 0x0FFFu || vendor >= 0x3000u
               ? HAM_FMO_SOURCE_FMO : HAM_FMO_SOURCE_SOFTWARE;
}

static ham_fmo_source_t classify_source(const char *raw_call, cJSON *data, const char *grid)
{
    if (callsign_has_ai_prefix(raw_call)) return HAM_FMO_SOURCE_AI_PASSPORT;

    static const char *const source_keys[] = {
        "source", "sourceType", "clientType", "deviceType",
    };
    const char *source = json_first_string(data, source_keys,
                                           sizeof(source_keys) / sizeof(source_keys[0]));
    if (source) {
        if ((ascii_contains_ci(source, "ai") && ascii_contains_ci(source, "passport")) ||
                ascii_contains_ci(source, "ai-passport") ||
                ascii_contains_ci(source, "ai_passport")) {
            return HAM_FMO_SOURCE_AI_PASSPORT;
        }
        if (ascii_contains_ci(source, "fmo") || ascii_contains_ci(source, "hardware") ||
                ascii_contains_ci(source, "device")) {
            return HAM_FMO_SOURCE_FMO;
        }
        if (ascii_contains_ci(source, "software") || ascii_contains_ci(source, "client") ||
                ascii_contains_ci(source, "web") || ascii_contains_ci(source, "app")) {
            return HAM_FMO_SOURCE_SOFTWARE;
        }
    }

    double vendor_value = 0.0;
    if (json_number(data, "vendor", &vendor_value) &&
            vendor_value >= 0.0 && vendor_value <= 4294967295.0 &&
            (double)(uint32_t)vendor_value == vendor_value) {
        return ham_fmo_source_from_vendor((uint32_t)vendor_value);
    }

    /* FMO 4.3.5 does not emit a source field. Native FMO hardware forwards a
     * canonical six/eight-character locator (AA00aa), while software clients
     * in the observed stream send an all-uppercase locator or an empty value.
     * Classify each event independently because the same callsign can switch
     * between the two sources. */
    return native_fmo_grid(grid) ? HAM_FMO_SOURCE_FMO : HAM_FMO_SOURCE_SOFTWARE;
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
            const char *raw_call = json_string(data, "callsign");
            const char *call = callsign_without_ai_prefix(raw_call);
            const char *grid = json_string(data, "grid");
            double gps_lat = 0.0, gps_lon = 0.0;
            const bool has_gps = json_extract_gps(data, &gps_lat, &gps_lon);
            const ham_fmo_source_t source = classify_source(raw_call, data, grid);
            cJSON *speak = cJSON_GetObjectItem(data, "isSpeaking");
            cJSON *host_item = cJSON_GetObjectItem(data, "isHost");
            cJSON *cross_item = cJSON_GetObjectItem(data, "crossServer");
            const bool speaking = cJSON_IsBool(speak) ? cJSON_IsTrue(speak) : false;
            const bool is_host = cJSON_IsBool(host_item) ? cJSON_IsTrue(host_item) : false;
            const bool cross_server = cJSON_IsBool(cross_item) ? cJSON_IsTrue(cross_item) : false;
            if (callsign_is_owner(view, call)) {
                retire_active_callsign(view);
                cJSON_Delete(root);
                return;
            }
            if (speaking && call && call[0]) {
                copy_field(view->raw_event, sizeof(view->raw_event), json);
                copy_field(view->raw_event_callsign,
                           sizeof(view->raw_event_callsign), call);
            }
            static const char *const device_keys[] = {
                "deviceName", "device_name", "rigName", "rig_name", "rig", "radio",
                "device", "RIG",
            };
            static const char *const antenna_keys[] = {
                "antenna", "antName", "ant_name", "ant", "ANT",
            };
            const char *device = json_reachability_string(data, device_keys,
                                                           sizeof(device_keys) / sizeof(device_keys[0]));
            const char *antenna = json_reachability_string(data, antenna_keys,
                                                            sizeof(antenna_keys) / sizeof(antenna_keys[0]));
            if (speaking && call && call[0]) {
                const bool same_active = view->speaking && view->current_callsign[0] &&
                                         strcmp(view->current_callsign, call) == 0;
                if (!same_active) {
                    if (view->current_callsign[0]) {
                        copy_field(view->last_callsign, sizeof(view->last_callsign),
                                   view->current_callsign);
                        copy_field(view->last_grid, sizeof(view->last_grid), view->grid);
                        view->last_lat = view->current_lat;
                        view->last_lon = view->current_lon;
                        view->last_gps = view->current_gps;
                        view->last_qso_count = view->current_qso_count;
                        view->last_qso_count_known = view->current_qso_count_known;
                        view->last_source = view->current_source;
                    }
                    copy_field(view->current_callsign, sizeof(view->current_callsign), call);
                    copy_field(view->grid, sizeof(view->grid), grid);
                    view->current_lat = has_gps ? gps_lat : 0.0;
                    view->current_lon = has_gps ? gps_lon : 0.0;
                    view->current_gps = has_gps;
                    copy_field(view->device, sizeof(view->device), device);
                    copy_field(view->antenna, sizeof(view->antenna), antenna);
                    view->current_qso_count = 0;
                    view->current_qso_count_known = false;
                    view->current_source = source;
                    view->callsign_seq++;
                } else {
                    if (grid && grid[0]) copy_field(view->grid, sizeof(view->grid), grid);
                    if (has_gps) {
                        view->current_lat = gps_lat;
                        view->current_lon = gps_lon;
                        view->current_gps = true;
                    }
                    if (device && device[0]) copy_field(view->device, sizeof(view->device), device);
                    if (antenna && antenna[0])
                        copy_field(view->antenna, sizeof(view->antenna), antenna);
                    if (source != HAM_FMO_SOURCE_UNKNOWN) view->current_source = source;
                }
                view->speaking = true;
                view->is_host = is_host;
                view->cross_server = cross_server;
                view->event_count++;
            } else {
                if (view->speaking && view->current_callsign[0]) {
                    copy_field(view->last_callsign, sizeof(view->last_callsign),
                               view->current_callsign);
                    copy_field(view->last_grid, sizeof(view->last_grid), view->grid);
                    view->last_lat = view->current_lat;
                    view->last_lon = view->current_lon;
                    view->last_gps = view->current_gps;
                    view->last_qso_count = view->current_qso_count;
                    view->last_qso_count_known = view->current_qso_count_known;
                    view->last_source = view->current_source;
                } else if (!view->current_callsign[0] && call && call[0]) {
                    copy_field(view->last_callsign, sizeof(view->last_callsign), call);
                    copy_field(view->last_grid, sizeof(view->last_grid), grid);
                    view->last_lat = has_gps ? gps_lat : 0.0;
                    view->last_lon = has_gps ? gps_lon : 0.0;
                    view->last_gps = has_gps;
                    view->last_source = source;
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
                        call = callsign_without_ai_prefix(call);
                        copy_field(log->callsign, sizeof(log->callsign), call);
                        copy_field(log->grid, sizeof(log->grid), json_string(item, "grid"));
                        if (callsign_is_owner(view, log->callsign)) continue;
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

static size_t apply_active_stations(ham_fmo_view_t *view, cJSON *list)
{
    size_t count = 0;
    if (cJSON_IsArray(list)) {
        cJSON *item = NULL;
        cJSON_ArrayForEach(item, list) {
            if (count >= HAM_FMO_MAX_ACTIVE_STATIONS || !cJSON_IsObject(item)) break;
            const char *name = json_string(item, "name");
            if (!name) name = json_string(item, "callsign");
            double uid = -1.0;
            if (!name || !name[0] || !json_number(item, "uid", &uid)) continue;
            ham_fmo_station_t *station = &view->active_stations[count++];
            memset(station, 0, sizeof(*station));
            station->uid = (int)uid;
            copy_field(station->name, sizeof(station->name), name);
            station->favorite = false;
        }
    }
    view->active_station_count = (uint16_t)count;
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
    if (type && sub && strcmp(type, "config") == 0 && cJSON_IsObject(data)) {
        if (strcmp(sub, "getUserPhyDeviceNameResponse") == 0) {
            const char *name = json_string(data, "deviceName");
            if (name) {
                copy_field(view->host_device, sizeof(view->host_device), name);
            }
            recognized = true;
        } else if (strcmp(sub, "getUserPhyAntResponse") == 0) {
            const char *ant = json_string(data, "ant");
            if (ant) {
                copy_field(view->host_antenna, sizeof(view->host_antenna), ant);
            }
            recognized = true;
        }
    } else if (type && sub && strcmp(type, "user") == 0 && cJSON_IsObject(data)) {
        if (strcmp(sub, "getInfoResponse") == 0) {
            const char *owner = callsign_without_ai_prefix(json_string(data, "callsign"));
            if (owner && owner[0]) {
                copy_field(view->owner_callsign, sizeof(view->owner_callsign), owner);
                remove_owner_from_view(view);
            }
            recognized = true;
        }
    } else if (type && sub && strcmp(type, "station") == 0 && cJSON_IsObject(data)) {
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
        } else if (strcmp(sub, "getActiveListResponse") == 0) {
            cJSON *list = cJSON_GetObjectItem(data, "list");
            (void)apply_active_stations(view, list);
            recognized = true;
        } else if (strcmp(sub, "setCurrentResponse") == 0) {
            recognized = true;
        }
    }
    cJSON_Delete(root);
    return recognized;
}

bool ham_fmo_parse_voice_header(const uint8_t *data, size_t length,
                                ham_fmo_voice_header_t *out)
{
    if (!data || !out || length < 81 || length > 1400) return false;
    if (read_le16(data) != 1) return false;
    if (read_le32(data + 30) != (uint32_t)length) return false;
    const uint16_t frame_num = read_le16(data + 34);
    if (frame_num == 0 || frame_num > (1400 - 64) / 17) return false;
    const uint32_t checksum = read_le32(data + 36);
    if (crc32_bytes(data + 64, length - 64) != checksum) return false;

    memset(out, 0, sizeof(*out));
    out->version = 1;
    out->vendor = read_le32(data + 2);
    out->uid = read_le32(data + 6);
    char callsign[13] = {0};
    memcpy(callsign, data + 10, 12);
    copy_field(out->callsign, sizeof(out->callsign), callsign);
    out->stream_begin_utc = read_le32(data + 22);
    out->timestamp = read_le32(data + 26);
    out->length = read_le32(data + 30);
    out->frame_num = frame_num;
    out->checksum = checksum;
    out->smeter = data[40];
    out->server_uid = read_le32(data + 41);
    return true;
}

bool ham_fmo_apply_voice_packet(ham_fmo_view_t *view, const uint8_t *data,
                                size_t length)
{
    if (!view) return false;
    ham_fmo_voice_header_t header;
    if (!ham_fmo_parse_voice_header(data, length, &header)) return false;
    const ham_fmo_source_t source = callsign_has_ai_prefix(header.callsign)
                                        ? HAM_FMO_SOURCE_AI_PASSPORT
                                        : ham_fmo_source_from_vendor(header.vendor);
    const char *call = callsign_without_ai_prefix(header.callsign);
    if (view->current_callsign[0] && callsigns_equal(view->current_callsign, call))
        view->current_source = source;
    if (view->last_callsign[0] && callsigns_equal(view->last_callsign, call))
        view->last_source = source;
    return true;
}

uint32_t ham_fmo_count_qso_callsign(const char *json, const char *callsign)
{
    if (!json || !callsign || !callsign[0]) return 0;
    cJSON *root = cJSON_Parse(json);
    if (!root) return 0;
    const char *type = json_string(root, "type");
    const char *sub = json_string(root, "subType");
    cJSON *data = cJSON_GetObjectItem(root, "data");
    cJSON *list = cJSON_IsObject(data) ? cJSON_GetObjectItem(data, "list") : NULL;
    uint32_t matches = 0;
    if (type && sub && strcmp(type, "qso") == 0 && strcmp(sub, "getListResponse") == 0 &&
            cJSON_IsArray(list)) {
        static const char *const keys[] = {
            "toCallsign", "callSign", "callsign", "call", "toCall",
        };
        cJSON *item = NULL;
        cJSON_ArrayForEach(item, list) {
            if (!cJSON_IsObject(item)) continue;
            const char *call = json_first_string(item, keys, sizeof(keys) / sizeof(keys[0]));
            if (callsigns_equal(call, callsign)) matches++;
        }
    }
    cJSON_Delete(root);
    return matches;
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

int ham_fmo_build_user_info(char *out, size_t capacity)
{
    return build(out, capacity,
                 "{\"type\":\"user\",\"subType\":\"getInfo\",\"data\":{}}");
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

int ham_fmo_build_active_station_list(char *out, size_t capacity, unsigned start, unsigned count)
{
    if (!out || capacity == 0) return -1;
    const int n = snprintf(out, capacity,
                           "{\"type\":\"station\",\"subType\":\"getActiveList\","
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
