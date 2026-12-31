/* APRS-IS FMO V4 BEACON client and per-callsign reachability cache. */
#include <netdb.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#define APRS_IS_PORT 14580
#define APRS_IS_LINE_MAX 768
#define APRS_REACH_MAX 256
#define APRS_REACH_PATH "/nand/ham_toolbox/aprs_reach.bin"
#define APRS_REACH_TMP_PATH "/nand/ham_toolbox/aprs_reach.tmp"
#define APRS_REACH_MAGIC 0x41505231u
#define APRS_REACH_VERSION 3u
#define APRS_REACH_UPDATE_INTERVAL_SEC (2LL * 60LL * 60LL)
#define FMO_MAP_API_URL "https://map.srv.ink/v401/api/bootstrap"
#define FMO_MAP_REFRESH_SEC (30LL * 60LL)
#define FMO_MAP_RESPONSE_MAX (3u * 1024u * 1024u)

typedef struct {
    uint32_t magic;
    uint32_t version;
    uint32_t count;
    uint32_t reserved;
} aprs_reach_header_t;

typedef struct {
    char callsign[24];
    char rig[48];
    char antenna[48];
    int64_t updated_unix;
    int32_t lat_e6;
    int32_t lon_e6;
    uint8_t has_position;
    uint8_t fmo_symbol;
    uint8_t reserved[2];
} aprs_reach_entry_t;

static aprs_reach_entry_t *s_aprs_reach;
static size_t s_aprs_reach_count;
static bool s_aprs_reach_loaded;
static TaskHandle_t s_aprs_is_task_handle;
static SemaphoreHandle_t s_aprs_reach_write_lock;
static char *s_fmo_map_json;
static size_t s_fmo_map_length;
static time_t s_fmo_map_fetched_unix;
static time_t s_fmo_map_retry_unix;
static char s_fmo_map_pending_call[24];
static volatile bool s_fmo_map_requested;
static TaskHandle_t s_fmo_map_task_handle;
static char s_fmo_map_status[128] = "idle";

static const char *const s_aprs_is_hosts[] = {
    "china.aprs2.net",
    "asia.aprs2.net",
    "rotate.aprs2.net",
    "euro.aprs2.net",
    "noam.aprs2.net",
};

static bool aprs_nand_ready(void)
{
    if (mosaico_nand_storage_mount(NULL) != ESP_OK) return false;
    return mkdir("/nand/ham_toolbox", 0755) == 0 || errno == EEXIST;
}

static void aprs_normalize_callsign(const char *src, char *out, size_t capacity)
{
    if (!out || capacity == 0) return;
    out[0] = '\0';
    if (!src) return;
    while (*src == ' ' || *src == '\t') src++;
    size_t length = 0;
    while (*src && *src != '>' && *src != ',' &&
           *src != ' ' && *src != '\t' && length + 1 < capacity) {
        out[length++] = (char)toupper((unsigned char)*src++);
    }
    out[length] = '\0';
}

static bool aprs_callsign_equal_ci(const char *a, const char *b)
{
    if (!a || !b) return false;
    while (*a && *b) {
        if (toupper((unsigned char)*a) != toupper((unsigned char)*b)) return false;
        a++;
        b++;
    }
    return *a == '\0' && *b == '\0';
}

static const char *aprs_callsign_ssid(const char *callsign)
{
    if (!callsign) return NULL;
    const char *dash = strchr(callsign, '-');
    return dash && dash[1] ? dash + 1 : NULL;
}

static bool aprs_callsign_ssid_is(const char *callsign, const char *ssid)
{
    const char *value = aprs_callsign_ssid(callsign);
    return value && ssid && strcmp(value, ssid) == 0;
}

static bool aprs_callsign_base_equal(const char *a, const char *b)
{
    if (!a || !b) return false;
    const char *a_ssid = strchr(a, '-');
    const char *b_ssid = strchr(b, '-');
    const size_t a_len = a_ssid ? (size_t)(a_ssid - a) : strlen(a);
    const size_t b_len = b_ssid ? (size_t)(b_ssid - b) : strlen(b);
    if (a_len == 0 || a_len != b_len) return false;
    for (size_t i = 0; i < a_len; ++i) {
        if (toupper((unsigned char)a[i]) != toupper((unsigned char)b[i]))
            return false;
    }
    return true;
}

static unsigned aprs_reach_score(const aprs_reach_entry_t *entry)
{
    if (!entry) return 0;
    unsigned score = 0;
    if (entry->rig[0]) score += 4;
    if (entry->antenna[0]) score += 4;
    if (entry->has_position) score += 2;
    return score;
}

static bool aprs_reach_prefer(const aprs_reach_entry_t *candidate,
                              const aprs_reach_entry_t *current,
                              bool prefer_ssid16)
{
    if (!current) return true;
    if (prefer_ssid16) {
        const bool candidate_16 = aprs_callsign_ssid_is(candidate->callsign, "16");
        const bool current_16 = aprs_callsign_ssid_is(current->callsign, "16");
        if (candidate_16 != current_16) return candidate_16;
    }
    if (candidate->fmo_symbol != current->fmo_symbol)
        return candidate->fmo_symbol > current->fmo_symbol;
    if (candidate->updated_unix != current->updated_unix)
        return candidate->updated_unix > current->updated_unix;
    const unsigned candidate_score = aprs_reach_score(candidate);
    const unsigned current_score = aprs_reach_score(current);
    if (candidate_score != current_score)
        return candidate_score > current_score;
    return aprs_callsign_ssid(candidate->callsign) != NULL &&
           aprs_callsign_ssid(current->callsign) == NULL;
}

static const aprs_reach_entry_t *aprs_reach_find_locked(const char *callsign,
                                                        bool prefer_ssid16)
{
    if (!s_aprs_reach || !callsign || !callsign[0]) return NULL;
    char normalized[24] = {0};
    aprs_normalize_callsign(callsign, normalized, sizeof(normalized));
    if (!normalized[0]) return NULL;
    const bool wants_ssid = aprs_callsign_ssid(normalized) != NULL;
    if (prefer_ssid16) {
        for (size_t i = 0; i < s_aprs_reach_count; ++i) {
            if (aprs_callsign_base_equal(s_aprs_reach[i].callsign, normalized) &&
                    aprs_callsign_ssid_is(s_aprs_reach[i].callsign, "16")) {
                return &s_aprs_reach[i];
            }
        }
    }
    if (wants_ssid) {
        for (size_t i = 0; i < s_aprs_reach_count; ++i) {
            if (aprs_callsign_equal_ci(s_aprs_reach[i].callsign, normalized))
                return &s_aprs_reach[i];
        }
    }
    const aprs_reach_entry_t *best = NULL;
    for (size_t i = 0; i < s_aprs_reach_count; ++i) {
        const aprs_reach_entry_t *entry = &s_aprs_reach[i];
        if (!aprs_callsign_base_equal(entry->callsign, normalized)) continue;
        if (wants_ssid && aprs_callsign_ssid(entry->callsign)) continue;
        if (aprs_reach_prefer(entry, best, prefer_ssid16)) best = entry;
    }
    return best;
}

static void aprs_reach_apply_to_view_locked(ham_fmo_view_t *view, bool overwrite)
{
    if (!view || !view->speaking || !view->current_callsign[0]) return;
    const bool prefer_ssid16 =
        view->current_source == HAM_FMO_SOURCE_SOFTWARE;
    const aprs_reach_entry_t *entry =
        aprs_reach_find_locked(view->current_callsign, prefer_ssid16);
    if (!entry) return;
    if (entry->rig[0] && (overwrite || !view->device[0]))
        copy_text(view->device, sizeof(view->device), entry->rig);
    if (entry->antenna[0] && (overwrite || !view->antenna[0]))
        copy_text(view->antenna, sizeof(view->antenna), entry->antenna);
    if (entry->has_position) {
        const double lat = entry->lat_e6 / 1000000.0;
        const double lon = entry->lon_e6 / 1000000.0;
        if (lat >= -90.0 && lat <= 90.0 && lon >= -180.0 && lon <= 180.0) {
            view->current_lat = lat;
            view->current_lon = lon;
            view->current_gps = true;
        }
    }
}

static void aprs_reach_apply_locked(ham_fmo_view_t *view)
{
    aprs_reach_apply_to_view_locked(view, false);
}

static bool aprs_reach_write_file(const aprs_reach_entry_t *records, size_t count)
{
    if (!aprs_nand_ready()) return false;
    FILE *file = fopen(APRS_REACH_TMP_PATH, "wb");
    if (!file) return false;
    const aprs_reach_header_t header = {
        .magic = APRS_REACH_MAGIC,
        .version = APRS_REACH_VERSION,
        .count = (uint32_t)count,
        .reserved = 0,
    };
    bool ok = fwrite(&header, 1, sizeof(header), file) == sizeof(header);
    if (ok && count > 0)
        ok = fwrite(records, sizeof(records[0]), count, file) == count;
    if (fflush(file) != 0) ok = false;
    fclose(file);
    if (!ok) {
        remove(APRS_REACH_TMP_PATH);
        return false;
    }
    remove(APRS_REACH_PATH);
    if (rename(APRS_REACH_TMP_PATH, APRS_REACH_PATH) != 0) {
        remove(APRS_REACH_TMP_PATH);
        return false;
    }
    (void)mosaico_nand_storage_reclaim();
    return true;
}

static void aprs_reach_load(void)
{
    if (s_aprs_reach_loaded) return;
    s_aprs_reach = heap_caps_calloc(APRS_REACH_MAX, sizeof(*s_aprs_reach),
                                    MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    s_aprs_reach_count = 0;
    if (!s_aprs_reach) {
        ESP_LOGW(TAG, "APRS reachability cache allocation failed");
        s_aprs_reach_loaded = true;
        return;
    }
    if (aprs_nand_ready()) {
        FILE *file = fopen(APRS_REACH_PATH, "rb");
        if (file) {
            aprs_reach_header_t header = {0};
            if (fread(&header, 1, sizeof(header), file) == sizeof(header) &&
                    header.magic == APRS_REACH_MAGIC &&
                    (header.version == 2 ||
                     header.version == APRS_REACH_VERSION) &&
                    header.count <= APRS_REACH_MAX) {
                for (uint32_t i = 0; i < header.count; ++i) {
                    aprs_reach_entry_t entry = {0};
                    if (fread(&entry, 1, sizeof(entry), file) != sizeof(entry)) break;
                    entry.callsign[sizeof(entry.callsign) - 1] = '\0';
                    entry.rig[sizeof(entry.rig) - 1] = '\0';
                    entry.antenna[sizeof(entry.antenna) - 1] = '\0';
                    if (entry.has_position > 1) entry.has_position = 0;
                    if (header.version == 2) entry.fmo_symbol = 0;
                    if (entry.fmo_symbol > 1) entry.fmo_symbol = 0;
                    if (entry.has_position &&
                            (entry.lat_e6 < -90000000 || entry.lat_e6 > 90000000 ||
                             entry.lon_e6 < -180000000 || entry.lon_e6 > 180000000)) {
                        entry.has_position = 0;
                    }
                    if (!entry.callsign[0] ||
                            (!entry.rig[0] && !entry.antenna[0] && !entry.has_position)) {
                        continue;
                    }
                    size_t existing = s_aprs_reach_count;
                    for (size_t j = 0; j < s_aprs_reach_count; ++j) {
                        if (aprs_callsign_equal_ci(s_aprs_reach[j].callsign, entry.callsign)) {
                            existing = j;
                            break;
                        }
                    }
                    if (existing < s_aprs_reach_count) {
                        if (entry.updated_unix >= s_aprs_reach[existing].updated_unix)
                            s_aprs_reach[existing] = entry;
                    } else if (s_aprs_reach_count < APRS_REACH_MAX) {
                        s_aprs_reach[s_aprs_reach_count++] = entry;
                    }
                }
            }
            fclose(file);
        }
    }
    s_aprs_reach_loaded = true;
    ESP_LOGI(TAG, "APRS reachability cache loaded: %u entries",
             (unsigned)s_aprs_reach_count);
}

static void aprs_reach_update(const char *callsign, const char *rig,
                              const char *antenna, bool has_position,
                              double lat, double lon, bool fmo_symbol,
                              bool force)
{
    if (!s_aprs_reach || !callsign || !callsign[0]) return;
    if (has_position &&
            (lat < -90.0 || lat > 90.0 || lon < -180.0 || lon > 180.0)) {
        has_position = false;
    }
    if ((!rig || !rig[0]) && (!antenna || !antenna[0]) && !has_position) return;
    char normalized[24] = {0};
    aprs_normalize_callsign(callsign, normalized, sizeof(normalized));
    if (!normalized[0]) return;

    const int64_t now = (int64_t)time(NULL);
    const int32_t lat_e6 = has_position
                               ? (int32_t)llround(lat * 1000000.0) : 0;
    const int32_t lon_e6 = has_position
                               ? (int32_t)llround(lon * 1000000.0) : 0;
    bool changed = false;
    bool accepted = false;
    aprs_reach_entry_t *snapshot = NULL;
    size_t count = 0;
    lock_media();
    size_t index = s_aprs_reach_count;
    for (size_t i = 0; i < s_aprs_reach_count; ++i) {
        if (aprs_callsign_equal_ci(s_aprs_reach[i].callsign, normalized)) {
            index = i;
            break;
        }
    }
    if (index == s_aprs_reach_count) {
        if (s_aprs_reach_count >= APRS_REACH_MAX) {
            index = 0;
            for (size_t i = 1; i < s_aprs_reach_count; ++i) {
                if (s_aprs_reach[i].updated_unix <
                        s_aprs_reach[index].updated_unix) {
                    index = i;
                }
            }
        } else {
            index = s_aprs_reach_count++;
        }
        memset(&s_aprs_reach[index], 0, sizeof(s_aprs_reach[index]));
        copy_text(s_aprs_reach[index].callsign,
                  sizeof(s_aprs_reach[index].callsign), normalized);
        if (rig && rig[0])
            copy_text(s_aprs_reach[index].rig, sizeof(s_aprs_reach[index].rig), rig);
        if (antenna && antenna[0])
            copy_text(s_aprs_reach[index].antenna,
                      sizeof(s_aprs_reach[index].antenna), antenna);
        if (has_position) {
            s_aprs_reach[index].has_position = 1;
            s_aprs_reach[index].lat_e6 = lat_e6;
            s_aprs_reach[index].lon_e6 = lon_e6;
        }
        if (fmo_symbol) s_aprs_reach[index].fmo_symbol = 1;
        s_aprs_reach[index].updated_unix = now;
        changed = true;
        accepted = true;
    } else {
        aprs_reach_entry_t *entry = &s_aprs_reach[index];
        if (fmo_symbol && !entry->fmo_symbol) {
            entry->fmo_symbol = 1;
            changed = true;
            accepted = true;
        }
        if (force) {
            if (rig && rig[0] && strcmp(entry->rig, rig) != 0) {
                copy_text(entry->rig, sizeof(entry->rig), rig);
                changed = true;
            }
            if (antenna && antenna[0] && strcmp(entry->antenna, antenna) != 0) {
                copy_text(entry->antenna, sizeof(entry->antenna), antenna);
                changed = true;
            }
            if (has_position &&
                    (!entry->has_position || entry->lat_e6 != lat_e6 ||
                     entry->lon_e6 != lon_e6)) {
                entry->has_position = 1;
                entry->lat_e6 = lat_e6;
                entry->lon_e6 = lon_e6;
                changed = true;
            }
            entry->updated_unix = now;
            accepted = true;
        }
        if (!force && rig && rig[0] && !entry->rig[0]) {
            copy_text(entry->rig, sizeof(entry->rig), rig);
            changed = true;
            accepted = true;
        }
        if (!force && antenna && antenna[0] && !entry->antenna[0]) {
            copy_text(entry->antenna, sizeof(entry->antenna), antenna);
            changed = true;
            accepted = true;
        }
        if (!force && has_position && !entry->has_position) {
            entry->has_position = 1;
            entry->lat_e6 = lat_e6;
            entry->lon_e6 = lon_e6;
            changed = true;
            accepted = true;
        }
        if (!accepted &&
                now > entry->updated_unix + APRS_REACH_UPDATE_INTERVAL_SEC) {
            const bool rig_differs =
                rig && rig[0] && strcmp(entry->rig, rig) != 0;
            const bool antenna_differs =
                antenna && antenna[0] && strcmp(entry->antenna, antenna) != 0;
            const bool position_differs =
                has_position &&
                (!entry->has_position || entry->lat_e6 != lat_e6 ||
                 entry->lon_e6 != lon_e6);
            if (rig_differs) {
                copy_text(entry->rig, sizeof(entry->rig), rig);
                changed = true;
            }
            if (antenna_differs) {
                copy_text(entry->antenna, sizeof(entry->antenna), antenna);
                changed = true;
            }
            if (position_differs) {
                entry->has_position = 1;
                entry->lat_e6 = lat_e6;
                entry->lon_e6 = lon_e6;
                changed = true;
            }
            entry->updated_unix = now;
            accepted = true;
        }
    }
    if (accepted) aprs_reach_apply_to_view_locked(&s_media.fmo.view, true);
    if (changed) {
        count = s_aprs_reach_count;
        snapshot = heap_caps_malloc(count * sizeof(*snapshot),
                                    MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (snapshot) memcpy(snapshot, s_aprs_reach, count * sizeof(*snapshot));
    }
    unlock_media();
    if (snapshot) {
        if (s_aprs_reach_write_lock)
            xSemaphoreTake(s_aprs_reach_write_lock, portMAX_DELAY);
        (void)aprs_reach_write_file(snapshot, count);
        if (s_aprs_reach_write_lock)
            xSemaphoreGive(s_aprs_reach_write_lock);
        heap_caps_free(snapshot);
    }
    if (changed) {
        if (has_position) {
            ESP_LOGI(TAG, "APRS BEACON %s: RIG=%s ANT/QTH=%s POS=%.5f,%.5f",
                     normalized, rig ? rig : "", antenna ? antenna : "", lat, lon);
        } else {
            ESP_LOGI(TAG, "APRS BEACON %s: RIG=%s ANT/QTH=%s", normalized,
                     rig ? rig : "", antenna ? antenna : "");
        }
    }
}

static bool aprs_send_all(int fd, const char *data, size_t length)
{
    size_t sent = 0;
    while (sent < length) {
        const int result = send(fd, data + sent, length - sent, 0);
        if (result <= 0) return false;
        sent += (size_t)result;
    }
    return true;
}

static int aprs_is_connect(char *host_out, size_t host_capacity)
{
    struct addrinfo hints = {0};
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    char port[8];
    snprintf(port, sizeof(port), "%d", APRS_IS_PORT);
    for (size_t i = 0; i < sizeof(s_aprs_is_hosts) / sizeof(s_aprs_is_hosts[0]); ++i) {
        struct addrinfo *results = NULL;
        if (getaddrinfo(s_aprs_is_hosts[i], port, &hints, &results) != 0) continue;
        for (struct addrinfo *addr = results; addr; addr = addr->ai_next) {
            const int fd = socket(addr->ai_family, addr->ai_socktype, addr->ai_protocol);
            if (fd < 0) continue;
            if (connect(fd, addr->ai_addr, addr->ai_addrlen) == 0) {
                freeaddrinfo(results);
                if (host_out && host_capacity)
                    copy_text(host_out, host_capacity, s_aprs_is_hosts[i]);
                return fd;
            }
            close(fd);
        }
        freeaddrinfo(results);
    }
    return -1;
}

static void aprs_handle_line(const char *line)
{
    if (!line || !line[0]) return;
    if (line[0] == '#') {
        if (strncmp(line, "# logresp", 9) == 0)
            ESP_LOGI(TAG, "APRS-IS %s", line);
        return;
    }
    char callsign[24] = {0};
    char rig[48] = {0};
    char antenna[48] = {0};
    bool has_position = false;
    double lat = 0.0, lon = 0.0;
    bool fmo_symbol = false;
    if (!ham_fmo_parse_aprs_beacon(line, callsign, sizeof(callsign),
                                   rig, sizeof(rig), antenna, sizeof(antenna),
                                   &has_position, &lat, &lon, &fmo_symbol))
        return;
    aprs_reach_update(callsign, rig, antenna, has_position, lat, lon,
                      fmo_symbol, false);
}

static void aprs_is_session(int fd, const char *owner)
{
    char line[APRS_IS_LINE_MAX];
    size_t used = 0;
    bool overflow = false;
    for (;;) {
        bool connected = false;
        char current_owner[24] = {0};
        lock_media();
        connected = s_media.network.connected;
        aprs_normalize_callsign(s_media.fmo.view.owner_callsign,
                                current_owner, sizeof(current_owner));
        unlock_media();
        if (!connected || strcmp(current_owner, owner) != 0) break;

        fd_set read_set;
        FD_ZERO(&read_set);
        FD_SET(fd, &read_set);
        struct timeval timeout = { .tv_sec = 10, .tv_usec = 0 };
        const int ready = select(fd + 1, &read_set, NULL, NULL, &timeout);
        if (ready < 0) break;
        if (ready == 0) {
            if (!aprs_send_all(fd, "# keepalive\r\n", 13)) break;
            continue;
        }
        char chunk[512];
        const int received = recv(fd, chunk, sizeof(chunk), 0);
        if (received <= 0) break;
        for (int i = 0; i < received; ++i) {
            const char ch = chunk[i];
            if (ch == '\n') {
                if (!overflow) {
                    while (used > 0 && line[used - 1] == '\r') used--;
                    line[used] = '\0';
                    aprs_handle_line(line);
                }
                used = 0;
                overflow = false;
            } else if (!overflow) {
                if (used + 1 < sizeof(line)) line[used++] = ch;
                else overflow = true;
            }
        }
    }
}

static void aprs_is_task(void *arg)
{
    (void)arg;
    for (;;) {
        char owner[24] = {0};
        bool connected = false;
        lock_media();
        connected = s_media.network.connected;
        aprs_normalize_callsign(s_media.fmo.view.owner_callsign, owner, sizeof(owner));
        unlock_media();
        if (!connected || !owner[0]) {
            vTaskDelay(pdMS_TO_TICKS(3000));
            continue;
        }
        char host[64] = {0};
        const int fd = aprs_is_connect(host, sizeof(host));
        if (fd < 0) {
            ESP_LOGW(TAG, "APRS-IS connect failed; retry in 30s");
            vTaskDelay(pdMS_TO_TICKS(30000));
            continue;
        }
        char login[192];
        snprintf(login, sizeof(login),
                 "user %s pass -1 vers MosaicoHAM 1.0 filter u/APFMO4\r\n", owner);
        if (aprs_send_all(fd, login, strlen(login))) {
            ESP_LOGI(TAG, "APRS-IS connected: %s", host);
            aprs_is_session(fd, owner);
        }
        close(fd);
        ESP_LOGW(TAG, "APRS-IS disconnected; retry in 10s");
        vTaskDelay(pdMS_TO_TICKS(10000));
    }
}

typedef struct {
    char callsign[24];
    char rig[48];
    char antenna[48];
    bool has_position;
    double lat;
    double lon;
    int64_t last_seen_ms;
    bool exact_match;
    bool fmo_symbol;
    bool valid;
} fmo_map_match_t;

static void fmo_map_status_snapshot(char *out, size_t capacity)
{
    if (!out || capacity == 0) return;
    lock_media();
    copy_text(out, capacity, s_fmo_map_status);
    unlock_media();
}

static void fmo_map_status_set(const char *text)
{
    lock_media();
    copy_text(s_fmo_map_status, sizeof(s_fmo_map_status), text ? text : "");
    unlock_media();
}

static const char *fmo_map_json_string(const cJSON *object, const char *key)
{
    if (!object || !key) return NULL;
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(object, key);
    return cJSON_IsString(item) && item->valuestring ? item->valuestring : NULL;
}

static const char *fmo_map_object_start(const char *json, const char *hit)
{
    if (!json || !hit || hit < json) return NULL;
    const char *limit = hit - json > 4096 ? hit - 4096 : json;
    for (const char *p = hit; p >= limit; --p) {
        if (strncmp(p, "{\"id\":", 6) == 0) return p;
        if (p == json) break;
    }
    return NULL;
}

static size_t fmo_map_object_length(const char *start, size_t available)
{
    if (!start || available == 0 || start[0] != '{') return 0;
    int depth = 0;
    bool in_string = false;
    bool escaped = false;
    for (size_t i = 0; i < available; ++i) {
        const char ch = start[i];
        if (in_string) {
            if (escaped) escaped = false;
            else if (ch == '\\') escaped = true;
            else if (ch == '"') in_string = false;
            continue;
        }
        if (ch == '"') {
            in_string = true;
        } else if (ch == '{') {
            depth++;
        } else if (ch == '}') {
            depth--;
            if (depth == 0) return i + 1;
        }
    }
    return 0;
}

static bool fmo_map_match_better(const fmo_map_match_t *candidate,
                                 const fmo_map_match_t *current)
{
    if (!current || !current->valid) return true;
    if (candidate->exact_match != current->exact_match)
        return candidate->exact_match;
    if (candidate->last_seen_ms != current->last_seen_ms)
        return candidate->last_seen_ms > current->last_seen_ms;
    const unsigned candidate_score =
        (candidate->rig[0] ? 4U : 0U) + (candidate->antenna[0] ? 4U : 0U) +
        (candidate->has_position ? 2U : 0U);
    const unsigned current_score =
        (current->rig[0] ? 4U : 0U) + (current->antenna[0] ? 4U : 0U) +
        (current->has_position ? 2U : 0U);
    return candidate_score > current_score;
}

static bool fmo_map_lookup_snapshot(const char *json, size_t length,
                                    const char *lookup, fmo_map_match_t *out)
{
    if (!json || !lookup || !out || length == 0) return false;
    char normalized[24] = {0};
    aprs_normalize_callsign(lookup, normalized, sizeof(normalized));
    if (!normalized[0]) return false;
    char base[24] = {0};
    copy_text(base, sizeof(base), normalized);
    char *dash = strchr(base, '-');
    if (dash) *dash = '\0';
    if (!base[0]) return false;
    char needle[48];
    snprintf(needle, sizeof(needle), "\"callsign\":\"%s\"", base);

    fmo_map_match_t best = {0};
    const char *cursor = json;
    const char *end_json = json + length;
    while (cursor < end_json) {
        const char *hit = strstr(cursor, needle);
        if (!hit || hit >= end_json) break;
        const char *object = fmo_map_object_start(json, hit);
        if (!object) {
            cursor = hit + strlen(needle);
            continue;
        }
        const size_t available = (size_t)(end_json - object);
        const size_t object_length = fmo_map_object_length(object, available);
        if (object_length == 0) {
            cursor = hit + strlen(needle);
            continue;
        }
        cJSON *root = cJSON_ParseWithLength(object, object_length);
        if (cJSON_IsObject(root)) {
            const char *id = fmo_map_json_string(root, "id");
            const char *callsign = fmo_map_json_string(root, "callsign");
            if (!id) id = callsign;
            if (id && callsign && aprs_callsign_base_equal(id, normalized)) {
                fmo_map_match_t candidate = {0};
                copy_text(candidate.callsign, sizeof(candidate.callsign),
                          id ? id : callsign);
                candidate.valid = true;
                candidate.exact_match = aprs_callsign_equal_ci(id, normalized);
                const cJSON *last_seen =
                    cJSON_GetObjectItemCaseSensitive(root, "lastSeen");
                if (cJSON_IsNumber(last_seen))
                    candidate.last_seen_ms = (int64_t)last_seen->valuedouble;

                const cJSON *client =
                    cJSON_GetObjectItemCaseSensitive(root, "client");
                const char *rig = fmo_map_json_string(client, "rig");
                const char *antenna = fmo_map_json_string(client, "antenna");
                const cJSON *server =
                    cJSON_GetObjectItemCaseSensitive(root, "server");
                const char *raw_aprs = fmo_map_json_string(server, "rawAprs");
                bool raw_position = false;
                bool raw_fmo_symbol = false;
                double raw_lat = 0.0, raw_lon = 0.0;
                if (raw_aprs) {
                    char aprs_call[24] = {0};
                    char aprs_rig[48] = {0};
                    char aprs_antenna[48] = {0};
                    if (ham_fmo_parse_aprs_beacon(raw_aprs, aprs_call,
                                                  sizeof(aprs_call), aprs_rig,
                                                  sizeof(aprs_rig), aprs_antenna,
                                                  sizeof(aprs_antenna),
                                                  &raw_position, &raw_lat,
                                                  &raw_lon, &raw_fmo_symbol)) {
                        if ((!rig || !rig[0]) && aprs_rig[0]) rig = aprs_rig;
                        if ((!antenna || !antenna[0]) && aprs_antenna[0])
                            antenna = aprs_antenna;
                    }
                }
                if (rig && rig[0])
                    copy_text(candidate.rig, sizeof(candidate.rig), rig);
                if (antenna && antenna[0])
                    copy_text(candidate.antenna, sizeof(candidate.antenna), antenna);

                const cJSON *lat_item =
                    cJSON_GetObjectItemCaseSensitive(root, "lat");
                const cJSON *lon_item =
                    cJSON_GetObjectItemCaseSensitive(root, "lng");
                if (!cJSON_IsNumber(lon_item))
                    lon_item = cJSON_GetObjectItemCaseSensitive(root, "lon");
                if (cJSON_IsNumber(lat_item) && cJSON_IsNumber(lon_item) &&
                        lat_item->valuedouble >= -90.0 &&
                        lat_item->valuedouble <= 90.0 &&
                        lon_item->valuedouble >= -180.0 &&
                        lon_item->valuedouble <= 180.0) {
                    candidate.lat = lat_item->valuedouble;
                    candidate.lon = lon_item->valuedouble;
                    candidate.has_position = true;
                } else if (raw_position) {
                    candidate.lat = raw_lat;
                    candidate.lon = raw_lon;
                    candidate.has_position = true;
                }
                /* All map.fmo.net.cn presences originate from FMO devices. */
                (void)raw_fmo_symbol;
                candidate.fmo_symbol = true;
                if (fmo_map_match_better(&candidate, &best)) best = candidate;
            }
        }
        cJSON_Delete(root);
        cursor = object + object_length;
    }
    if (!best.valid) return false;
    *out = best;
    return true;
}

static char *fmo_map_download(size_t *out_length)
{
    char *response = heap_caps_calloc(1, FMO_MAP_RESPONSE_MAX,
                                      MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!response) response = calloc(1, FMO_MAP_RESPONSE_MAX);
    if (!response) return NULL;
    http_body_t body = {
        .body = response,
        .capacity = FMO_MAP_RESPONSE_MAX,
        .length = 0,
        .overflow = false,
    };
    esp_http_client_config_t config = {
        .url = FMO_MAP_API_URL,
        .method = HTTP_METHOD_GET,
        .timeout_ms = 30000,
        .buffer_size = 1024,
        .buffer_size_tx = 512,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .event_handler = weather_http_event,
        .user_data = &body,
    };
    esp_http_client_handle_t client = esp_http_client_init(&config);
    if (!client) {
        free(response);
        return NULL;
    }
    const esp_err_t err = esp_http_client_perform(client);
    const int status = esp_http_client_get_status_code(client);
    esp_http_client_cleanup(client);
    if (err != ESP_OK || status != 200 || body.overflow || body.length < 128) {
        ESP_LOGW(TAG, "FMO map request failed: %s status=%d bytes=%u overflow=%d",
                 esp_err_to_name(err), status, (unsigned)body.length,
                 body.overflow ? 1 : 0);
        char map_status[128];
        snprintf(map_status, sizeof(map_status),
                 "failed err=%s http=%d bytes=%u overflow=%d",
                 esp_err_to_name(err), status, (unsigned)body.length,
                 body.overflow ? 1 : 0);
        fmo_map_status_set(map_status);
        free(response);
        return NULL;
    }
    char *shrunk = heap_caps_realloc(
        response, body.length + 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (shrunk) response = shrunk;
    if (out_length) *out_length = body.length;
    return response;
}

static void fmo_map_request_complete(const char *callsign)
{
    lock_media();
    if (callsign && strcmp(s_fmo_map_pending_call, callsign) == 0)
        s_fmo_map_requested = false;
    unlock_media();
}

static void fmo_map_task(void *arg)
{
    (void)arg;
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(1000));
        bool connected = false;
        bool requested = false;
        char lookup[24] = {0};
        lock_media();
        connected = s_media.network.connected;
        requested = s_fmo_map_requested;
        copy_text(lookup, sizeof(lookup), s_fmo_map_pending_call);
        unlock_media();
        if (!connected) continue;

        const time_t now = time(NULL);
        const bool refresh_for_call = requested && s_fmo_map_json &&
            now - s_fmo_map_fetched_unix >= FMO_MAP_REFRESH_SEC;
        if ((!s_fmo_map_json || refresh_for_call) &&
                now >= s_fmo_map_retry_unix) {
            fmo_map_status_set("fetching snapshot");
            size_t length = 0;
            char *snapshot = fmo_map_download(&length);
            if (!snapshot) {
                s_fmo_map_retry_unix = now + 60;
                continue;
            }
            free(s_fmo_map_json);
            s_fmo_map_json = snapshot;
            s_fmo_map_length = length;
            s_fmo_map_fetched_unix = now;
            char map_status[128];
            snprintf(map_status, sizeof(map_status), "loaded %u bytes",
                     (unsigned)length);
            fmo_map_status_set(map_status);
            ESP_LOGI(TAG, "FMO map snapshot loaded: %u bytes",
                     (unsigned)length);
        }
        if (!requested || !lookup[0] || !s_fmo_map_json) continue;

        fmo_map_match_t match = {0};
        if (fmo_map_lookup_snapshot(s_fmo_map_json, s_fmo_map_length,
                                    lookup, &match)) {
            ESP_LOGI(TAG, "FMO map match %s: %s RIG=%s ANT=%s",
                     lookup, match.callsign, match.rig, match.antenna);
            aprs_reach_update(match.callsign, match.rig, match.antenna,
                              match.has_position, match.lat, match.lon,
                              match.fmo_symbol, true);
            lock_media();
            if (s_media.fmo.view.speaking &&
                    aprs_callsign_base_equal(s_media.fmo.view.current_callsign,
                                             lookup)) {
                aprs_reach_apply_to_view_locked(&s_media.fmo.view, true);
            }
            unlock_media();
            char map_status[128];
            snprintf(map_status, sizeof(map_status),
                     "matched %.23s RIG=%.31s ANT=%.31s",
                     match.callsign, match.rig, match.antenna);
            fmo_map_status_set(map_status);
        } else {
            char map_status[128];
            snprintf(map_status, sizeof(map_status), "no presence for %s", lookup);
            fmo_map_status_set(map_status);
            ESP_LOGI(TAG, "FMO map has no presence for %s", lookup);
        }
        fmo_map_request_complete(lookup);
    }
}

static void aprs_map_request_current_locked(void)
{
    if (!s_media.fmo.view.speaking ||
            !s_media.fmo.view.current_callsign[0] ||
            s_media.fmo.view.current_source == HAM_FMO_SOURCE_SOFTWARE) return;
    copy_text(s_fmo_map_pending_call, sizeof(s_fmo_map_pending_call),
              s_media.fmo.view.current_callsign);
    s_fmo_map_requested = true;
}

static bool fmo_map_start(void)
{
    if (s_fmo_map_task_handle) return true;
    BaseType_t created = xTaskCreateWithCaps(
        fmo_map_task, "fmo_map", 8192, NULL, 2, &s_fmo_map_task_handle,
        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (created != pdPASS)
        created = xTaskCreate(fmo_map_task, "fmo_map", 6144, NULL, 2,
                              &s_fmo_map_task_handle);
    if (created != pdPASS) {
        ESP_LOGW(TAG, "FMO map task allocation failed");
        s_fmo_map_task_handle = NULL;
        return false;
    }
    return true;
}

static bool aprs_reach_start(void)
{
    if (s_aprs_is_task_handle) return true;
    aprs_reach_load();
    if (!s_aprs_reach) return false;
    if (!s_aprs_reach_write_lock)
        s_aprs_reach_write_lock = xSemaphoreCreateMutex();
    BaseType_t created = xTaskCreateWithCaps(
        aprs_is_task, "aprs_is", 8192, NULL, 2, &s_aprs_is_task_handle,
        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (created != pdPASS)
        created = xTaskCreate(aprs_is_task, "aprs_is", 6144, NULL, 2,
                              &s_aprs_is_task_handle);
    if (created != pdPASS) {
        ESP_LOGW(TAG, "APRS-IS task allocation failed");
        s_aprs_is_task_handle = NULL;
        return false;
    }
    return true;
}

