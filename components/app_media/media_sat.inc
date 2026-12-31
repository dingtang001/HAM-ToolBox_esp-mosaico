/* Included by app_media.c: daily curated amateur/imaging satellite catalog. */
extern const uint8_t satellites_bin_start[] asm("_binary_satellites_bin_start");
extern const uint8_t satellites_bin_end[] asm("_binary_satellites_bin_end");

#define SAT_DIR "/nand/ham_toolbox"
#define SAT_FILE SAT_DIR "/satellites.bin"
#define SAT_TMP SAT_DIR "/satellites.tmp"
#define SAT_HEADER_SIZE 12
#define SAT_RECORD_SIZE 64
#define SAT_CATALOG_VERSION 2u
#define SSTV_EVENT_FEED_UK "https://amsat-uk.org/feed/?s=SSTV"
#define SSTV_EVENT_FEED_ARISS "https://ariss-usa.org/feed/?s=SSTV"
#define SSTV_EVENT_FEED_ARISS_IP "https://192.232.198.202/feed/?s=SSTV"
#define SSTV_EVENT_HOST "ariss-usa.org"
#define SSTV_EVENT_CACHE_MAGIC 0x53455632u
#define SSTV_EVENT_CACHE_VERSION 1u
#define SSTV_EVENT_RESPONSE_MAX 65536

typedef struct {
    uint32_t magic;
    uint32_t version;
    uint32_t count;
    ham_sat_event_t events[HAM_SAT_EVENT_MAX];
} sstv_event_cache_t;

static uint32_t sat_embedded_count(void)
{
    uint32_t count = 0;
    memcpy(&count, satellites_bin_start + 8, sizeof(count));
    return count;
}

static bool sat_embedded_contains(uint32_t norad)
{
    if (norad == 0 || memcmp(satellites_bin_start, "HSAT", 4) != 0) return false;
    uint32_t version = 0, count = 0;
    memcpy(&version, satellites_bin_start + 4, sizeof(version));
    memcpy(&count, satellites_bin_start + 8, sizeof(count));
    if (version != SAT_CATALOG_VERSION || count == 0) return false;
    size_t low = 0, high = count;
    while (low < high) {
        const size_t mid = low + (high - low) / 2;
        uint32_t candidate = 0;
        memcpy(&candidate, satellites_bin_start + SAT_HEADER_SIZE +
                                  mid * SAT_RECORD_SIZE, sizeof(candidate));
        if (candidate == norad) return true;
        if (candidate < norad) low = mid + 1;
        else high = mid;
    }
    return false;
}

static bool ensure_sat_storage(void)
{
    if (mosaico_nand_storage_mount(NULL) != ESP_OK) {
        return false;
    }
    return mkdir(SAT_DIR, 0755) == 0 || errno == EEXIST;
}

static bool load_sat_file(const char *path)
{
    FILE *file = fopen(path, "rb");
    if (!file) return false;
    if (fseek(file, 0, SEEK_END) != 0) {
        fclose(file);
        return false;
    }
    const long length = ftell(file);
    if (length < SAT_HEADER_SIZE || fseek(file, 0, SEEK_SET) != 0) {
        fclose(file);
        return false;
    }
    uint8_t *buffer = heap_caps_malloc((size_t)length, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!buffer) buffer = malloc((size_t)length);
    if (!buffer) {
        fclose(file);
        return false;
    }
    const bool ok = fread(buffer, 1, (size_t)length, file) == (size_t)length;
    fclose(file);
    if (!ok || !ham_sat_catalog_bind(buffer, (size_t)length)) {
        free(buffer);
        return false;
    }
    uint8_t *old = s_media.catalog_memory;
    s_media.catalog_memory = buffer;
    s_media.catalog_size = (size_t)length;
    s_media.catalog_from_file = true;
    free(old);
    return true;
}

static void load_ephemeris_date(void)
{
    nvs_handle_t nvs;
    int64_t day = 0;
    if (nvs_open("ephem", NVS_READONLY, &nvs) == ESP_OK) {
        uint32_t version = 0;
        if (nvs_get_u32(nvs, "ver", &version) == ESP_OK &&
                version == SAT_CATALOG_VERSION) {
            (void)nvs_get_i64(nvs, "day", &day);
        }
        nvs_close(nvs);
    }
    s_media.ephem_last_day = (int)day;
    const time_t t = (time_t)(day * 86400);
    struct tm tm_utc;
    if (day > 0 && gmtime_r(&t, &tm_utc)) {
        strftime(s_media.ephem_date, sizeof(s_media.ephem_date), "%Y-%m-%d", &tm_utc);
    }
}

static bool load_sat_catalog(void)
{
    load_ephemeris_date();
    const uint32_t embedded_count = sat_embedded_count();
    if (ensure_sat_storage() && load_sat_file(SAT_FILE)) {
        const size_t file_count = ham_sat_catalog_count();
        if (embedded_count == 0 || file_count * 100U >= (size_t)embedded_count * 80U) {
            copy_text(s_media.ephem_message, sizeof(s_media.ephem_message), "每日星历文件已加载");
            ESP_LOGI(TAG, "satellite catalog loaded from NAND: %u objects",
                     (unsigned)file_count);
            return true;
        }
        ESP_LOGW(TAG, "NAND catalog incomplete (%u < %u); refetching after NTP",
                 (unsigned)file_count, (unsigned)embedded_count);
        free(s_media.catalog_memory);
        s_media.catalog_memory = NULL;
        s_media.catalog_size = 0;
        s_media.catalog_from_file = false;
        s_media.ephem_last_day = 0;
        s_media.ephem_date[0] = '\0';
    }
    const size_t embedded_size = (size_t)(satellites_bin_end - satellites_bin_start);
    if (ham_sat_catalog_bind(satellites_bin_start, embedded_size)) {
        copy_text(s_media.ephem_message, sizeof(s_media.ephem_message), "使用固件内置星历，等待每日更新");
        ESP_LOGI(TAG, "satellite catalog loaded from firmware: %u objects",
                 (unsigned)ham_sat_catalog_count());
        return true;
    }
    copy_text(s_media.ephem_message, sizeof(s_media.ephem_message), "卫星星历不可用");
    return false;
}

static bool sat_csv_field(const char *line, int wanted, char *out, size_t capacity)
{
    if (!line || !out || capacity == 0) return false;
    int field = 0;
    const char *p = line;
    while (*p) {
        const bool quoted = *p == '"';
        if (quoted) p++;
        size_t used = 0;
        while (*p) {
            if (quoted && *p == '"') {
                if (p[1] == '"') {
                    if (field == wanted && used + 1 < capacity) out[used++] = '"';
                    p += 2;
                    continue;
                }
                p++;
                break;
            }
            if (!quoted && (*p == ',' || *p == '\r' || *p == '\n')) break;
            if (field == wanted && used + 1 < capacity) out[used++] = *p;
            p++;
        }
        if (field == wanted) {
            out[used] = '\0';
            return true;
        }
        if (*p == ',') {
            p++;
            field++;
        } else {
            break;
        }
    }
    return false;
}

static int64_t sat_epoch_to_unix(const char *iso)
{
    int year = 0, mon = 0, day = 0, hour = 0, minute = 0;
    double second = 0.0;
    if (sscanf(iso, "%d-%d-%dT%d:%d:%lf", &year, &mon, &day, &hour, &minute, &second) != 6)
        return 0;
    int y = year - (mon <= 2 ? 1 : 0);
    const int era = (y >= 0 ? y : y - 399) / 400;
    const int yoe = y - era * 400;
    const int doy = (153 * (mon + (mon > 2 ? -3 : 9)) + 2) / 5 + day - 1;
    const int doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    const int64_t days = (int64_t)era * 146097 + doe - 719468;
    return days * 86400 + hour * 3600 + minute * 60 + (int64_t)second;
}

static bool sat_csv_to_gp(const char *line, ham_sat_gp_t *gp)
{
    char name[64], epoch[40], motion[32], ecc[32], incl[32], raan[32], argp[32], mean[32], norad[20];
    if (!sat_csv_field(line, 0, name, sizeof(name)) ||
            !sat_csv_field(line, 11, norad, sizeof(norad)) ||
            !sat_csv_field(line, 2, epoch, sizeof(epoch)) ||
            !sat_csv_field(line, 3, motion, sizeof(motion)) ||
            !sat_csv_field(line, 4, ecc, sizeof(ecc)) ||
            !sat_csv_field(line, 5, incl, sizeof(incl)) ||
            !sat_csv_field(line, 6, raan, sizeof(raan)) ||
            !sat_csv_field(line, 7, argp, sizeof(argp)) ||
            !sat_csv_field(line, 8, mean, sizeof(mean))) return false;
    memset(gp, 0, sizeof(*gp));
    gp->norad = (uint32_t)strtoul(norad, NULL, 10);
    gp->epoch_unix = sat_epoch_to_unix(epoch);
    gp->mean_motion = (float)strtod(motion, NULL);
    gp->eccentricity = (float)strtod(ecc, NULL);
    gp->inclination_deg = (float)strtod(incl, NULL);
    gp->raan_deg = (float)strtod(raan, NULL);
    gp->arg_perigee_deg = (float)strtod(argp, NULL);
    gp->mean_anomaly_deg = (float)strtod(mean, NULL);
    copy_text(gp->name, sizeof(gp->name), name);
    return gp->norad > 0 && gp->epoch_unix > 0 && gp->mean_motion > 0.0f &&
           gp->eccentricity >= 0.0f && gp->eccentricity < 0.95f &&
           isfinite(gp->inclination_deg) && isfinite(gp->raan_deg);
}

static bool ephemeris_download_file(void)
{
    if (!ensure_sat_storage()) {
        copy_text(s_media.ephem_message, sizeof(s_media.ephem_message), "NAND 不可用，无法保存星历");
        return false;
    }
    FILE *output = fopen(SAT_TMP, "wb");
    if (!output) return false;
    uint8_t header[SAT_HEADER_SIZE] = {0};
    bool ok = fwrite(header, 1, sizeof(header), output) == sizeof(header);
    esp_http_client_config_t config = {
        .url = CELESTRAK_ACTIVE_CSV,
        .method = HTTP_METHOD_GET,
        .timeout_ms = 45000,
        .buffer_size = 1024,
        .buffer_size_tx = 512,
        .crt_bundle_attach = esp_crt_bundle_attach,
    };
    esp_http_client_handle_t client = esp_http_client_init(&config);
    if (!client) {
        fclose(output);
        return false;
    }
    uint32_t count = 0;
    const uint32_t minimum_count =
        sat_embedded_count() > 0 ? (sat_embedded_count() * 8u + 9u) / 10u : 1u;
    size_t line_len = 0;
    if (ok && esp_http_client_open(client, 0) == ESP_OK &&
            esp_http_client_fetch_headers(client) >= 0 &&
            esp_http_client_get_status_code(client) == 200) {
        uint8_t chunk[512];
        int n;
        while (ok) {
            n = esp_http_client_read(client, (char *)chunk, sizeof(chunk));
            if (n < 0) {
                ok = false;
                break;
            }
            if (n == 0) break;
            for (int i = 0; i < n && ok; ++i) {
                const char ch = (char)chunk[i];
                if (ch == '\n' || ch == '\r') {
                    if (line_len > 0) {
                        s_media.ephem_line[line_len] = '\0';
                        line_len = 0;
                        ham_sat_gp_t gp;
                        if (sat_csv_to_gp(s_media.ephem_line, &gp) &&
                                sat_embedded_contains(gp.norad)) {
                            uint8_t record[SAT_RECORD_SIZE];
                            ham_sat_catalog_encode_record(&gp, record);
                            ok = fwrite(record, 1, sizeof(record), output) == sizeof(record);
                            count++;
                        }
                    }
                } else if (line_len + 1 < sizeof(s_media.ephem_line)) {
                    s_media.ephem_line[line_len++] = ch;
                } else {
                    line_len = 0;
                }
            }
            if (count > 0 && (count % 10) == 0) {
                lock_media();
                snprintf(s_media.ephem_message, sizeof(s_media.ephem_message),
                         "正在更新业余卫星星历：%u 颗…", (unsigned)count);
                unlock_media();
            }
        }
        if (ok && line_len > 0) {
            s_media.ephem_line[line_len] = '\0';
            ham_sat_gp_t gp;
            if (sat_csv_to_gp(s_media.ephem_line, &gp) &&
                    sat_embedded_contains(gp.norad)) {
                uint8_t record[SAT_RECORD_SIZE];
                ham_sat_catalog_encode_record(&gp, record);
                ok = fwrite(record, 1, sizeof(record), output) == sizeof(record);
                count++;
            }
        }
        if (ok && !esp_http_client_is_complete_data_received(client)) ok = false;
    } else {
        ok = false;
    }
    esp_http_client_close(client);
    esp_http_client_cleanup(client);
    if (ok && count >= minimum_count) {
        ham_sat_catalog_encode_header(header, count);
        ok = fseek(output, 0, SEEK_SET) == 0 &&
             fwrite(header, 1, sizeof(header), output) == sizeof(header) &&
             fflush(output) == 0;
    } else {
        ok = false;
    }
    fclose(output);
    if (!ok) {
        remove(SAT_TMP);
        return false;
    }
    remove(SAT_FILE);
    if (rename(SAT_TMP, SAT_FILE) != 0) {
        remove(SAT_TMP);
        return false;
    }
    (void)mosaico_nand_storage_reclaim();
    return load_sat_file(SAT_FILE);
}

static void ephemeris_refresh_now(void)
{
    lock_media();
    if (s_media.ephem_refreshing) {
        unlock_media();
        return;
    }
    s_media.ephem_refreshing = true;
    copy_text(s_media.ephem_message, sizeof(s_media.ephem_message), "正在更新业余卫星星历…");
    unlock_media();
    const bool ok = ephemeris_download_file();
    const int64_t day = (int64_t)(time(NULL) / 86400);
    if (ok) {
        nvs_handle_t nvs;
        if (nvs_open("ephem", NVS_READWRITE, &nvs) == ESP_OK) {
            (void)nvs_set_u32(nvs, "ver", SAT_CATALOG_VERSION);
            (void)nvs_set_i64(nvs, "day", day);
            (void)nvs_commit(nvs);
            nvs_close(nvs);
        }
        lock_media();
        s_media.ephem_last_day = (int)day;
        const time_t t = (time_t)(day * 86400);
        struct tm tm_utc;
        if (gmtime_r(&t, &tm_utc))
            strftime(s_media.ephem_date, sizeof(s_media.ephem_date), "%Y-%m-%d", &tm_utc);
        snprintf(s_media.ephem_message, sizeof(s_media.ephem_message),
                 "星历已更新：%u 颗", (unsigned)ham_sat_catalog_count());
        s_media.ephem_refreshing = false;
        unlock_media();
        ESP_LOGI(TAG, "daily catalog updated: %u satellites", (unsigned)ham_sat_catalog_count());
    } else {
        lock_media();
        copy_text(s_media.ephem_message, sizeof(s_media.ephem_message),
                  "星历更新失败，继续使用最近快照");
        /* Avoid re-running the large download every worker tick while the
         * upstream is unreachable. The explicit refresh action still forces it. */
        s_media.ephem_last_day = (int)(time(NULL) / 86400);
        s_media.ephem_refreshing = false;
        unlock_media();
        ESP_LOGW(TAG, "daily catalog update failed; keeping previous snapshot");
    }
}

static void sat_events_store(void)
{
    sstv_event_cache_t cache = {
        .magic = SSTV_EVENT_CACHE_MAGIC,
        .version = SSTV_EVENT_CACHE_VERSION,
    };
    lock_media();
    cache.count = (uint32_t)s_media.sstv_event_count;
    if (cache.count > HAM_SAT_EVENT_MAX) cache.count = HAM_SAT_EVENT_MAX;
    memcpy(cache.events, s_media.sstv_events,
           cache.count * sizeof(cache.events[0]));
    unlock_media();
    nvs_handle_t nvs;
    if (nvs_open("ham", NVS_READWRITE, &nvs) == ESP_OK) {
        (void)nvs_set_blob(nvs, "sstv_events", &cache, sizeof(cache));
        (void)nvs_commit(nvs);
        nvs_close(nvs);
    }
}

static void sat_events_load(void)
{
    sstv_event_cache_t cache;
    size_t length = sizeof(cache);
    nvs_handle_t nvs;
    if (nvs_open("ham", NVS_READONLY, &nvs) != ESP_OK) return;
    const esp_err_t err = nvs_get_blob(nvs, "sstv_events", &cache, &length);
    nvs_close(nvs);
    if (err != ESP_OK || length != sizeof(cache) ||
            cache.magic != SSTV_EVENT_CACHE_MAGIC ||
            cache.version != SSTV_EVENT_CACHE_VERSION ||
            cache.count > HAM_SAT_EVENT_MAX) return;
    const int64_t now = (int64_t)time(NULL);
    size_t kept = 0;
    for (uint32_t i = 0; i < cache.count; ++i) {
        if (cache.events[i].end_unix > now) {
            s_media.sstv_events[kept++] = cache.events[i];
        }
    }
    lock_media();
    s_media.sstv_event_count = kept;
    s_media.sstv_events_updated_us = 0;
    s_media.sstv_events_requested_us = 0;
    s_media.sstv_events_refreshing = false;
    s_media.sstv_events_attempted = false;
    unlock_media();
}

static bool sat_events_fetch_once(const char *url, const char *common_name,
                                  char *body, size_t *used)
{
    esp_http_client_config_t config = {
        .url = url,
        .method = HTTP_METHOD_GET,
        .timeout_ms = 15000,
        .buffer_size = 1024,
        .buffer_size_tx = 512,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .common_name = common_name,
        .addr_type = HTTP_ADDR_TYPE_INET,
    };
    esp_http_client_handle_t client = esp_http_client_init(&config);
    if (!client) return false;
    bool ok = esp_http_client_open(client, 0) == ESP_OK &&
              esp_http_client_fetch_headers(client) >= 0 &&
              esp_http_client_get_status_code(client) == 200;
    size_t offset = 0;
    while (ok && offset + 1 < SSTV_EVENT_RESPONSE_MAX) {
        const int n = esp_http_client_read(client, body + offset,
                                           SSTV_EVENT_RESPONSE_MAX - 1 - offset);
        if (n < 0) {
            ok = false;
        } else if (n == 0) {
            break;
        } else {
            offset += (size_t)n;
        }
    }
    if (ok && !esp_http_client_is_complete_data_received(client)) ok = false;
    esp_http_client_close(client);
    esp_http_client_cleanup(client);
    if (ok) *used = offset;
    return ok;
}

static bool sat_events_fetch_feed(char *body, size_t *used)
{
    if (sat_events_fetch_once(SSTV_EVENT_FEED_UK, NULL, body, used)) return true;
    ESP_LOGW(TAG, "AMSAT-UK feed failed; retrying ARISS feed");
    if (sat_events_fetch_once(SSTV_EVENT_FEED_ARISS, NULL, body, used))
        return true;
    ESP_LOGW(TAG, "ARISS hostname feed failed; retrying pinned server IP");
    return sat_events_fetch_once(SSTV_EVENT_FEED_ARISS_IP, SSTV_EVENT_HOST,
                                 body, used);
}

static void sat_events_refresh_now(void)
{
    lock_media();
    if (s_media.sstv_events_refreshing) {
        unlock_media();
        return;
    }
    s_media.sstv_events_refreshing = true;
    s_media.sstv_events_requested_us = esp_timer_get_time();
    unlock_media();
    ESP_LOGI(TAG, "SSTV event schedule refresh starting");

    char *body = heap_caps_malloc(SSTV_EVENT_RESPONSE_MAX,
                                  MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!body) body = malloc(SSTV_EVENT_RESPONSE_MAX);
    size_t used = 0;
    const bool ok = body && sat_events_fetch_feed(body, &used);

    ham_sat_event_t parsed[HAM_SAT_EVENT_MAX];
    size_t parsed_count = 0;
    if (ok) {
        body[used] = '\0';
        parsed_count = ham_sat_events_parse_ariss_rss(body, used, parsed,
                                                      HAM_SAT_EVENT_MAX);
    }
    free(body);

    const int64_t now = (int64_t)time(NULL);
    size_t kept = 0;
    ham_sat_event_t filtered[HAM_SAT_EVENT_MAX];
    if (ok) {
        for (size_t i = 0; i < parsed_count && kept < HAM_SAT_EVENT_MAX; ++i) {
            if (parsed[i].end_unix <= now) continue;
            if (!ham_sat_catalog_find_norad(parsed[i].norad, NULL)) continue;
            filtered[kept++] = parsed[i];
        }
    }
    lock_media();
    if (ok) {
        s_media.sstv_event_count = kept;
        memcpy(s_media.sstv_events, filtered, kept * sizeof(filtered[0]));
        s_media.sstv_events_updated_us = esp_timer_get_time();
    }
    s_media.sstv_events_requested_us = esp_timer_get_time();
    s_media.sstv_events_refreshing = false;
    s_media.sstv_events_attempted = true;
    unlock_media();
    if (ok) {
        sat_events_store();
        ESP_LOGI(TAG, "SSTV event schedule refreshed: %u active/upcoming",
                 (unsigned)kept);
    } else {
        ESP_LOGW(TAG, "SSTV event schedule refresh failed; keeping cache");
    }
}

size_t app_media_sat_auto_tracked(uint32_t *ids, size_t max_ids)
{
    if (!ids || max_ids == 0) return 0;
    const int64_t now = (int64_t)time(NULL);
    size_t count = 0;
    lock_media();
    for (size_t i = 0; i < s_media.sstv_event_count && count < max_ids; ++i) {
        const ham_sat_event_t *event = &s_media.sstv_events[i];
        if (!ham_sat_event_active(event, now) ||
                !ham_sat_catalog_find_norad(event->norad, NULL)) continue;
        bool duplicate = false;
        for (size_t j = 0; j < count; ++j) {
            if (ids[j] == event->norad) {
                duplicate = true;
                break;
            }
        }
        if (!duplicate) ids[count++] = event->norad;
    }
    unlock_media();
    return count;
}

void app_media_sstv_schedule_get(app_media_sstv_schedule_t *out)
{
    if (!out) return;
    const int64_t now = (int64_t)time(NULL);
    lock_media();
    out->event_count = s_media.sstv_event_count;
    out->refreshing = s_media.sstv_events_refreshing;
    out->attempted = s_media.sstv_events_attempted;
    out->updated = s_media.sstv_events_updated_us != 0;
    out->auto_count = 0;
    for (size_t i = 0; i < s_media.sstv_event_count; ++i) {
        if (ham_sat_event_active(&s_media.sstv_events[i], now) &&
                ham_sat_catalog_find_norad(s_media.sstv_events[i].norad, NULL))
            out->auto_count++;
    }
    unlock_media();
}

size_t app_media_sat_count(void)
{
    lock_media();
    const size_t count = ham_sat_catalog_count();
    unlock_media();
    return count;
}

bool app_media_sat_at(size_t index, ham_sat_gp_t *out)
{
    lock_media();
    const bool ok = ham_sat_catalog_at(index, out);
    unlock_media();
    return ok;
}

bool app_media_sat_find(uint32_t norad, ham_sat_gp_t *out)
{
    lock_media();
    const bool ok = ham_sat_catalog_find_norad(norad, out);
    unlock_media();
    return ok;
}

size_t app_media_sat_search(const char *query, size_t offset, ham_sat_gp_t *out,
                            size_t max_results, size_t *total_matches)
{
    lock_media();
    const size_t count = ham_sat_catalog_search(query, offset, out, max_results, total_matches);
    unlock_media();
    return count;
}
