/* Persistent reverse-geocoded address cache for Maidenhead grids and GPS. */
#define GEO_CACHE_PATH "/nand/ham_toolbox/geo_cache.bin"
#define GEO_CACHE_TMP_PATH "/nand/ham_toolbox/geo_cache.tmp"
#define GEO_CACHE_MAX_ENTRIES 256
#define GEO_CACHE_KEY_SIZE 64
#define GEO_CACHE_TEXT_SIZE 128
#define GEO_CACHE_MAGIC 0x47454F31u
#define GEO_CACHE_VERSION 1u

typedef struct {
    uint32_t magic;
    uint32_t version;
    uint32_t count;
    uint32_t reserved;
} geo_cache_header_t;

typedef struct {
    char key[GEO_CACHE_KEY_SIZE];
    char text[GEO_CACHE_TEXT_SIZE];
    int32_t lat_e6;
    int32_t lon_e6;
    int64_t updated_unix;
} geo_cache_record_t;

static geo_cache_record_t *s_geo_cache_records;
static size_t s_geo_cache_count;
static bool s_geo_cache_loaded;

static bool geo_cache_storage_ready(void)
{
    if (mosaico_nand_storage_mount(NULL) != ESP_OK) return false;
    return mkdir("/nand/ham_toolbox", 0755) == 0 || errno == EEXIST;
}

static void geo_cache_normalize_key(const char *key, char *out, size_t capacity)
{
    if (!out || capacity == 0) return;
    out[0] = '\0';
    if (!key) return;
    while (*key == ' ' || *key == '\t') key++;
    if (strncmp(key, "GRID:", 5) == 0) {
        char grid[16] = {0};
        size_t length = 0;
        for (const char *p = key + 5; *p && length + 1 < sizeof(grid); ++p) {
            if (*p == ' ' || *p == '\t') continue;
            grid[length++] = (char)toupper((unsigned char)*p);
        }
        grid[length] = '\0';
        snprintf(out, capacity, "GRID:%s", grid);
        return;
    }
    if (strncmp(key, "GPS:", 4) == 0) {
        char *end = NULL;
        const double lat = strtod(key + 4, &end);
        if (end && *end == ',') {
            const double lon = strtod(end + 1, NULL);
            if (lat >= -90.0 && lat <= 90.0 && lon >= -180.0 && lon <= 180.0) {
                const double clean_lat = fabs(lat) < 0.00005 ? 0.0 : lat;
                const double clean_lon = fabs(lon) < 0.00005 ? 0.0 : lon;
                snprintf(out, capacity, "GPS:%.4f,%.4f", clean_lat, clean_lon);
                return;
            }
        }
    }
    snprintf(out, capacity, "%s", key);
}

static void geo_cache_init(void)
{
    if (s_geo_cache_loaded) return;
    s_geo_cache_records = heap_caps_calloc(
        GEO_CACHE_MAX_ENTRIES, sizeof(*s_geo_cache_records),
        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    s_geo_cache_count = 0;
    if (!s_geo_cache_records) {
        ESP_LOGW(TAG, "address cache allocation failed");
        s_geo_cache_loaded = true;
        return;
    }
    if (geo_cache_storage_ready()) {
        FILE *file = fopen(GEO_CACHE_PATH, "rb");
        if (file) {
            geo_cache_header_t header = {0};
            if (fread(&header, 1, sizeof(header), file) == sizeof(header) &&
                    header.magic == GEO_CACHE_MAGIC &&
                    header.version == GEO_CACHE_VERSION &&
                    header.count <= GEO_CACHE_MAX_ENTRIES) {
                for (uint32_t i = 0; i < header.count; ++i) {
                    geo_cache_record_t record = {0};
                    if (fread(&record, 1, sizeof(record), file) != sizeof(record)) break;
                    record.key[GEO_CACHE_KEY_SIZE - 1] = '\0';
                    record.text[GEO_CACHE_TEXT_SIZE - 1] = '\0';
                    if (!record.key[0] || !record.text[0]) continue;
                    if (record.lat_e6 < -90000000 || record.lat_e6 > 90000000 ||
                            record.lon_e6 < -180000000 || record.lon_e6 > 180000000) continue;
                    size_t existing = s_geo_cache_count;
                    for (size_t j = 0; j < s_geo_cache_count; ++j) {
                        if (strcmp(s_geo_cache_records[j].key, record.key) == 0) {
                            existing = j;
                            break;
                        }
                    }
                    if (existing < s_geo_cache_count) {
                        if (record.updated_unix >= s_geo_cache_records[existing].updated_unix)
                            s_geo_cache_records[existing] = record;
                    } else if (s_geo_cache_count < GEO_CACHE_MAX_ENTRIES) {
                        s_geo_cache_records[s_geo_cache_count++] = record;
                    }
                }
            }
            fclose(file);
        }
    }
    s_geo_cache_loaded = true;
    ESP_LOGI(TAG, "address cache loaded: %u entries", (unsigned)s_geo_cache_count);
}

static bool geo_cache_lookup_locked(const char *key, app_media_address_t *out, bool *fresh)
{
    if (out) memset(out, 0, sizeof(*out));
    if (fresh) *fresh = false;
    if (!key || !s_geo_cache_records || s_geo_cache_count == 0) return false;
    char normalized[GEO_CACHE_KEY_SIZE] = {0};
    geo_cache_normalize_key(key, normalized, sizeof(normalized));
    if (!normalized[0]) return false;
    const geo_cache_record_t *found = NULL;
    for (size_t i = 0; i < s_geo_cache_count; ++i) {
        if (strcmp(s_geo_cache_records[i].key, normalized) == 0) {
            found = &s_geo_cache_records[i];
            break;
        }
    }
    if (!found) return false;
    const time_t now = time(NULL);
    const bool is_fresh = found->updated_unix > 0 && now > 1700000000 &&
                          now >= found->updated_unix &&
                          (uint64_t)(now - found->updated_unix) < ADDRESS_REFRESH_SEC;
    if (fresh) *fresh = is_fresh;
    if (out) {
        out->valid = found->text[0] != '\0';
        out->lat = found->lat_e6 / 1000000.0;
        out->lon = found->lon_e6 / 1000000.0;
        out->updated_unix = found->updated_unix;
        copy_text(out->text, sizeof(out->text), found->text);
    }
    return found->text[0] != '\0';
}

static bool geo_cache_lookup(const char *key, app_media_address_t *out, bool *fresh)
{
    lock_media();
    const bool found = geo_cache_lookup_locked(key, out, fresh);
    unlock_media();
    return found;
}

static bool geo_cache_write_file(const geo_cache_record_t *records, size_t count)
{
    if (!geo_cache_storage_ready()) return false;
    FILE *file = fopen(GEO_CACHE_TMP_PATH, "wb");
    if (!file) return false;
    const geo_cache_header_t header = {
        .magic = GEO_CACHE_MAGIC,
        .version = GEO_CACHE_VERSION,
        .count = (uint32_t)count,
        .reserved = 0,
    };
    bool ok = fwrite(&header, 1, sizeof(header), file) == sizeof(header);
    if (ok && count > 0)
        ok = fwrite(records, sizeof(records[0]), count, file) == count;
    if (fflush(file) != 0) ok = false;
    fclose(file);
    if (!ok) {
        remove(GEO_CACHE_TMP_PATH);
        return false;
    }
    remove(GEO_CACHE_PATH);
    if (rename(GEO_CACHE_TMP_PATH, GEO_CACHE_PATH) != 0) {
        remove(GEO_CACHE_TMP_PATH);
        return false;
    }
    (void)mosaico_nand_storage_reclaim();
    return true;
}

static bool geo_cache_store_locked(const char *normalized,
                                   const app_media_address_t *address)
{
    if (!s_geo_cache_records || !normalized || !normalized[0] || !address) return false;
    size_t index = s_geo_cache_count;
    for (size_t i = 0; i < s_geo_cache_count; ++i) {
        if (strcmp(s_geo_cache_records[i].key, normalized) == 0) {
            index = i;
            break;
        }
    }
    if (index == s_geo_cache_count && s_geo_cache_count >= GEO_CACHE_MAX_ENTRIES) {
        index = 0;
        for (size_t i = 1; i < s_geo_cache_count; ++i) {
            if (s_geo_cache_records[i].updated_unix <
                    s_geo_cache_records[index].updated_unix) {
                index = i;
            }
        }
    }
    geo_cache_record_t record = {0};
    copy_text(record.key, sizeof(record.key), normalized);
    copy_text(record.text, sizeof(record.text), address->text);
    record.lat_e6 = (int32_t)llround(address->lat * 1000000.0);
    record.lon_e6 = (int32_t)llround(address->lon * 1000000.0);
    record.updated_unix = address->updated_unix > 0
                              ? address->updated_unix : (int64_t)time(NULL);
    bool changed = true;
    if (index < s_geo_cache_count) {
        const geo_cache_record_t *old = &s_geo_cache_records[index];
        changed = strcmp(old->text, record.text) != 0 ||
                  old->lat_e6 != record.lat_e6 || old->lon_e6 != record.lon_e6;
    }
    s_geo_cache_records[index] = record;
    if (index == s_geo_cache_count) s_geo_cache_count++;
    return changed;
}

static bool geo_cache_put_keys(const char *key1, const char *key2,
                               const app_media_address_t *address)
{
    if (!address || !address->valid || !address->text[0]) return false;
    char k1[GEO_CACHE_KEY_SIZE] = {0};
    char k2[GEO_CACHE_KEY_SIZE] = {0};
    geo_cache_normalize_key(key1, k1, sizeof(k1));
    if (key2) geo_cache_normalize_key(key2, k2, sizeof(k2));
    if (!k1[0] && !k2[0]) return false;

    geo_cache_record_t *snapshot = NULL;
    size_t count = 0;
    bool changed = false;
    lock_media();
    if (!s_geo_cache_records) {
        unlock_media();
        return false;
    }
    if (k1[0]) changed = geo_cache_store_locked(k1, address) || changed;
    if (k2[0] && strcmp(k2, k1) != 0)
        changed = geo_cache_store_locked(k2, address) || changed;
    if (!changed) {
        unlock_media();
        return true;
    }
    count = s_geo_cache_count;
    if (count > 0) {
        snapshot = heap_caps_malloc(count * sizeof(*snapshot),
                                    MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (snapshot) memcpy(snapshot, s_geo_cache_records, count * sizeof(*snapshot));
    }
    unlock_media();
    if (!snapshot) return false;
    const bool ok = geo_cache_write_file(snapshot, count);
    heap_caps_free(snapshot);
    return ok;
}

static bool geo_cache_put(const char *key, const app_media_address_t *address)
{
    return geo_cache_put_keys(key, NULL, address);
}

