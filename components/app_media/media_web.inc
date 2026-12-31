/* Included by app_media.c: embedded LAN configuration page and JSON API. */

#include "ham_settings.h"

#define HAM_WEB_BODY_MAX 2048
#define WEB_SAT_PAGE_SIZE 16

extern const uint8_t ham_web_start[] asm("_binary_web_html_start");
extern const uint8_t ham_web_end[] asm("_binary_web_html_end");

static void web_settings_defaults(ham_settings_t *settings)
{
    memset(settings, 0, sizeof(*settings));
    settings->lat = 45.8038;
    settings->lon = 126.5349;
    settings->alt_m = 150.0;
    settings->timezone_hours = 8.0f;
    settings->volume = 65;
    settings->tone_hz = 700;
    settings->wpm = 20;
}

static void web_settings_normalize(ham_settings_t *settings)
{
    settings->lat = ham_clamp_lat(settings->lat);
    settings->lon = ham_clamp_lon(settings->lon);
    settings->alt_m = ham_clamp_alt(settings->alt_m);
    settings->timezone_hours = ham_clamp_timezone(settings->timezone_hours);
    if (settings->volume < 0) settings->volume = 0;
    if (settings->volume > 100) settings->volume = 100;
    if (settings->tone_hz < 400) settings->tone_hz = 400;
    if (settings->tone_hz > 1200) settings->tone_hz = 1200;
    if (settings->wpm < 8) settings->wpm = 8;
    if (settings->wpm > 35) settings->wpm = 35;
    settings->custom_url[HAM_SETTINGS_URL_MAX - 1] = '\0';
}

static bool web_settings_load(ham_settings_t *settings)
{
    web_settings_defaults(settings);
    nvs_handle_t nvs;
    stored_ham_settings_t stored;
    size_t length = sizeof(stored);
    esp_err_t err = nvs_open("ham", NVS_READONLY, &nvs);
    if (err == ESP_OK) {
        err = nvs_get_blob(nvs, "settings", &stored, &length);
        nvs_close(nvs);
    }
    if (err == ESP_OK && length == sizeof(stored) && stored.magic == HAM_SETTINGS_MAGIC) {
        *settings = stored.settings;
        web_settings_normalize(settings);
        return true;
    }
    return false;
}

static esp_err_t web_settings_store(const ham_settings_t *settings)
{
    nvs_handle_t nvs;
    esp_err_t err = nvs_open("ham", NVS_READWRITE, &nvs);
    if (err != ESP_OK) return err;
    const stored_ham_settings_t stored = {.magic = HAM_SETTINGS_MAGIC, .settings = *settings};
    err = nvs_set_blob(nvs, "settings", &stored, sizeof(stored));
    if (err == ESP_OK) err = nvs_commit(nvs);
    nvs_close(nvs);
    return err;
}

static esp_err_t web_send_json(httpd_req_t *req, cJSON *root)
{
    if (!root) return ESP_ERR_NO_MEM;
    char *text = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (!text) return ESP_ERR_NO_MEM;
    httpd_resp_set_type(req, "application/json; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    const esp_err_t err = httpd_resp_sendstr(req, text);
    free(text);
    return err;
}

static esp_err_t web_send_error(httpd_req_t *req, const char *status, const char *message)
{
    if (status) httpd_resp_set_status(req, status);
    cJSON *root = cJSON_CreateObject();
    if (root) cJSON_AddStringToObject(root, "error", message ? message : "request failed");
    return web_send_json(req, root);
}

static app_media_fmo_t *web_fmo_snapshot_alloc(void)
{
    app_media_fmo_t *snapshot = heap_caps_malloc(
        sizeof(*snapshot), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!snapshot) snapshot = malloc(sizeof(*snapshot));
    if (snapshot) app_media_fmo_get(snapshot);
    return snapshot;
}

static char *web_read_body(httpd_req_t *req)
{
    if (req->content_len <= 0 || req->content_len >= HAM_WEB_BODY_MAX) return NULL;
    char *body = heap_caps_malloc(HAM_WEB_BODY_MAX, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!body) body = malloc(HAM_WEB_BODY_MAX);
    if (!body) return NULL;
    size_t received = 0;
    int remaining = (int)req->content_len;
    while (remaining > 0) {
        const int chunk = httpd_req_recv(req, body + received, (size_t)remaining);
        if (chunk == HTTPD_SOCK_ERR_TIMEOUT) continue;
        if (chunk <= 0) {
            free(body);
            return NULL;
        }
        received += (size_t)chunk;
        remaining -= chunk;
    }
    body[received] = '\0';
    return body;
}

static bool web_opt_number(const cJSON *root, const char *key, double *out)
{
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(root, key);
    if (!item) return true;
    if (!cJSON_IsNumber(item) || !isfinite(item->valuedouble)) return false;
    *out = item->valuedouble;
    return true;
}

static bool web_opt_string(const cJSON *root, const char *key, char *out, size_t capacity,
                           bool *present)
{
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(root, key);
    if (present) *present = item != NULL;
    if (!item) return true;
    if (!cJSON_IsString(item) || !item->valuestring || strlen(item->valuestring) >= capacity) {
        return false;
    }
    snprintf(out, capacity, "%s", item->valuestring);
    return true;
}

static int web_hex_digit(char ch)
{
    if (ch >= '0' && ch <= '9') return ch - '0';
    if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
    if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
    return -1;
}

static void web_url_decode(const char *src, char *dst, size_t capacity)
{
    if (!dst || capacity == 0) return;
    dst[0] = '\0';
    if (!src) return;
    size_t written = 0;
    for (size_t i = 0; src[i] && written + 1 < capacity; ++i) {
        char ch = src[i];
        if (ch == '+') {
            dst[written++] = ' ';
        } else if (ch == '%' && src[i + 1] && src[i + 2]) {
            const int hi = web_hex_digit(src[i + 1]);
            const int lo = web_hex_digit(src[i + 2]);
            if (hi >= 0 && lo >= 0) {
                dst[written++] = (char)((hi << 4) | lo);
                i += 2;
            } else {
                dst[written++] = ch;
            }
        } else {
            dst[written++] = ch;
        }
    }
    dst[written] = '\0';
}

static void web_tracked_load(uint32_t ids[HAM_SAT_TRACKED_MAX], unsigned *count)
{
    if (!ids || !count) return;
    *count = ham_sat_tracked_defaults(ids);
    nvs_handle_t nvs;
    ham_sat_tracked_storage_t stored = {0};
    size_t length = sizeof(stored);
    if (nvs_open("ham", NVS_READONLY, &nvs) != ESP_OK) return;
    const esp_err_t err = nvs_get_blob(nvs, "tracked", &stored, &length);
    nvs_close(nvs);
    if (err != ESP_OK || length != sizeof(stored) ||
            stored.magic != HAM_SAT_TRACKED_MAGIC ||
            stored.count > HAM_SAT_TRACKED_MAX) return;
    unsigned written = 0;
    for (unsigned i = 0; i < stored.count; ++i) {
        const uint32_t id = stored.ids[i];
        if (id == 0) continue;
        bool duplicate = false;
        for (unsigned j = 0; j < written; ++j) {
            if (ids[j] == id) {
                duplicate = true;
                break;
            }
        }
        if (!duplicate) ids[written++] = id;
    }
    if (app_media_sat_count() > 0) {
        unsigned valid = 0;
        for (unsigned i = 0; i < written; ++i) {
            if (app_media_sat_find(ids[i], NULL)) ids[valid++] = ids[i];
        }
        written = valid;
    }
    *count = written;
}

static esp_err_t web_tracked_store(const uint32_t ids[HAM_SAT_TRACKED_MAX],
                                   unsigned count)
{
    if (!ids || count > HAM_SAT_TRACKED_MAX) return ESP_ERR_INVALID_ARG;
    ham_sat_tracked_storage_t stored = {
        .magic = HAM_SAT_TRACKED_MAGIC,
        .count = count,
    };
    if (count > 0) memcpy(stored.ids, ids, count * sizeof(ids[0]));
    nvs_handle_t nvs;
    esp_err_t err = nvs_open("ham", NVS_READWRITE, &nvs);
    if (err != ESP_OK) return err;
    err = nvs_set_blob(nvs, "tracked", &stored, sizeof(stored));
    if (err == ESP_OK) err = nvs_commit(nvs);
    nvs_close(nvs);
    return err;
}

static cJSON *web_tracked_json(const uint32_t ids[HAM_SAT_TRACKED_MAX],
                               unsigned count, bool auto_tracked)
{
    cJSON *array = cJSON_CreateArray();
    if (!array) return NULL;
    for (unsigned i = 0; i < count; ++i) {
        ham_sat_gp_t info = {0};
        const bool found = app_media_sat_find(ids[i], &info);
        cJSON *item = cJSON_CreateObject();
        if (!item) {
            cJSON_Delete(array);
            return NULL;
        }
        cJSON_AddNumberToObject(item, "norad", (double)ids[i]);
        cJSON_AddStringToObject(item, "name", found ? info.name : "未知卫星");
        if (auto_tracked) cJSON_AddBoolToObject(item, "auto", true);
        cJSON_AddItemToArray(array, item);
    }
    return array;
}

static esp_err_t web_satellites_get_handler(httpd_req_t *req)
{
    char query[192] = {0};
    char encoded_query[64] = {0};
    char search[64] = {0};
    char offset_text[16] = {0};
    const size_t query_length = httpd_req_get_url_query_len(req);
    if (query_length > 0) {
        if (query_length >= sizeof(query) ||
                httpd_req_get_url_query_str(req, query, sizeof(query)) != ESP_OK) {
            return web_send_error(req, "400 Bad Request", "查询参数过长");
        }
        if (httpd_query_key_value(query, "q", encoded_query,
                                  sizeof(encoded_query)) == ESP_OK) {
            web_url_decode(encoded_query, search, sizeof(search));
        }
        if (httpd_query_key_value(query, "offset", offset_text,
                                  sizeof(offset_text)) != ESP_OK) {
            offset_text[0] = '\0';
        }
    }
    size_t offset = 0;
    if (offset_text[0]) {
        char *end = NULL;
        const unsigned long parsed = strtoul(offset_text, &end, 10);
        if (!end || *end || parsed > 1000000UL) offset = 0;
        else offset = (size_t)parsed;
    }

    ham_sat_gp_t results[WEB_SAT_PAGE_SIZE] = {0};
    size_t total = 0;
    const size_t count = app_media_sat_search(
        search, offset, results, WEB_SAT_PAGE_SIZE, &total);
    uint32_t tracked[HAM_SAT_TRACKED_MAX] = {0};
    unsigned tracked_count = 0;
    web_tracked_load(tracked, &tracked_count);
    uint32_t auto_ids[HAM_SAT_TRACKED_MAX] = {0};
    const size_t auto_count = app_media_sat_auto_tracked(
        auto_ids, HAM_SAT_TRACKED_MAX);
    unsigned effective_count = tracked_count;
    for (size_t i = 0; i < auto_count; ++i) {
        bool duplicate = false;
        for (unsigned j = 0; j < tracked_count; ++j) {
            if (tracked[j] == auto_ids[i]) {
                duplicate = true;
                break;
            }
        }
        if (!duplicate && effective_count < HAM_SAT_TRACKED_MAX) effective_count++;
    }

    cJSON *root = cJSON_CreateObject();
    cJSON *tracked_array = web_tracked_json(tracked, tracked_count, false);
    cJSON *auto_array = web_tracked_json(auto_ids, (unsigned)auto_count, true);
    cJSON *result_array = cJSON_CreateArray();
    if (!root || !tracked_array || !auto_array || !result_array) {
        cJSON_Delete(root);
        cJSON_Delete(tracked_array);
        cJSON_Delete(auto_array);
        cJSON_Delete(result_array);
        return web_send_error(req, "500 Internal Server Error", "out of memory");
    }
    cJSON_AddNumberToObject(root, "catalog_count", (double)app_media_sat_count());
    cJSON_AddNumberToObject(root, "tracked_count", effective_count);
    cJSON_AddNumberToObject(root, "manual_tracked_count", tracked_count);
    cJSON_AddNumberToObject(root, "auto_tracked_count", (double)auto_count);
    cJSON_AddNumberToObject(root, "tracked_max", HAM_SAT_TRACKED_MAX);
    cJSON_AddNumberToObject(root, "total", (double)total);
    cJSON_AddNumberToObject(root, "offset", (double)offset);
    cJSON_AddStringToObject(root, "query", search);
    cJSON_AddItemToObject(root, "tracked", tracked_array);
    cJSON_AddItemToObject(root, "auto_tracked", auto_array);
    for (size_t i = 0; i < count; ++i) {
        cJSON *item = cJSON_CreateObject();
        if (!item) {
            cJSON_Delete(root);
            cJSON_Delete(result_array);
            return web_send_error(req, "500 Internal Server Error", "out of memory");
        }
        cJSON_AddNumberToObject(item, "norad", (double)results[i].norad);
        cJSON_AddStringToObject(item, "name", results[i].name);
        cJSON_AddItemToArray(result_array, item);
    }
    cJSON_AddItemToObject(root, "results", result_array);
    return web_send_json(req, root);
}

static esp_err_t web_satellites_post_handler(httpd_req_t *req)
{
    char *body = web_read_body(req);
    if (!body) return web_send_error(req, "400 Bad Request", "invalid request body");
    cJSON *root = cJSON_Parse(body);
    mbedtls_platform_zeroize(body, HAM_WEB_BODY_MAX);
    free(body);
    if (!root || !cJSON_IsObject(root)) {
        cJSON_Delete(root);
        return web_send_error(req, "400 Bad Request", "invalid JSON");
    }
    const cJSON *array = cJSON_GetObjectItemCaseSensitive(root, "tracked");
    if (!cJSON_IsArray(array)) {
        cJSON_Delete(root);
        return web_send_error(req, "400 Bad Request", "缺少 tracked 数组");
    }
    const int items = cJSON_GetArraySize(array);
    if (items < 0 || items > HAM_SAT_TRACKED_MAX) {
        cJSON_Delete(root);
        return web_send_error(req, "400 Bad Request", "关注卫星最多 32 颗");
    }
    uint32_t ids[HAM_SAT_TRACKED_MAX] = {0};
    unsigned count = 0;
    const cJSON *item = NULL;
    cJSON_ArrayForEach(item, array) {
        if (!cJSON_IsNumber(item) || !isfinite(item->valuedouble) ||
                item->valuedouble < 1.0 ||
                item->valuedouble > (double)UINT32_MAX ||
                floor(item->valuedouble) != item->valuedouble) {
            cJSON_Delete(root);
            return web_send_error(req, "400 Bad Request", "NORAD 编号无效");
        }
        const uint32_t id = (uint32_t)item->valuedouble;
        bool duplicate = false;
        for (unsigned i = 0; i < count; ++i) {
            if (ids[i] == id) {
                duplicate = true;
                break;
            }
        }
        if (duplicate) continue;
        if (app_media_sat_count() > 0 && !app_media_sat_find(id, NULL)) {
            cJSON_Delete(root);
            return web_send_error(req, "400 Bad Request", "卫星不在当前星历中");
        }
        ids[count++] = id;
    }
    cJSON_Delete(root);
    if (web_tracked_store(ids, count) != ESP_OK) {
        return web_send_error(req, "500 Internal Server Error", "关注列表保存失败");
    }
    atomic_fetch_add(&s_media.settings_version, 1);

    cJSON *reply = cJSON_CreateObject();
    cJSON *tracked_array = web_tracked_json(ids, count, false);
    if (!reply || !tracked_array) {
        cJSON_Delete(reply);
        cJSON_Delete(tracked_array);
        return web_send_error(req, "500 Internal Server Error", "out of memory");
    }
    cJSON_AddBoolToObject(reply, "ok", true);
    cJSON_AddNumberToObject(reply, "tracked_count", count);
    cJSON_AddNumberToObject(reply, "tracked_max", HAM_SAT_TRACKED_MAX);
    cJSON_AddStringToObject(reply, "message", "关注列表已保存并同步到设备。");
    cJSON_AddItemToObject(reply, "tracked", tracked_array);
    return web_send_json(req, reply);
}

static esp_err_t web_index_handler(httpd_req_t *req)
{
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    const size_t length = (size_t)(ham_web_end - ham_web_start - 1);
    return httpd_resp_send(req, (const char *)ham_web_start, (ssize_t)length);
}

static esp_err_t web_status_handler(httpd_req_t *req)
{
    app_media_network_t network;
    app_media_weather_t weather;
    app_media_ephemeris_t ephem;
    app_media_sstv_schedule_t sstv_schedule;
    char fmo_map_status[128] = {0};
    app_media_network_get(&network);
    app_media_weather_get(&weather);
    app_media_ephemeris_get(&ephem);
    app_media_sstv_schedule_get(&sstv_schedule);
    fmo_map_status_snapshot(fmo_map_status, sizeof(fmo_map_status));
    app_media_fmo_t *fmo = web_fmo_snapshot_alloc();
    if (!fmo) return web_send_error(req, "500 Internal Server Error", "out of memory");
    ham_settings_t settings;
    (void)web_settings_load(&settings);

    cJSON *root = cJSON_CreateObject();
    if (!root) {
        free(fmo);
        return web_send_error(req, "500 Internal Server Error", "out of memory");
    }
    cJSON_AddBoolToObject(root, "connected", network.connected);
    cJSON_AddBoolToObject(root, "configured", network.configured);
    cJSON_AddStringToObject(root, "ssid", network.ssid);
    cJSON_AddStringToObject(root, "ip", network.ip);
    cJSON_AddNumberToObject(root, "rssi", network.rssi);
    cJSON_AddBoolToObject(root, "time_valid", network.time_valid);
    cJSON_AddBoolToObject(root, "ap_active", network.ap_active);
    cJSON_AddStringToObject(root, "ap_ssid", network.ap_ssid);
    cJSON_AddStringToObject(root, "ap_ip", network.ap_ip);
    cJSON_AddStringToObject(root, "ap_password", HAM_AP_PASSWORD);
    cJSON_AddNumberToObject(root, "sat_count", (double)app_media_sat_count());
    cJSON_AddStringToObject(root, "ephemeris_date", ephem.date);
    cJSON_AddStringToObject(root, "ephemeris_message", ephem.message);
    cJSON_AddNumberToObject(root, "sstv_event_count",
                            (double)sstv_schedule.event_count);
    cJSON_AddNumberToObject(root, "sstv_auto_count",
                            (double)sstv_schedule.auto_count);
    cJSON_AddBoolToObject(root, "sstv_schedule_refreshing",
                          sstv_schedule.refreshing);
    cJSON_AddBoolToObject(root, "sstv_schedule_attempted",
                          sstv_schedule.attempted);
    cJSON_AddBoolToObject(root, "sstv_schedule_updated",
                          sstv_schedule.updated);
    cJSON_AddBoolToObject(root, "weather_valid", weather.valid);
    cJSON_AddNumberToObject(root, "temperature_c", weather.valid ? weather.temperature_c : 0.0);
    cJSON_AddStringToObject(root, "weather_condition", weather.valid ? weather.condition : "");
    cJSON_AddNumberToObject(root, "lat", settings.lat);
    cJSON_AddNumberToObject(root, "lon", settings.lon);
    cJSON_AddNumberToObject(root, "alt_m", settings.alt_m);
    cJSON_AddNumberToObject(root, "timezone_hours", settings.timezone_hours);
    cJSON_AddNumberToObject(root, "volume", settings.volume);
    cJSON_AddNumberToObject(root, "tone_hz", settings.tone_hz);
    cJSON_AddNumberToObject(root, "wpm", settings.wpm);
    cJSON_AddStringToObject(root, "radio_url", settings.custom_url);
    cJSON_AddStringToObject(root, "fmo_host", fmo->host);
    cJSON_AddStringToObject(root, "fmo_status", fmo->status);
    cJSON_AddStringToObject(root, "fmo_map_status", fmo_map_status);
    free(fmo);
    return web_send_json(req, root);
}

static esp_err_t web_settings_handler(httpd_req_t *req)
{
    char *body = web_read_body(req);
    if (!body) return web_send_error(req, "400 Bad Request", "invalid request body");
    cJSON *root = cJSON_Parse(body);
    mbedtls_platform_zeroize(body, HAM_WEB_BODY_MAX);
    free(body);
    if (!root || !cJSON_IsObject(root)) {
        cJSON_Delete(root);
        return web_send_error(req, "400 Bad Request", "invalid JSON");
    }

    ham_settings_t next;
    (void)web_settings_load(&next);
    double lat = next.lat, lon = next.lon, alt_m = next.alt_m, tz = next.timezone_hours;
    double volume = next.volume, tone = next.tone_hz, wpm = next.wpm;
    char radio_url[HAM_SETTINGS_URL_MAX];
    char fmo_host[192];
    snprintf(radio_url, sizeof(radio_url), "%s", next.custom_url);
    app_media_fmo_t *fmo_snapshot = web_fmo_snapshot_alloc();
    if (!fmo_snapshot) {
        cJSON_Delete(root);
        return web_send_error(req, "500 Internal Server Error", "out of memory");
    }
    snprintf(fmo_host, sizeof(fmo_host), "%s", fmo_snapshot->host);
    free(fmo_snapshot);
    bool fmo_present = false;
    const bool ok = web_opt_number(root, "lat", &lat) &&
                    web_opt_number(root, "lon", &lon) &&
                    web_opt_number(root, "alt_m", &alt_m) &&
                    web_opt_number(root, "timezone_hours", &tz) &&
                    web_opt_number(root, "volume", &volume) &&
                    web_opt_number(root, "tone_hz", &tone) &&
                    web_opt_number(root, "wpm", &wpm) &&
                    web_opt_string(root, "radio_url", radio_url, sizeof(radio_url), NULL) &&
                    web_opt_string(root, "fmo_host", fmo_host, sizeof(fmo_host), &fmo_present);
    cJSON_Delete(root);
    if (!ok) return web_send_error(req, "400 Bad Request", "invalid setting value");

    next.lat = lat;
    next.lon = lon;
    next.alt_m = alt_m;
    next.timezone_hours = (float)tz;
    next.volume = (int)llround(fmin(fmax(volume, 0.0), 100.0));
    next.tone_hz = (int)llround(fmin(fmax(tone, 400.0), 1200.0));
    next.wpm = (int)llround(fmin(fmax(wpm, 8.0), 35.0));
    snprintf(next.custom_url, sizeof(next.custom_url), "%s", radio_url);
    web_settings_normalize(&next);
    const esp_err_t saved = web_settings_store(&next);
    if (saved != ESP_OK) return web_send_error(req, "500 Internal Server Error", "settings save failed");

    app_media_set_weather_location(next.lat, next.lon, next.alt_m);
    app_media_radio_set_volume(next.volume);
    if (fmo_present) app_media_fmo_set_host(fmo_host);
    atomic_fetch_add(&s_media.settings_version, 1);

    cJSON *reply = cJSON_CreateObject();
    if (!reply) return web_send_error(req, "500 Internal Server Error", "out of memory");
    cJSON_AddBoolToObject(reply, "ok", true);
    cJSON_AddStringToObject(reply, "message", "设置已保存，设备界面将立即同步。");
    return web_send_json(req, reply);
}

static esp_err_t web_wifi_handler(httpd_req_t *req)
{
    char *body = web_read_body(req);
    if (!body) return web_send_error(req, "400 Bad Request", "invalid request body");
    cJSON *root = cJSON_Parse(body);
    mbedtls_platform_zeroize(body, HAM_WEB_BODY_MAX);
    free(body);
    if (!root || !cJSON_IsObject(root)) {
        cJSON_Delete(root);
        return web_send_error(req, "400 Bad Request", "invalid JSON");
    }
    const cJSON *ssid_item = cJSON_GetObjectItemCaseSensitive(root, "ssid");
    const cJSON *password_item = cJSON_GetObjectItemCaseSensitive(root, "password");
    if (!cJSON_IsString(ssid_item) || !ssid_item->valuestring ||
            !cJSON_IsString(password_item) || !password_item->valuestring) {
        cJSON_Delete(root);
        return web_send_error(req, "400 Bad Request", "需要 Wi-Fi 名称和密码字段");
    }
    const size_t ssid_length = strlen(ssid_item->valuestring);
    const size_t password_length = strlen(password_item->valuestring);
    if (ssid_length == 0 || ssid_length > 32 || password_length > 64 ||
            !wifi_password_valid(password_item->valuestring)) {
        cJSON_Delete(root);
        return web_send_error(req, "400 Bad Request", "Wi-Fi 名称须为 1–32 字节，密码为空或 8–64 位");
    }
    char ssid[33] = {0};
    char password[65] = {0};
    memcpy(ssid, ssid_item->valuestring, ssid_length);
    memcpy(password, password_item->valuestring, password_length);
    cJSON_Delete(root);

    const esp_err_t err = network_configure_runtime(ssid, password, true);
    mbedtls_platform_zeroize(password, sizeof(password));
    if (err != ESP_OK) {
        mbedtls_platform_zeroize(ssid, sizeof(ssid));
        return web_send_error(req, "500 Internal Server Error", "Wi-Fi 配置保存或应用失败");
    }

    cJSON *reply = cJSON_CreateObject();
    if (!reply) {
        mbedtls_platform_zeroize(ssid, sizeof(ssid));
        return web_send_error(req, "500 Internal Server Error", "out of memory");
    }
    cJSON_AddBoolToObject(reply, "ok", true);
    cJSON_AddStringToObject(reply, "message", "配网信息已保存，设备正在连接新的 Wi-Fi。");
    const esp_err_t sent = web_send_json(req, reply);
    network_kick_reconnect();
    mbedtls_platform_zeroize(ssid, sizeof(ssid));
    return sent;
}

static esp_err_t web_scan_handler(httpd_req_t *req)
{
    if (req->content_len > 0) {
        char *discard = web_read_body(req);
        if (discard) {
            mbedtls_platform_zeroize(discard, HAM_WEB_BODY_MAX);
            free(discard);
        }
    }
    wifi_scan_config_t scan = {
        .show_hidden = false,
        .scan_type = WIFI_SCAN_TYPE_ACTIVE,
    };
    esp_err_t err = esp_wifi_scan_start(&scan, true);
    if (err != ESP_OK) return web_send_error(req, "500 Internal Server Error", "Wi-Fi 扫描启动失败");

    wifi_ap_record_t records[16];
    uint16_t count = sizeof(records) / sizeof(records[0]);
    err = esp_wifi_scan_get_ap_records(&count, records);
    if (err != ESP_OK) return web_send_error(req, "500 Internal Server Error", "Wi-Fi 扫描结果读取失败");

    cJSON *root = cJSON_CreateObject();
    if (!root) return web_send_error(req, "500 Internal Server Error", "out of memory");
    cJSON *networks = cJSON_AddArrayToObject(root, "networks");
    for (uint16_t i = 0; i < count; ++i) {
        if (!records[i].ssid[0]) continue;
        cJSON *item = cJSON_CreateObject();
        if (!item) continue;
        cJSON_AddStringToObject(item, "ssid", (const char *)records[i].ssid);
        cJSON_AddNumberToObject(item, "rssi", records[i].rssi);
        cJSON_AddNumberToObject(item, "authmode", records[i].authmode);
        cJSON_AddItemToArray(networks, item);
    }
    return web_send_json(req, root);
}

static esp_err_t web_server_start(void)
{
    if (s_media.web_started) return ESP_OK;
    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    config.stack_size = 8192;
    config.max_uri_handlers = 8;
    config.max_open_sockets = 3;
    config.lru_purge_enable = true;
    config.recv_wait_timeout = 4;
    config.send_wait_timeout = 5;
    esp_err_t err = httpd_start(&s_media.web_server, &config);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "LAN configuration server unavailable: %s", esp_err_to_name(err));
        return err;
    }
    const httpd_uri_t routes[] = {
        {.uri = "/", .method = HTTP_GET, .handler = web_index_handler},
        {.uri = "/api/status", .method = HTTP_GET, .handler = web_status_handler},
        {.uri = "/api/satellites", .method = HTTP_GET,
         .handler = web_satellites_get_handler},
        {.uri = "/api/satellites", .method = HTTP_POST,
         .handler = web_satellites_post_handler},
        {.uri = "/api/wifi", .method = HTTP_POST, .handler = web_wifi_handler},
        {.uri = "/api/scan", .method = HTTP_POST, .handler = web_scan_handler},
        {.uri = "/api/settings", .method = HTTP_POST, .handler = web_settings_handler},
    };
    for (size_t i = 0; i < sizeof(routes) / sizeof(routes[0]); ++i) {
        err = httpd_register_uri_handler(s_media.web_server, &routes[i]);
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "LAN route %s unavailable: %s", routes[i].uri, esp_err_to_name(err));
            (void)httpd_stop(s_media.web_server);
            s_media.web_server = NULL;
            return err;
        }
    }
    s_media.web_started = true;
    ESP_LOGI(TAG, "LAN configuration page ready at http://%s or http://192.168.4.1",
             s_media.network.ip[0] ? s_media.network.ip : "<device-ip>");
    return ESP_OK;
}
