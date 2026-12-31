/* Included by app_media.c: FMO companion-compatible WebSocket monitor. */
#define FMO_CLIENT_EVENT 1
#define FMO_CLIENT_STATION 2
#define FMO_CLIENT_AUDIO 3
#define FMO_AUDIO_SAMPLE_RATE 8000
#define FMO_AUDIO_CHUNK_SAMPLES 160
#define FMO_AUDIO_RING_SAMPLES 16000
#define FMO_QSO_SCAN_PAGE_SIZE 20
#define FMO_LOCAL_LOG_PATH "/nand/ham_toolbox/fmo_qso.bin"
#define FMO_LOCAL_LOG_MAX 4096
#define FMO_LOCAL_LOG_RECORD_SIZE 48
#define FMO_SYNC_PAGE_LIMIT 500
#define FMO_AUTO_SYNC_SECONDS (3LL * 24LL * 60LL * 60LL)
#define FMO_PERIODIC_SYNC_US (120LL * 1000000LL)
#define FMO_COUNTS_PATH "/nand/ham_toolbox/fmo_qso_counts.csv"
#define FMO_COUNTS_TMP_PATH "/nand/ham_toolbox/fmo_qso_counts.tmp"
#define FMO_COUNTS_REFRESH_US (30LL * 60LL * 1000000LL)

typedef struct {
    char callsign[24];
    uint32_t count;
    int64_t last_timestamp;
} fmo_count_entry_t;

static ham_fmo_qso_log_t *s_fmo_local_logs;
static uint32_t s_fmo_local_log_count;
static bool s_fmo_logs_loaded;
static bool s_fmo_sync_active;
static bool s_fmo_sync_full;
static int s_fmo_sync_device;
static uint32_t s_fmo_sync_page;
static int64_t s_fmo_sync_cutoff;
static uint32_t s_fmo_sync_added;
static int64_t s_fmo_sync_last_reply_us;
static uint8_t s_fmo_auto_pending_mask;
static uint8_t s_fmo_full_pending_mask;
static uint8_t s_fmo_auto_done_mask;
static int64_t s_fmo_next_auto_sync_us[APP_MEDIA_FMO_MAX_HOSTS];
static ham_fmo_qso_log_t *s_fmo_append_pending;
static ham_fmo_qso_log_t *s_fmo_append_writing;
static size_t s_fmo_append_pending_count;
static SemaphoreHandle_t s_fmo_append_signal;
static TaskHandle_t s_fmo_store_task;
static ham_fmo_qso_log_t *s_fmo_log_snapshot;
static fmo_count_entry_t *s_fmo_count_table;
static size_t s_fmo_count_table_count;
static uint32_t s_fmo_counts_hash;
static bool s_fmo_counts_file_written;
static int64_t s_fmo_counts_next_us;

static void *fmo_client_tag(int device, int kind)
{
    return (void *)(uintptr_t)(((unsigned)device << 2) | (unsigned)kind);
}

static void fmo_put_le32(uint8_t *out, uint32_t value)
{
    out[0] = (uint8_t)value;
    out[1] = (uint8_t)(value >> 8);
    out[2] = (uint8_t)(value >> 16);
    out[3] = (uint8_t)(value >> 24);
}

static void fmo_put_le64(uint8_t *out, int64_t value)
{
    const uint64_t v = (uint64_t)value;
    for (int i = 0; i < 8; ++i) out[i] = (uint8_t)(v >> (i * 8));
}

static uint32_t fmo_get_le32(const uint8_t *data)
{
    return (uint32_t)data[0] | ((uint32_t)data[1] << 8) |
           ((uint32_t)data[2] << 16) | ((uint32_t)data[3] << 24);
}

static int64_t fmo_get_le64(const uint8_t *data)
{
    uint64_t value = 0;
    for (int i = 0; i < 8; ++i) value |= (uint64_t)data[i] << (i * 8);
    return (int64_t)value;
}

static bool fmo_local_storage_ready(void)
{
    if (mosaico_nand_storage_mount(NULL) != ESP_OK) return false;
    return mkdir("/nand/ham_toolbox", 0755) == 0 || errno == EEXIST;
}

static bool fmo_callsign_equal_ci(const char *a, const char *b)
{
    if (!a || !b) return false;
    while (*a && *b) {
        if (toupper((unsigned char)*a) != toupper((unsigned char)*b)) return false;
        a++;
        b++;
    }
    return *a == '\0' && *b == '\0';
}

static bool fmo_local_log_same(const ham_fmo_qso_log_t *a,
                               const ham_fmo_qso_log_t *b)
{
    if (!a || !b) return false;
    const int64_t day_a = a->timestamp >= 0 ? a->timestamp / 86400 : -1;
    const int64_t day_b = b->timestamp >= 0 ? b->timestamp / 86400 : -1;
    return day_a == day_b && fmo_callsign_equal_ci(a->callsign, b->callsign);
}

static bool fmo_local_log_exists_locked(const ham_fmo_qso_log_t *log)
{
    for (uint32_t i = 0; i < s_fmo_local_log_count; ++i) {
        if (fmo_local_log_same(&s_fmo_local_logs[i], log)) return true;
    }
    return false;
}

static void fmo_local_log_insert_locked(const ham_fmo_qso_log_t *log)
{
    if (!s_fmo_local_logs || !log || !log->callsign[0]) return;
    if (s_fmo_local_log_count >= FMO_LOCAL_LOG_MAX) {
        const ham_fmo_qso_log_t *oldest = &s_fmo_local_logs[FMO_LOCAL_LOG_MAX - 1];
        if (log->timestamp < oldest->timestamp) return;
        s_fmo_local_log_count = FMO_LOCAL_LOG_MAX - 1;
    }
    uint32_t pos = 0;
    while (pos < s_fmo_local_log_count &&
           (s_fmo_local_logs[pos].timestamp > log->timestamp ||
            (s_fmo_local_logs[pos].timestamp == log->timestamp &&
             (s_fmo_local_logs[pos].log_id > log->log_id ||
              (s_fmo_local_logs[pos].log_id == log->log_id &&
               strcmp(s_fmo_local_logs[pos].callsign, log->callsign) >= 0))))) {
        pos++;
    }
    if (pos < s_fmo_local_log_count) {
        memmove(&s_fmo_local_logs[pos + 1], &s_fmo_local_logs[pos],
                (s_fmo_local_log_count - pos) * sizeof(s_fmo_local_logs[0]));
    }
    s_fmo_local_logs[pos] = *log;
    s_fmo_local_log_count++;
}

static bool fmo_local_logs_append_file(const ham_fmo_qso_log_t *logs, size_t count)
{
    if (!logs || count == 0) return true;
    if (!fmo_local_storage_ready()) return false;
    FILE *file = fopen(FMO_LOCAL_LOG_PATH, "ab");
    if (!file) return false;
    bool ok = true;
    for (size_t i = 0; i < count && ok; ++i) {
        uint8_t record[FMO_LOCAL_LOG_RECORD_SIZE] = {0};
        fmo_put_le32(record, logs[i].log_id);
        fmo_put_le64(record + 4, logs[i].timestamp);
        copy_text((char *)record + 12, 24, logs[i].callsign);
        copy_text((char *)record + 36, 12, logs[i].grid);
        ok = fwrite(record, 1, sizeof(record), file) == sizeof(record);
    }
    if (fflush(file) != 0) ok = false;
    fclose(file);
    return ok;
}

static uint32_t fmo_local_count_callsign_locked(const char *call)
{
    char normalized[24] = {0};
    ham_fmo_normalize_callsign(call, normalized, sizeof(normalized));
    if (!normalized[0]) return 0;
    uint32_t count = 0;
    for (uint32_t i = 0; i < s_fmo_local_log_count; ++i) {
        if (fmo_callsign_equal_ci(s_fmo_local_logs[i].callsign, normalized)) count++;
    }
    return count;
}

static void fmo_local_render_page_locked(void)
{
    const uint32_t pages = (s_fmo_local_log_count + HAM_FMO_MAX_QSO_LOGS - 1U) /
                           HAM_FMO_MAX_QSO_LOGS;
    if (pages == 0) s_media.fmo.log_page = 0;
    else if (s_media.fmo.log_page >= pages) s_media.fmo.log_page = pages - 1U;
    s_media.fmo.qso_local_count = s_fmo_local_log_count;
    s_media.fmo.view.qso_log_valid = true;
    s_media.fmo.view.qso_log_count = 0;
    const uint32_t base = s_media.fmo.log_page * HAM_FMO_MAX_QSO_LOGS;
    for (uint32_t i = 0; i < HAM_FMO_MAX_QSO_LOGS && base + i < s_fmo_local_log_count; ++i) {
        s_media.fmo.view.qso_logs[i] = s_fmo_local_logs[base + i];
        s_media.fmo.view.qso_log_count++;
    }
}

static void fmo_refresh_known_call_count_locked(void)
{
    if (s_media.fmo.view.current_callsign[0]) {
        s_media.fmo.view.current_qso_count =
            fmo_local_count_callsign_locked(s_media.fmo.view.current_callsign);
        s_media.fmo.view.current_qso_count_known = true;
    }
    if (s_media.fmo.view.last_callsign[0]) {
        s_media.fmo.view.last_qso_count =
            fmo_local_count_callsign_locked(s_media.fmo.view.last_callsign);
        s_media.fmo.view.last_qso_count_known = true;
    }
}

static void fmo_refresh_known_call_count(void)
{
    lock_media();
    fmo_refresh_known_call_count_locked();
    unlock_media();
}

static void fmo_local_logs_load(void)
{
    if (s_fmo_logs_loaded) return;
    s_fmo_local_logs = heap_caps_calloc(FMO_LOCAL_LOG_MAX, sizeof(s_fmo_local_logs[0]),
                                        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!s_fmo_local_logs) s_fmo_local_logs = calloc(FMO_LOCAL_LOG_MAX, sizeof(s_fmo_local_logs[0]));
    s_fmo_local_log_count = 0;
    if (!s_fmo_local_logs) {
        s_fmo_logs_loaded = true;
        return;
    }
    if (fmo_local_storage_ready()) {
        FILE *file = fopen(FMO_LOCAL_LOG_PATH, "rb");
        if (file) {
            uint8_t record[FMO_LOCAL_LOG_RECORD_SIZE];
            while (s_fmo_local_log_count < FMO_LOCAL_LOG_MAX &&
                   fread(record, 1, sizeof(record), file) == sizeof(record)) {
                ham_fmo_qso_log_t log = {0};
                log.log_id = fmo_get_le32(record);
                log.timestamp = fmo_get_le64(record + 4);
                char raw_call[25] = {0};
                char raw_grid[13] = {0};
                memcpy(raw_call, record + 12, 24);
                memcpy(raw_grid, record + 36, 12);
                ham_fmo_normalize_callsign(raw_call, log.callsign, sizeof(log.callsign));
                copy_text(log.grid, sizeof(log.grid), raw_grid);
                if (!log.callsign[0] || fmo_local_log_exists_locked(&log)) continue;
                fmo_local_log_insert_locked(&log);
            }
            fclose(file);
        }
    }
    s_fmo_logs_loaded = true;
    lock_media();
    fmo_local_render_page_locked();
    snprintf(s_media.fmo.qso_sync_status, sizeof(s_media.fmo.qso_sync_status),
             "本地日志 %u 条 · 等待同步", (unsigned)s_fmo_local_log_count);
    unlock_media();
}

static int fmo_count_log_compare(const void *a, const void *b)
{
    const ham_fmo_qso_log_t *la = a;
    const ham_fmo_qso_log_t *lb = b;
    const char *pa = la->callsign;
    const char *pb = lb->callsign;
    while (*pa && *pb) {
        const int ca = toupper((unsigned char)*pa);
        const int cb = toupper((unsigned char)*pb);
        if (ca != cb) return ca - cb;
        pa++;
        pb++;
    }
    return toupper((unsigned char)*pa) - toupper((unsigned char)*pb);
}

static int fmo_count_entry_compare(const void *a, const void *b)
{
    const fmo_count_entry_t *ea = a;
    const fmo_count_entry_t *eb = b;
    if (ea->count != eb->count) return ea->count < eb->count ? 1 : -1;
    return strcmp(ea->callsign, eb->callsign);
}

static uint32_t fmo_counts_hash_compute(const fmo_count_entry_t *entries, size_t count)
{
    uint32_t hash = 2166136261u;
    for (size_t i = 0; i < count; ++i) {
        for (const char *p = entries[i].callsign; *p; ++p) {
            hash ^= (uint8_t)*p;
            hash *= 16777619u;
        }
        hash ^= entries[i].count;
        hash *= 16777619u;
        const uint64_t timestamp = (uint64_t)entries[i].last_timestamp;
        for (int byte = 0; byte < 8; ++byte) {
            hash ^= (uint8_t)(timestamp >> (byte * 8));
            hash *= 16777619u;
        }
    }
    return hash;
}

static bool fmo_counts_write_file(const fmo_count_entry_t *entries, size_t count)
{
    if (!fmo_local_storage_ready()) return false;
    FILE *file = fopen(FMO_COUNTS_TMP_PATH, "wb");
    if (!file) return false;
    bool ok = fputs("callsign,count,last_seen_utc\n", file) >= 0;
    for (size_t i = 0; i < count && ok; ++i) {
        char when[24] = "";
        const time_t timestamp = (time_t)entries[i].last_timestamp;
        struct tm tm_utc;
        if (timestamp > 0 && gmtime_r(&timestamp, &tm_utc)) {
            if (strftime(when, sizeof(when), "%Y-%m-%dT%H:%M:%SZ", &tm_utc) == 0)
                when[0] = '\0';
        }
        if (fprintf(file, "%s,%u,%s\n", entries[i].callsign,
                    (unsigned)entries[i].count, when) < 0) {
            ok = false;
        }
    }
    if (fflush(file) != 0) ok = false;
    fclose(file);
    if (!ok) {
        remove(FMO_COUNTS_TMP_PATH);
        return false;
    }
    remove(FMO_COUNTS_PATH);
    if (rename(FMO_COUNTS_TMP_PATH, FMO_COUNTS_PATH) != 0) {
        remove(FMO_COUNTS_TMP_PATH);
        return false;
    }
    return true;
}

static bool fmo_counts_refresh(void)
{
    if (!s_fmo_log_snapshot || !s_fmo_count_table) {
        return false;
    }
    size_t log_count = 0;
    lock_media();
    log_count = s_fmo_local_log_count;
    if (log_count > FMO_LOCAL_LOG_MAX) log_count = FMO_LOCAL_LOG_MAX;
    if (log_count > 0 && s_fmo_local_logs)
        memcpy(s_fmo_log_snapshot, s_fmo_local_logs,
               log_count * sizeof(s_fmo_log_snapshot[0]));
    unlock_media();

    s_fmo_count_table_count = 0;
    if (log_count > 0) {
        qsort(s_fmo_log_snapshot, log_count, sizeof(s_fmo_log_snapshot[0]),
              fmo_count_log_compare);
        size_t i = 0;
        while (i < log_count && s_fmo_count_table_count < FMO_LOCAL_LOG_MAX) {
            fmo_count_entry_t *entry =
                &s_fmo_count_table[s_fmo_count_table_count++];
            memset(entry, 0, sizeof(*entry));
            copy_text(entry->callsign, sizeof(entry->callsign),
                      s_fmo_log_snapshot[i].callsign);
            for (char *p = entry->callsign; *p; ++p)
                *p = (char)toupper((unsigned char)*p);
            entry->count = 1;
            entry->last_timestamp = s_fmo_log_snapshot[i].timestamp;
            size_t j = i + 1;
            while (j < log_count &&
                   fmo_callsign_equal_ci(s_fmo_log_snapshot[j].callsign,
                                         entry->callsign)) {
                entry->count++;
                if (s_fmo_log_snapshot[j].timestamp > entry->last_timestamp)
                    entry->last_timestamp = s_fmo_log_snapshot[j].timestamp;
                j++;
            }
            i = j;
        }
        qsort(s_fmo_count_table, s_fmo_count_table_count,
              sizeof(s_fmo_count_table[0]), fmo_count_entry_compare);
    }

    const uint32_t hash =
        fmo_counts_hash_compute(s_fmo_count_table, s_fmo_count_table_count);
    if (s_fmo_counts_file_written && hash == s_fmo_counts_hash) {
        return false;
    }
    bool wrote = false;
    if (fmo_counts_write_file(s_fmo_count_table, s_fmo_count_table_count)) {
        s_fmo_counts_hash = hash;
        s_fmo_counts_file_written = true;
        wrote = true;
        ESP_LOGI(TAG, "FMO QSO counts updated: %u callsigns",
                 (unsigned)s_fmo_count_table_count);
    } else {
        s_fmo_counts_file_written = false;
    }
    return wrote;
}

static void fmo_store_task(void *arg)
{
    (void)arg;
    for (;;) {
        const int64_t now_us = esp_timer_get_time();
        const int64_t remaining_us =
            s_fmo_counts_next_us > now_us ? s_fmo_counts_next_us - now_us : 0;
        const TickType_t wait = remaining_us > 0
                                    ? pdMS_TO_TICKS((uint32_t)(remaining_us / 1000))
                                    : 0;
        (void)xSemaphoreTake(s_fmo_append_signal, wait);
        bool wrote_any = false;
        for (;;) {
            ham_fmo_qso_log_t *writing = NULL;
            size_t writing_count = 0;
            lock_media();
            if (s_fmo_append_pending_count > 0 &&
                    s_fmo_append_pending && s_fmo_append_writing) {
                writing = s_fmo_append_pending;
                writing_count = s_fmo_append_pending_count;
                s_fmo_append_pending = s_fmo_append_writing;
                s_fmo_append_writing = writing;
                s_fmo_append_pending_count = 0;
            }
            unlock_media();
            if (!writing || writing_count == 0) break;
            if (!fmo_local_logs_append_file(writing, writing_count)) {
                ESP_LOGW(TAG, "FMO local log append failed (%u)",
                         (unsigned)writing_count);
            } else {
                wrote_any = true;
            }
        }
        bool wrote_counts = false;
        if (esp_timer_get_time() >= s_fmo_counts_next_us) {
            wrote_counts = fmo_counts_refresh();
            s_fmo_counts_next_us = esp_timer_get_time() + FMO_COUNTS_REFRESH_US;
        }
        if (wrote_any || wrote_counts) (void)mosaico_nand_storage_reclaim();
    }
}

static bool fmo_store_start(void)
{
    if (s_fmo_append_signal && s_fmo_store_task) return true;
    const size_t bytes = FMO_LOCAL_LOG_MAX * sizeof(ham_fmo_qso_log_t);
    s_fmo_append_pending = heap_caps_calloc(1, bytes,
                                            MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    s_fmo_append_writing = heap_caps_calloc(1, bytes,
                                            MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!s_fmo_append_pending || !s_fmo_append_writing) {
        if (s_fmo_append_pending) heap_caps_free(s_fmo_append_pending);
        if (s_fmo_append_writing) heap_caps_free(s_fmo_append_writing);
        s_fmo_append_pending = NULL;
        s_fmo_append_writing = NULL;
        ESP_LOGW(TAG, "FMO log store buffer allocation failed");
        return false;
    }
    s_fmo_log_snapshot = heap_caps_calloc(
        FMO_LOCAL_LOG_MAX, sizeof(*s_fmo_log_snapshot),
        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    s_fmo_count_table = heap_caps_calloc(
        FMO_LOCAL_LOG_MAX, sizeof(*s_fmo_count_table),
        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!s_fmo_log_snapshot || !s_fmo_count_table) {
        if (s_fmo_log_snapshot) heap_caps_free(s_fmo_log_snapshot);
        if (s_fmo_count_table) heap_caps_free(s_fmo_count_table);
        s_fmo_log_snapshot = NULL;
        s_fmo_count_table = NULL;
        ESP_LOGW(TAG, "FMO count table allocation failed");
    }
    s_fmo_counts_hash = 0;
    s_fmo_counts_file_written = false;
    s_fmo_counts_next_us = esp_timer_get_time() + FMO_COUNTS_REFRESH_US;
    s_fmo_append_pending_count = 0;
    s_fmo_append_signal = xSemaphoreCreateBinary();
    if (!s_fmo_append_signal ||
            xTaskCreate(fmo_store_task, "fmo_store", 8192, NULL, 3,
                        &s_fmo_store_task) != pdPASS) {
        if (s_fmo_append_signal) vSemaphoreDelete(s_fmo_append_signal);
        s_fmo_append_signal = NULL;
        heap_caps_free(s_fmo_append_pending);
        heap_caps_free(s_fmo_append_writing);
        s_fmo_append_pending = NULL;
        s_fmo_append_writing = NULL;
        if (s_fmo_log_snapshot) heap_caps_free(s_fmo_log_snapshot);
        if (s_fmo_count_table) heap_caps_free(s_fmo_count_table);
        s_fmo_log_snapshot = NULL;
        s_fmo_count_table = NULL;
        ESP_LOGW(TAG, "FMO log store task allocation failed");
        return false;
    }
    return true;
}

static void fmo_normalize_host(char *host)
{
    if (!host) return;
    char *start = host;
    while (*start == ' ' || *start == '\t') start++;
    if (start != host) memmove(host, start, strlen(start) + 1);
    const char *prefixes[] = {"http://", "https://", "ws://", "wss://"};
    for (size_t i = 0; i < sizeof(prefixes) / sizeof(prefixes[0]); ++i) {
        const size_t length = strlen(prefixes[i]);
        if (strncmp(host, prefixes[i], length) == 0) {
            memmove(host, host + length, strlen(host + length) + 1);
            break;
        }
    }
    char *slash = strchr(host, '/');
    if (slash) *slash = '\0';
    size_t length = strlen(host);
    while (length > 0 && (host[length - 1] == ' ' || host[length - 1] == '\t')) {
        host[--length] = '\0';
    }
    for (size_t i = 0; i < length; ++i) host[i] = (char)tolower((unsigned char)host[i]);
    if (length > 6 && strcmp(host + length - 6, ".local") == 0) {
        host[length - 6] = '\0';
    }
}

static void fmo_connection_authority(const char *stored, char *out, size_t capacity)
{
    if (!out || capacity == 0) return;
    out[0] = '\0';
    if (!stored || !stored[0]) return;
    if (strchr(stored, '.') || strchr(stored, ':') || strcmp(stored, "localhost") == 0) {
        copy_text(out, capacity, stored);
    } else {
        snprintf(out, capacity, "%s.local", stored);
    }
}

static void fmo_parse_host_list_locked(const char *input, char *normalized,
                                       size_t normalized_capacity)
{
    if (normalized && normalized_capacity) normalized[0] = '\0';
    memset(s_media.fmo.hosts, 0, sizeof(s_media.fmo.hosts));
    s_media.fmo.host_count = 0;
    s_media.fmo.primary_index = 0;
    s_media.fmo.primary_host[0] = '\0';
    const char *p = input ? input : "";
    while (*p) {
        while (*p == ',' || *p == ';' || *p == ' ' || *p == '\t' || *p == '\n') p++;
        if (!*p) break;
        char token[40] = {0};
        size_t length = 0;
        while (*p && *p != ',' && *p != ';' && *p != ' ' && *p != '\t' && *p != '\n') {
            if (length + 1 < sizeof(token)) token[length++] = *p;
            p++;
        }
        token[length] = '\0';
        fmo_normalize_host(token);
        if (!token[0]) continue;
        bool duplicate = false;
        for (int i = 0; i < s_media.fmo.host_count; ++i) {
            if (strcmp(s_media.fmo.hosts[i], token) == 0) duplicate = true;
        }
        if (duplicate || s_media.fmo.host_count >= APP_MEDIA_FMO_MAX_HOSTS) continue;
        const int index = s_media.fmo.host_count++;
        copy_text(s_media.fmo.hosts[index], sizeof(s_media.fmo.hosts[index]), token);
        if (normalized && normalized_capacity) {
            const size_t used = strlen(normalized);
            snprintf(normalized + used, normalized_capacity - used,
                     "%s%s", used ? "," : "", token);
        }
    }
    if (s_media.fmo.host_count > 0) {
        copy_text(s_media.fmo.primary_host, sizeof(s_media.fmo.primary_host),
                  s_media.fmo.hosts[0]);
    }
}

static void fmo_set_status(const char *text)
{
    lock_media();
    copy_text(s_media.fmo.status, sizeof(s_media.fmo.status), text);
    unlock_media();
}

static int fmo_send_text(int device, const char *request, int length)
{
    if (device < 0 || device >= APP_MEDIA_FMO_MAX_HOSTS || length < 0 ||
            !s_media.fmo_station_ws[device]) return -1;
    return esp_websocket_client_send_text(s_media.fmo_station_ws[device], request, length,
                                          pdMS_TO_TICKS(500));
}

static int fmo_send_current(int device)
{
    char request[128];
    const int length = ham_fmo_build_station_current(request, sizeof(request));
    return fmo_send_text(device, request, length);
}

static int fmo_send_user_info(int device)
{
    char request[128];
    const int length = ham_fmo_build_user_info(request, sizeof(request));
    return fmo_send_text(device, request, length);
}

static int fmo_send_station_list(int device)
{
    char request[160];
    const int length = ham_fmo_build_station_list(request, sizeof(request), 0,
                                                  HAM_FMO_MAX_REGULAR_STATIONS);
    return fmo_send_text(device, request, length);
}

static int fmo_send_pinned_list(int device)
{
    char request[160];
    const int length = ham_fmo_build_pinned_station_list(request, sizeof(request), 0,
                                                         HAM_FMO_MAX_STATIONS);
    return fmo_send_text(device, request, length);
}

static int fmo_send_active_list(int device)
{
    char request[160];
    const int length = ham_fmo_build_active_station_list(
        request, sizeof(request), 0, HAM_FMO_MAX_ACTIVE_STATIONS);
    return fmo_send_text(device, request, length);
}

static int fmo_send_set_station(int device, int uid)
{
    char request[160];
    const int length = ham_fmo_build_set_station(request, sizeof(request), uid);
    return fmo_send_text(device, request, length);
}

static int fmo_send_qso_page(int device, unsigned page, unsigned page_size)
{
    char request[160];
    const int length = ham_fmo_build_qso_page(request, sizeof(request), page, page_size);
    return fmo_send_text(device, request, length);
}

static int64_t fmo_json_int64(cJSON *obj, const char *name)
{
    cJSON *item = obj ? cJSON_GetObjectItem(obj, name) : NULL;
    if (cJSON_IsNumber(item)) return (int64_t)item->valuedouble;
    if (cJSON_IsString(item) && item->valuestring) return strtoll(item->valuestring, NULL, 10);
    return 0;
}

static void fmo_start_sync(int device, bool full);

static bool fmo_station_connected_for(int device)
{
    return device >= 0 && device < APP_MEDIA_FMO_MAX_HOSTS &&
           s_media.fmo_station_ws[device] && s_media.fmo_station_up[device];
}

static void fmo_start_next_sync(void)
{
    int device = -1;
    bool full = false;
    lock_media();
    if (!s_fmo_sync_active) {
        for (int i = 0; i < APP_MEDIA_FMO_MAX_HOSTS; ++i) {
            if (s_fmo_full_pending_mask & (1U << i)) {
                s_fmo_full_pending_mask &= (uint8_t)~(1U << i);
                device = i;
                full = true;
                break;
            }
        }
        if (device < 0) {
            for (int i = 0; i < APP_MEDIA_FMO_MAX_HOSTS; ++i) {
                if (s_fmo_auto_pending_mask & (1U << i)) {
                    s_fmo_auto_pending_mask &= (uint8_t)~(1U << i);
                    device = i;
                    break;
                }
            }
        }
    }
    unlock_media();
    if (device >= 0) fmo_start_sync(device, full);
}

static void fmo_queue_sync(int device, bool full)
{
    if (device < 0 || device >= APP_MEDIA_FMO_MAX_HOSTS) return;
    lock_media();
    if (!fmo_station_connected_for(device)) {
        if (full) {
            copy_text(s_media.fmo.qso_sync_status, sizeof(s_media.fmo.qso_sync_status),
                      "FMO 未连接，无法同步");
        }
        unlock_media();
        return;
    }
    if (full) {
        s_fmo_full_pending_mask |= (uint8_t)(1U << device);
        s_fmo_auto_pending_mask &= (uint8_t)~(1U << device);
    } else {
        s_fmo_auto_pending_mask |= (uint8_t)(1U << device);
    }
    unlock_media();
    fmo_start_next_sync();
}

static void fmo_start_sync(int device, bool full)
{
    bool send = false;
    lock_media();
    if (s_fmo_sync_active) {
        if (full) s_fmo_full_pending_mask |= (uint8_t)(1U << device);
        else s_fmo_auto_pending_mask |= (uint8_t)(1U << device);
        unlock_media();
        return;
    }
    if (!fmo_station_connected_for(device)) {
        unlock_media();
        fmo_start_next_sync();
        return;
    }
    const time_t now = time(NULL);
    if (!full && now <= 1700000000) {
        s_fmo_next_auto_sync_us[device] = esp_timer_get_time() + 10LL * 1000000LL;
        copy_text(s_media.fmo.qso_sync_status, sizeof(s_media.fmo.qso_sync_status),
                  "等待校时后自动同步近三天日志");
        unlock_media();
        return;
    }
    s_fmo_sync_active = true;
    s_fmo_sync_full = full;
    s_fmo_sync_device = device;
    s_fmo_sync_page = 0;
    s_fmo_sync_added = 0;
    s_fmo_sync_cutoff = full ? 0 : (int64_t)now - FMO_AUTO_SYNC_SECONDS;
    s_fmo_sync_last_reply_us = esp_timer_get_time();
    s_media.fmo.qso_log_loading = true;
    copy_text(s_media.fmo.qso_sync_status, sizeof(s_media.fmo.qso_sync_status),
              full ? "正在全量同步通联日志…" : "正在同步近三天通联日志…");
    unlock_media();
    send = fmo_send_qso_page(device, 0, FMO_QSO_SCAN_PAGE_SIZE) >= 0;
    if (!send) {
        lock_media();
        s_fmo_sync_active = false;
        s_fmo_sync_device = -1;
        s_media.fmo.qso_log_loading = false;
        copy_text(s_media.fmo.qso_sync_status, sizeof(s_media.fmo.qso_sync_status),
                  "同步请求发送失败");
        unlock_media();
        fmo_start_next_sync();
    }
}

static bool fmo_handle_sync_response(int device, const char *buf, uint32_t page,
                                     uint32_t page_size, uint32_t count,
                                     uint32_t reported_total)
{
    if (page_size != FMO_QSO_SCAN_PAGE_SIZE) return false;
    lock_media();
    const bool active = s_fmo_sync_active && s_fmo_sync_device == device;
    const uint32_t expected_page = s_fmo_sync_page;
    if (active) s_fmo_sync_last_reply_us = esp_timer_get_time();
    unlock_media();
    if (!active) return true;
    if (page != expected_page) return true;

    cJSON *root = cJSON_Parse(buf);
    cJSON *data = root ? cJSON_GetObjectItem(root, "data") : NULL;
    cJSON *list = data ? cJSON_GetObjectItem(data, "list") : NULL;
    ham_fmo_qso_log_t *candidates = heap_caps_calloc(
        FMO_QSO_SCAN_PAGE_SIZE, sizeof(*candidates),
        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!candidates)
        candidates = calloc(FMO_QSO_SCAN_PAGE_SIZE, sizeof(*candidates));
    if (!candidates) {
        cJSON_Delete(root);
        return false;
    }
    unsigned candidate_count = 0;
    if (cJSON_IsArray(list)) {
        cJSON *item = NULL;
        cJSON_ArrayForEach(item, list) {
            if (candidate_count >= FMO_QSO_SCAN_PAGE_SIZE || !cJSON_IsObject(item)) break;
            const char *call = NULL;
            cJSON *call_item = cJSON_GetObjectItem(item, "toCallsign");
            if (cJSON_IsString(call_item)) call = call_item->valuestring;
            if (!call) {
                call_item = cJSON_GetObjectItem(item, "callsign");
                if (cJSON_IsString(call_item)) call = call_item->valuestring;
            }
            char normalized[24] = {0};
            ham_fmo_normalize_callsign(call, normalized, sizeof(normalized));
            const int64_t timestamp = fmo_json_int64(item, "timestamp");
            if (!normalized[0] || timestamp <= 0) continue;
            ham_fmo_qso_log_t *log = &candidates[candidate_count++];
            memset(log, 0, sizeof(*log));
            log->log_id = (uint32_t)fmo_json_int64(item, "logId");
            log->timestamp = timestamp;
            copy_text(log->callsign, sizeof(log->callsign), normalized);
            cJSON *grid = cJSON_GetObjectItem(item, "grid");
            if (cJSON_IsString(grid)) copy_text(log->grid, sizeof(log->grid), grid->valuestring);
        }
    }
    cJSON_Delete(root);

    uint32_t added_count = 0;
    bool queue_ok = true;
    bool queued_any = false;
    bool send_next = false;
    bool start_next = false;
    uint32_t next_page = page + 1U;
    lock_media();
    if (!s_fmo_sync_active || s_fmo_sync_device != device || s_fmo_sync_page != page) {
        unlock_media();
        heap_caps_free(candidates);
        return true;
    }
    bool cutoff_hit = false;
    for (unsigned i = 0; i < candidate_count; ++i) {
        if (s_fmo_sync_cutoff > 0 && candidates[i].timestamp < s_fmo_sync_cutoff) {
            cutoff_hit = true;
            continue;
        }
        if (fmo_local_log_exists_locked(&candidates[i])) continue;
        fmo_local_log_insert_locked(&candidates[i]);
        if (s_fmo_append_pending &&
                s_fmo_append_pending_count < FMO_LOCAL_LOG_MAX) {
            s_fmo_append_pending[s_fmo_append_pending_count++] = candidates[i];
            queued_any = true;
        } else {
            queue_ok = false;
        }
        added_count++;
    }
    if (queued_any) (void)xSemaphoreGive(s_fmo_append_signal);
    if (!queue_ok) ESP_LOGW(TAG, "FMO local log queue failed");
    const bool write_ok = queue_ok;
    s_fmo_sync_added += added_count;
    s_media.fmo.qso_local_count = s_fmo_local_log_count;
    fmo_local_render_page_locked();
    fmo_refresh_known_call_count_locked();
    snprintf(s_media.fmo.qso_sync_status, sizeof(s_media.fmo.qso_sync_status),
             write_ok ? "同步中… 本地共 %u 条" : "同步写入失败 · 检查 NAND",
             (unsigned)s_fmo_local_log_count);
    const bool finished = cutoff_hit || count < page_size ||
                          (reported_total != UINT32_MAX &&
                           (page + 1U) * page_size >= reported_total) ||
                          page + 1U >= FMO_SYNC_PAGE_LIMIT ||
                          (!s_fmo_sync_full && added_count == 0 &&
                           (s_fmo_auto_done_mask & (1U << device)));
    if (finished) {
        const bool was_full = s_fmo_sync_full;
        if (!was_full) {
            s_fmo_auto_done_mask |= (uint8_t)(1U << device);
            s_fmo_next_auto_sync_us[device] = esp_timer_get_time() + FMO_PERIODIC_SYNC_US;
        }
        s_fmo_sync_active = false;
        s_fmo_sync_device = -1;
        snprintf(s_media.fmo.qso_sync_status, sizeof(s_media.fmo.qso_sync_status),
                 "%s完成 · 新增 %u 条 · 本地 %u 条",
                 was_full ? "全量同步" : "近三天同步",
                 (unsigned)s_fmo_sync_added, (unsigned)s_fmo_local_log_count);
        s_media.fmo.qso_log_loading =
            s_fmo_auto_pending_mask || s_fmo_full_pending_mask;
        start_next = s_media.fmo.qso_log_loading;
    } else {
        s_fmo_sync_page = next_page;
        send_next = true;
    }
    unlock_media();
    heap_caps_free(candidates);
    if (send_next) (void)fmo_send_qso_page(device, next_page, FMO_QSO_SCAN_PAGE_SIZE);
    if (start_next) fmo_start_next_sync();
    return true;
}

static void fmo_periodic_sync(void)
{
    bool start_next = false;
    const int64_t now_us = esp_timer_get_time();
    lock_media();
    if (s_fmo_sync_active) {
        if (now_us - s_fmo_sync_last_reply_us > 15000000LL) {
            const int timed_out = s_fmo_sync_device;
            s_fmo_sync_active = false;
            s_fmo_sync_device = -1;
            s_media.fmo.qso_log_loading = false;
            copy_text(s_media.fmo.qso_sync_status, sizeof(s_media.fmo.qso_sync_status),
                      "同步超时，点击“全量同步”重试");
            if (timed_out >= 0 && timed_out < APP_MEDIA_FMO_MAX_HOSTS)
                s_fmo_next_auto_sync_us[timed_out] = now_us + FMO_PERIODIC_SYNC_US;
            start_next = s_fmo_auto_pending_mask || s_fmo_full_pending_mask;
        }
    } else {
        for (int i = 0; i < APP_MEDIA_FMO_MAX_HOSTS; ++i) {
            if (fmo_station_connected_for(i) &&
                    now_us >= s_fmo_next_auto_sync_us[i]) {
                s_fmo_auto_pending_mask |= (uint8_t)(1U << i);
                s_fmo_next_auto_sync_us[i] = now_us + FMO_PERIODIC_SYNC_US;
                start_next = true;
            }
        }
    }
    unlock_media();
    if (start_next) fmo_start_next_sync();
}

static void fmo_handle_ws_data(int device, bool event_client,
                               esp_websocket_event_data_t *data)
{
    if (!data || !data->data_ptr || data->data_len <= 0 ||
            device < 0 || device >= APP_MEDIA_FMO_MAX_HOSTS) return;
    char *buf = event_client ? s_media.fmo_event_buf[device]
                             : s_media.fmo_station_buf[device];
    if (!buf) return;
    const size_t capacity = event_client ? 2048U : 4096U;
    size_t *used = event_client ? &s_media.fmo_event_len[device]
                                : &s_media.fmo_station_len[device];
    if (data->payload_offset == 0) *used = 0;
    if (*used + (size_t)data->data_len + 1 >= capacity) {
        *used = 0;
        return;
    }
    memcpy(buf + *used, data->data_ptr, (size_t)data->data_len);
    *used += (size_t)data->data_len;
    buf[*used] = '\0';
    const int total = data->payload_len > 0 ? data->payload_len : data->data_len;
    if (data->payload_offset + data->data_len < total) return;

    if (event_client && device != (int)s_media.fmo.primary_index) {
        *used = 0;
        return;
    }

    bool refresh_current = false;
    bool refresh_station_list = false;
    if (event_client) {
        lock_media();
        const uint32_t previous_seq = s_media.fmo.view.callsign_seq;
        const bool was_speaking = s_media.fmo.view.speaking;
        ham_fmo_parse_event(&s_media.fmo.view, buf);
        aprs_reach_apply_locked(&s_media.fmo.view);
        if (s_media.fmo.view.speaking &&
                (!was_speaking ||
                 s_media.fmo.view.callsign_seq != previous_seq)) {
            aprs_map_request_current_locked();
        }
        if (s_media.fmo.view.callsign_seq != previous_seq) {
            s_media.fmo.callsign_seen_ms = esp_timer_get_time() / 1000;
            fmo_refresh_known_call_count_locked();
        } else if (was_speaking && !s_media.fmo.view.speaking) {
            fmo_refresh_known_call_count_locked();
        }
        unlock_media();
    } else {
        const bool is_qso = strstr(buf, "\"type\":\"qso\"") != NULL ||
                            strstr(buf, "\"type\": \"qso\"") != NULL;
        if (is_qso) {
            uint32_t page = 0, page_size = 0, count = 0, reported_total = UINT32_MAX;
            if (ham_fmo_parse_qso_page_meta(buf, &page, &page_size, &count, &reported_total)) {
                (void)fmo_handle_sync_response(device, buf, page, page_size, count,
                                               reported_total);
            }
        } else if (device == (int)s_media.fmo.primary_index) {
            lock_media();
            const bool set_current = strstr(buf, "setCurrentResponse") != NULL;
            (void)ham_fmo_parse_station(&s_media.fmo.view, buf);
            if (set_current) {
                refresh_current = true;
                refresh_station_list = true;
            }
            unlock_media();
        }
    }
    *used = 0;
    if (refresh_current) (void)fmo_send_current(device);
    if (refresh_station_list) {
        (void)fmo_send_pinned_list(device);
        (void)fmo_send_station_list(device);
        (void)fmo_send_active_list(device);
    }
}

static void fmo_audio_ring_push_locked(int16_t sample)
{
    if (!s_media.fmo_audio_ring) return;
    if (s_media.fmo_audio_count >= FMO_AUDIO_RING_SAMPLES) {
        s_media.fmo_audio_tail = (s_media.fmo_audio_tail + 1U) % FMO_AUDIO_RING_SAMPLES;
        s_media.fmo_audio_count--;
    }
    s_media.fmo_audio_ring[s_media.fmo_audio_head] = sample;
    s_media.fmo_audio_head = (s_media.fmo_audio_head + 1U) % FMO_AUDIO_RING_SAMPLES;
    s_media.fmo_audio_count++;
}

static void fmo_audio_ws_event_handler(void *handler_args, esp_event_base_t base,
                                       int32_t event_id, void *event_data)
{
    (void)handler_args;
    (void)base;
    esp_websocket_event_data_t *data = event_data;
    if (event_id == WEBSOCKET_EVENT_CONNECTED) {
        lock_media();
        s_media.fmo.audio_connected = true;
        copy_text(s_media.fmo.audio_status, sizeof(s_media.fmo.audio_status),
                  "主设备语音通道已连接");
        unlock_media();
    } else if (event_id == WEBSOCKET_EVENT_DISCONNECTED) {
        lock_media();
        s_media.fmo.audio_connected = false;
        copy_text(s_media.fmo.audio_status, sizeof(s_media.fmo.audio_status),
                  "主设备语音通道重连中");
        unlock_media();
    } else if (event_id == WEBSOCKET_EVENT_DATA && data && data->data_ptr &&
               data->data_len > 0) {
        const uint8_t *p = (const uint8_t *)data->data_ptr;
        size_t length = (size_t)data->data_len;
        lock_media();
        if (s_media.fmo_audio_has_carry && length > 0) {
            const uint16_t bits = (uint16_t)s_media.fmo_audio_carry |
                                  ((uint16_t)p[0] << 8);
            fmo_audio_ring_push_locked((int16_t)bits);
            s_media.fmo_audio_has_carry = false;
            p++;
            length--;
        }
        while (length >= 2) {
            const uint16_t bits = (uint16_t)p[0] | ((uint16_t)p[1] << 8);
            fmo_audio_ring_push_locked((int16_t)bits);
            p += 2;
            length -= 2;
        }
        if (length == 1) {
            s_media.fmo_audio_carry = p[0];
            s_media.fmo_audio_has_carry = true;
        }
        s_media.fmo_audio_last_data_us = esp_timer_get_time();
        unlock_media();
    }
}

static void fmo_audio_task(void *arg)
{
    (void)arg;
    int16_t chunk[FMO_AUDIO_CHUNK_SAMPLES];
    bool fmo_opened = false;
    atomic_store(&s_media.fmo_audio_running, true);
    while (!atomic_load(&s_media.fmo_audio_stop)) {
        size_t samples = 0;
        lock_media();
        const bool muted = s_media.fmo.audio_muted;
        const bool blocked = s_media.radio.active ||
                             atomic_load(&s_media.cw_task_running) ||
                             atomic_load(&s_media.sstv_task_running);
        if (blocked) {
            s_media.fmo_audio_head = s_media.fmo_audio_tail = 0;
            s_media.fmo_audio_count = 0;
            fmo_opened = false;
        } else if (muted) {
            const size_t drop = s_media.fmo_audio_count < FMO_AUDIO_CHUNK_SAMPLES
                                    ? s_media.fmo_audio_count
                                    : FMO_AUDIO_CHUNK_SAMPLES;
            s_media.fmo_audio_tail = (s_media.fmo_audio_tail + drop) % FMO_AUDIO_RING_SAMPLES;
            s_media.fmo_audio_count -= drop;
            if (fmo_opened) {
                close_output_locked();
                fmo_opened = false;
            }
        } else if (s_media.fmo_audio_count > 0 && s_media.fmo_audio_ring) {
            samples = s_media.fmo_audio_count < FMO_AUDIO_CHUNK_SAMPLES
                          ? s_media.fmo_audio_count
                          : FMO_AUDIO_CHUNK_SAMPLES;
            for (size_t i = 0; i < samples; ++i) {
                chunk[i] = s_media.fmo_audio_ring[s_media.fmo_audio_tail];
                s_media.fmo_audio_tail = (s_media.fmo_audio_tail + 1U) % FMO_AUDIO_RING_SAMPLES;
            }
            s_media.fmo_audio_count -= samples;
        }
        const int64_t now_us = esp_timer_get_time();
        const bool recent = s_media.fmo_audio_last_data_us > 0 &&
                            now_us - s_media.fmo_audio_last_data_us < 250000LL;
        if (!blocked && !muted && !fmo_opened && (samples > 0 || recent)) {
            if (open_output_locked(FMO_AUDIO_SAMPLE_RATE, 16, 1)) {
                fmo_opened = true;
                copy_text(s_media.fmo.audio_status, sizeof(s_media.fmo.audio_status),
                          "正在播放主设备语音");
            }
        }
        if (fmo_opened && !blocked && !muted) {
            if (samples > 0) {
                (void)esp_codec_dev_write(s_media.speaker, chunk,
                                          samples * sizeof(chunk[0]));
            } else if (recent) {
                memset(chunk, 0, sizeof(chunk));
                (void)esp_codec_dev_write(s_media.speaker, chunk, sizeof(chunk));
            } else {
                close_output_locked();
                fmo_opened = false;
            }
        }
        unlock_media();
        vTaskDelay(pdMS_TO_TICKS(20));
    }
    lock_media();
    if (fmo_opened && !s_media.radio.active &&
            !atomic_load(&s_media.cw_task_running)) {
        close_output_locked();
    }
    unlock_media();
    atomic_store(&s_media.fmo_audio_running, false);
    s_media.fmo_audio_task = NULL;
    vTaskDelete(NULL);
}

static void fmo_stop_audio_client(void)
{
    if (s_media.fmo_audio_ws) {
        esp_websocket_client_stop(s_media.fmo_audio_ws);
        esp_websocket_client_destroy(s_media.fmo_audio_ws);
        s_media.fmo_audio_ws = NULL;
    }
    lock_media();
    s_media.fmo.audio_connected = false;
    s_media.fmo_audio_head = s_media.fmo_audio_tail = s_media.fmo_audio_count = 0;
    s_media.fmo_audio_has_carry = false;
    unlock_media();
}

static bool fmo_start_audio_client(void)
{
    char host[40] = {0};
    lock_media();
    if (s_media.fmo.host_count > 0 && s_media.fmo.primary_index < s_media.fmo.host_count) {
        copy_text(host, sizeof(host), s_media.fmo.hosts[s_media.fmo.primary_index]);
    }
    unlock_media();
    if (!host[0]) return false;
    char authority[80], uri[128];
    fmo_connection_authority(host, authority, sizeof(authority));
    snprintf(uri, sizeof(uri), "ws://%s/audio", authority);
    esp_websocket_client_config_t config = {
        .uri = uri,
        .reconnect_timeout_ms = 3000,
        .network_timeout_ms = 5000,
        .buffer_size = 1024,
    };
    esp_websocket_client_handle_t client = esp_websocket_client_init(&config);
    if (!client) return false;
    if (esp_websocket_register_events(client, WEBSOCKET_EVENT_ANY,
                                      fmo_audio_ws_event_handler, NULL) != ESP_OK ||
            esp_websocket_client_start(client) != ESP_OK) {
        esp_websocket_client_destroy(client);
        return false;
    }
    s_media.fmo_audio_ws = client;
    lock_media();
    copy_text(s_media.fmo.audio_status, sizeof(s_media.fmo.audio_status),
              "正在连接主设备语音…");
    unlock_media();
    return true;
}

static void fmo_ws_event_handler(void *handler_args, esp_event_base_t base,
                                 int32_t event_id, void *event_data)
{
    (void)base;
    const uintptr_t tag = (uintptr_t)handler_args;
    const int device = (int)(tag >> 2);
    const int kind = (int)(tag & 3U);
    const bool event_client = kind == FMO_CLIENT_EVENT;
    if (device < 0 || device >= APP_MEDIA_FMO_MAX_HOSTS) return;
    esp_websocket_event_data_t *data = event_data;
    if (event_id == WEBSOCKET_EVENT_CONNECTED) {
        lock_media();
        if (event_client) s_media.fmo_event_up[device] = true;
        else s_media.fmo_station_up[device] = true;
        const bool primary = device == (int)s_media.fmo.primary_index;
        if (primary) {
            s_media.fmo.event_connected = s_media.fmo_event_up[device];
            s_media.fmo.station_connected = s_media.fmo_station_up[device];
            copy_text(s_media.fmo.status, sizeof(s_media.fmo.status),
                      s_media.fmo.event_connected && s_media.fmo.station_connected
                          ? "主设备事件与站点通道已连接" : "主设备部分通道已连接…");
        }
        unlock_media();
        if (!event_client && device == (int)s_media.fmo.primary_index) {
            (void)fmo_send_user_info(device);
            (void)fmo_send_current(device);
            (void)fmo_send_pinned_list(device);
            (void)fmo_send_station_list(device);
            (void)fmo_send_active_list(device);
            fmo_refresh_known_call_count();
        }
        if (!event_client) fmo_queue_sync(device, false);
    } else if (event_id == WEBSOCKET_EVENT_DISCONNECTED) {
        lock_media();
        if (event_client) s_media.fmo_event_up[device] = false;
        else s_media.fmo_station_up[device] = false;
        const bool primary = device == (int)s_media.fmo.primary_index;
        if (primary) {
            if (event_client) s_media.fmo.event_connected = false;
            else s_media.fmo.station_connected = false;
            copy_text(s_media.fmo.status, sizeof(s_media.fmo.status),
                      "主设备连接断开，正在重连…");
        }
        if (!event_client && s_fmo_sync_active && s_fmo_sync_device == device) {
            s_fmo_sync_active = false;
            s_fmo_sync_device = -1;
            s_media.fmo.qso_log_loading = s_fmo_auto_pending_mask || s_fmo_full_pending_mask;
        }
        s_fmo_next_auto_sync_us[device] = esp_timer_get_time() + 30LL * 1000000LL;
        unlock_media();
        fmo_start_next_sync();
    } else if (event_id == WEBSOCKET_EVENT_DATA) {
        fmo_handle_ws_data(device, event_client, data);
    } else if (event_id == WEBSOCKET_EVENT_ERROR) {
        fmo_set_status("WebSocket 错误，正在重试…");
    }
}

static void fmo_stop_clients(void)
{
    for (int i = 0; i < APP_MEDIA_FMO_MAX_HOSTS; ++i) {
        if (s_media.fmo_event_ws[i]) {
            esp_websocket_client_stop(s_media.fmo_event_ws[i]);
            esp_websocket_client_destroy(s_media.fmo_event_ws[i]);
            s_media.fmo_event_ws[i] = NULL;
        }
        if (s_media.fmo_station_ws[i]) {
            esp_websocket_client_stop(s_media.fmo_station_ws[i]);
            esp_websocket_client_destroy(s_media.fmo_station_ws[i]);
            s_media.fmo_station_ws[i] = NULL;
        }
        s_media.fmo_event_up[i] = false;
        s_media.fmo_station_up[i] = false;
        s_media.fmo_event_len[i] = 0;
        s_media.fmo_station_len[i] = 0;
    }
    fmo_stop_audio_client();
    lock_media();
    s_media.fmo.event_connected = false;
    s_media.fmo.station_connected = false;
    s_fmo_sync_active = false;
    s_fmo_sync_device = -1;
    s_fmo_auto_pending_mask = 0;
    s_fmo_full_pending_mask = 0;
    s_media.fmo.qso_log_loading = false;
    unlock_media();
    s_media.fmo_started = false;
}

static esp_websocket_client_handle_t fmo_start_client(const char *uri, int device,
                                                      bool event_client)
{
    esp_websocket_client_config_t config = {
        .uri = uri,
        .reconnect_timeout_ms = 3000,
        .network_timeout_ms = 5000,
        .buffer_size = 2048,
    };
    esp_websocket_client_handle_t client = esp_websocket_client_init(&config);
    if (!client) return NULL;
    if (esp_websocket_register_events(client, WEBSOCKET_EVENT_ANY, fmo_ws_event_handler,
                                      fmo_client_tag(device, event_client
                                                                ? FMO_CLIENT_EVENT
                                                                : FMO_CLIENT_STATION)) != ESP_OK ||
            esp_websocket_client_start(client) != ESP_OK) {
        esp_websocket_client_destroy(client);
        return NULL;
    }
    return client;
}

static void fmo_restart_clients(void)
{
    fmo_stop_clients();
    bool connected;
    char hosts[APP_MEDIA_FMO_MAX_HOSTS][40];
    int host_count;
    lock_media();
    connected = s_media.network.connected;
    host_count = s_media.fmo.host_count;
    for (int i = 0; i < APP_MEDIA_FMO_MAX_HOSTS; ++i)
        copy_text(hosts[i], sizeof(hosts[i]), s_media.fmo.hosts[i]);
    unlock_media();
    if (host_count <= 0) {
        fmo_set_status("请先填写局域网 FMO 主机地址");
        return;
    }
    if (!connected) {
        fmo_set_status("等待 Wi-Fi 连接后启动监控…");
        return;
    }
    bool any = false;
    for (int i = 0; i < host_count && i < APP_MEDIA_FMO_MAX_HOSTS; ++i) {
        char authority[80], event_uri[128], station_uri[128];
        fmo_connection_authority(hosts[i], authority, sizeof(authority));
        snprintf(event_uri, sizeof(event_uri), "ws://%s/events", authority);
        snprintf(station_uri, sizeof(station_uri), "ws://%s/ws", authority);
        s_media.fmo_event_ws[i] = fmo_start_client(event_uri, i, true);
        s_media.fmo_station_ws[i] = fmo_start_client(station_uri, i, false);
        any = any || s_media.fmo_event_ws[i] || s_media.fmo_station_ws[i];
    }
    s_media.fmo_started = any;
    if (s_media.fmo_started) {
        (void)fmo_start_audio_client();
        lock_media();
        snprintf(s_media.fmo.status, sizeof(s_media.fmo.status),
                 "正在连接 %d 台 FMO 设备…", host_count);
        unlock_media();
    } else {
        fmo_set_status("无法启动 WebSocket 客户端");
    }
}

static void fmo_load_saved_host(void)
{
    nvs_handle_t nvs;
    char host[192] = {0};
    uint8_t primary = 0;
    size_t length = sizeof(host);
    if (nvs_open("ham", NVS_READONLY, &nvs) == ESP_OK) {
        (void)nvs_get_str(nvs, "fmo_host", host, &length);
        (void)nvs_get_u8(nvs, "fmo_primary", &primary);
        nvs_close(nvs);
    }
    char normalized[192] = {0};
    lock_media();
    fmo_parse_host_list_locked(host, normalized, sizeof(normalized));
    copy_text(s_media.fmo.host, sizeof(s_media.fmo.host), normalized);
    if (s_media.fmo.host_count > 0) {
        if (primary >= s_media.fmo.host_count) primary = 0;
        s_media.fmo.primary_index = primary;
        copy_text(s_media.fmo.primary_host, sizeof(s_media.fmo.primary_host),
                  s_media.fmo.hosts[primary]);
    }
    s_media.fmo.configured = s_media.fmo.host_count > 0;
    unlock_media();
    copy_text(s_media.fmo.status, sizeof(s_media.fmo.status),
              normalized[0] ? "等待网络连接" : "请填写 FMO 主机地址");
}

void app_media_fmo_set_host(const char *host)
{
    char normalized[192] = {0};
    char previous_primary[40] = {0};
    uint8_t primary = 0;
    lock_media();
    copy_text(previous_primary, sizeof(previous_primary),
              s_media.fmo.primary_host);
    fmo_parse_host_list_locked(host, normalized, sizeof(normalized));
    if (s_media.fmo.host_count > 0 && previous_primary[0]) {
        for (int i = 0; i < s_media.fmo.host_count; ++i) {
            if (strcmp(s_media.fmo.hosts[i], previous_primary) == 0) {
                primary = (uint8_t)i;
                break;
            }
        }
        s_media.fmo.primary_index = primary;
        copy_text(s_media.fmo.primary_host, sizeof(s_media.fmo.primary_host),
                  s_media.fmo.hosts[primary]);
    }
    copy_text(s_media.fmo.host, sizeof(s_media.fmo.host), normalized);
    s_media.fmo.configured = s_media.fmo.host_count > 0;
    s_media.fmo.callsign_seen_ms = 0;
    s_media.fmo.log_page = 0;
    s_media.fmo.qso_log_loading = false;
    s_fmo_auto_pending_mask = 0;
    s_fmo_full_pending_mask = 0;
    s_fmo_auto_done_mask = 0;
    memset(s_fmo_next_auto_sync_us, 0, sizeof(s_fmo_next_auto_sync_us));
    s_media.fmo.remote_address_grid[0] = '\0';
    s_media.fmo.remote_address_resolved_grid[0] = '\0';
    s_media.fmo.remote_address_key[0] = '\0';
    s_media.fmo.remote_address_resolved_key[0] = '\0';
    s_media.fmo.remote_address_has_gps = false;
    s_media.fmo.remote_address_lat = 0.0;
    s_media.fmo.remote_address_lon = 0.0;
    s_media.fmo.remote_address_requested_us = 0;
    memset(&s_media.fmo.remote_address, 0, sizeof(s_media.fmo.remote_address));
    ham_fmo_view_reset(&s_media.fmo.view);
    fmo_local_render_page_locked();
    unlock_media();
    nvs_handle_t nvs;
    if (nvs_open("ham", NVS_READWRITE, &nvs) == ESP_OK) {
        (void)nvs_set_str(nvs, "fmo_host", normalized);
        (void)nvs_set_u8(nvs, "fmo_primary", primary);
        (void)nvs_commit(nvs);
        nvs_close(nvs);
    }
    media_cmd_t *cmd = new_command(MEDIA_CMD_FMO_RECONNECT);
    if (cmd) (void)post_command(cmd);
}

void app_media_fmo_reconnect(void)
{
    media_cmd_t *cmd = new_command(MEDIA_CMD_FMO_RECONNECT);
    if (cmd) (void)post_command(cmd);
}

static void fmo_queue_full_sync_all(void)
{
    uint8_t mask = 0;
    lock_media();
    for (int i = 0; i < APP_MEDIA_FMO_MAX_HOSTS; ++i) {
        if (fmo_station_connected_for(i)) mask |= (uint8_t)(1U << i);
    }
    s_fmo_full_pending_mask |= mask;
    s_fmo_auto_pending_mask &= (uint8_t)~mask;
    unlock_media();
    fmo_start_next_sync();
}

static void fmo_set_primary_now(int target)
{
    uint8_t primary = 0;
    bool station_up = false;
    bool event_up = false;
    bool changed = false;
    lock_media();
    if (target >= 0 && target < s_media.fmo.host_count &&
            target != (int)s_media.fmo.primary_index) {
        s_media.fmo.primary_index = (uint8_t)target;
        primary = s_media.fmo.primary_index;
        copy_text(s_media.fmo.primary_host, sizeof(s_media.fmo.primary_host),
                  s_media.fmo.hosts[primary]);
        station_up = s_media.fmo_station_up[primary];
        event_up = s_media.fmo_event_up[primary];
        s_media.fmo.event_connected = event_up;
        s_media.fmo.station_connected = station_up;
        s_media.fmo.view.current_callsign[0] = '\0';
        s_media.fmo.view.grid[0] = '\0';
        s_media.fmo.view.current_lat = 0.0;
        s_media.fmo.view.current_lon = 0.0;
        s_media.fmo.view.current_gps = false;
        s_media.fmo.view.last_callsign[0] = '\0';
        s_media.fmo.view.last_grid[0] = '\0';
        s_media.fmo.view.last_lat = 0.0;
        s_media.fmo.view.last_lon = 0.0;
        s_media.fmo.view.last_gps = false;
        s_media.fmo.view.raw_event[0] = '\0';
        s_media.fmo.view.raw_event_callsign[0] = '\0';
        s_media.fmo.view.current_source = HAM_FMO_SOURCE_UNKNOWN;
        s_media.fmo.view.last_source = HAM_FMO_SOURCE_UNKNOWN;
        s_media.fmo.view.current_qso_count = 0;
        s_media.fmo.view.current_qso_count_known = false;
        s_media.fmo.view.last_qso_count = 0;
        s_media.fmo.view.last_qso_count_known = false;
        s_media.fmo.view.speaking = false;
        s_media.fmo.view.owner_callsign[0] = '\0';
        s_media.fmo.view.host_device[0] = '\0';
        s_media.fmo.view.host_antenna[0] = '\0';
        changed = true;
        copy_text(s_media.fmo.status, sizeof(s_media.fmo.status),
                  station_up ? "已切换主设备，等待新主设备事件…" : "已切换主设备，正在连接…");
    }
    unlock_media();
    if (!changed) return;
    nvs_handle_t nvs;
    if (nvs_open("ham", NVS_READWRITE, &nvs) == ESP_OK) {
        (void)nvs_set_u8(nvs, "fmo_primary", primary);
        (void)nvs_commit(nvs);
        nvs_close(nvs);
    }
    fmo_stop_audio_client();
    (void)fmo_start_audio_client();
    if (station_up) {
        (void)fmo_send_user_info(primary);
        (void)fmo_send_current(primary);
        (void)fmo_send_pinned_list(primary);
        (void)fmo_send_station_list(primary);
        (void)fmo_send_active_list(primary);
    }
    fmo_refresh_known_call_count();
    fmo_queue_sync(primary, false);
}

static void fmo_cycle_primary_now(void)
{
    int target = -1;
    lock_media();
    if (s_media.fmo.host_count > 1) {
        target = ((int)s_media.fmo.primary_index + 1) %
                 (int)s_media.fmo.host_count;
    }
    unlock_media();
    fmo_set_primary_now(target);
}

void app_media_fmo_cycle_primary(void)
{
    media_cmd_t *cmd = new_command(MEDIA_CMD_FMO_PRIMARY_NEXT);
    if (cmd) (void)post_command(cmd);
}

void app_media_fmo_set_primary(int index)
{
    media_cmd_t *cmd = new_command(MEDIA_CMD_FMO_SET_PRIMARY);
    if (cmd) {
        cmd->value = index;
        (void)post_command(cmd);
    }
}

void app_media_fmo_audio_set_muted(bool muted)
{
    lock_media();
    s_media.fmo.audio_muted = muted;
    copy_text(s_media.fmo.audio_status, sizeof(s_media.fmo.audio_status),
              muted ? "FMO 语音已静音" : "FMO 语音已开启");
    unlock_media();
}

void app_media_fmo_refresh_station(void)
{
    media_cmd_t *cmd = new_command(MEDIA_CMD_FMO_REFRESH_STATION);
    if (cmd) (void)post_command(cmd);
}

void app_media_fmo_log_page(unsigned page)
{
    media_cmd_t *cmd = new_command(MEDIA_CMD_FMO_LOG_PAGE);
    if (cmd) {
        cmd->value = (int)page;
        (void)post_command(cmd);
    }
}

void app_media_fmo_sync_all(void)
{
    media_cmd_t *cmd = new_command(MEDIA_CMD_FMO_FULL_SYNC);
    if (cmd) (void)post_command(cmd);
}

void app_media_fmo_select_station(int uid)
{
    media_cmd_t *cmd = new_command(MEDIA_CMD_FMO_SET_STATION);
    if (cmd) {
        cmd->value = uid;
        (void)post_command(cmd);
    }
}

void app_media_fmo_request_location(const char *grid, bool has_gps,
                                    double lat, double lon)
{
    char normalized[16] = {0};
    if (grid) {
        size_t length = 0;
        for (const char *p = grid; *p; ++p) {
            if (*p == ' ' || *p == '\t') continue;
            if (length + 1 >= sizeof(normalized)) {
                length = 0;
                break;
            }
            normalized[length++] = (char)toupper((unsigned char)*p);
        }
        normalized[length] = '\0';
        double grid_lat = 0.0, grid_lon = 0.0;
        if (!ham_grid_to_latlon(normalized, &grid_lat, &grid_lon)) normalized[0] = '\0';
    }
    if (has_gps && (lat < -90.0 || lat > 90.0 || lon < -180.0 || lon > 180.0))
        has_gps = false;
    char key[64] = {0};
    if (has_gps) snprintf(key, sizeof(key), "GPS:%.4f,%.4f", lat, lon);
    else if (normalized[0]) snprintf(key, sizeof(key), "GRID:%s", normalized);

    bool wake = false;
    lock_media();
    if (strcmp(s_media.fmo.remote_address_key, key) != 0) {
        copy_text(s_media.fmo.remote_address_key,
                  sizeof(s_media.fmo.remote_address_key), key);
        copy_text(s_media.fmo.remote_address_grid,
                  sizeof(s_media.fmo.remote_address_grid), normalized);
        s_media.fmo.remote_address_resolved_grid[0] = '\0';
        s_media.fmo.remote_address_resolved_key[0] = '\0';
        s_media.fmo.remote_address_requested_us = 0;
        s_media.fmo.remote_address_has_gps = has_gps;
        s_media.fmo.remote_address_lat = has_gps ? lat : 0.0;
        s_media.fmo.remote_address_lon = has_gps ? lon : 0.0;
        memset(&s_media.fmo.remote_address, 0, sizeof(s_media.fmo.remote_address));
        app_media_address_t cached = {0};
        bool cache_fresh = false;
        if (key[0] && geo_cache_lookup_locked(key, &cached, &cache_fresh)) {
            if (cache_fresh) ESP_LOGI(TAG, "FMO address cache hit: %s", key);
            s_media.fmo.remote_address = cached;
            copy_text(s_media.fmo.remote_address_resolved_key,
                      sizeof(s_media.fmo.remote_address_resolved_key), key);
            copy_text(s_media.fmo.remote_address_resolved_grid,
                      sizeof(s_media.fmo.remote_address_resolved_grid), normalized);
            s_media.fmo.remote_address_requested_us =
                cache_fresh ? esp_timer_get_time() : 0;
            wake = !cache_fresh;
        } else {
            if (has_gps && normalized[0]) {
                char grid_key[GEO_CACHE_KEY_SIZE] = {0};
                snprintf(grid_key, sizeof(grid_key), "GRID:%s", normalized);
                app_media_address_t grid_cached = {0};
                bool grid_fresh = false;
                if (geo_cache_lookup_locked(grid_key, &grid_cached, &grid_fresh)) {
                    s_media.fmo.remote_address = grid_cached;
                    copy_text(s_media.fmo.remote_address_resolved_key,
                              sizeof(s_media.fmo.remote_address_resolved_key),
                              grid_key);
                    copy_text(s_media.fmo.remote_address_resolved_grid,
                              sizeof(s_media.fmo.remote_address_resolved_grid),
                              normalized);
                }
            }
            wake = key[0] != '\0';
        }
    } else if (key[0] && s_media.fmo.remote_address_requested_us == 0 &&
               !s_media.fmo.remote_address.valid) {
        wake = true;
    }
    unlock_media();
    if (wake && s_media.events) {
        xEventGroupSetBits(s_media.events, NET_FMO_ADDRESS_BIT);
    }
}

void app_media_fmo_request_address(const char *grid)
{
    app_media_fmo_request_location(grid, false, 0.0, 0.0);
}

void app_media_fmo_get(app_media_fmo_t *out)
{
    if (!out) return;
    lock_media();
    *out = s_media.fmo;
    unlock_media();
}
