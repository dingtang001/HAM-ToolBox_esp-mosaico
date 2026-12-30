/* Included by app_media.c: in-process HLS-to-TS reader for CNR radio. */
#define HLS_SEGMENT_CAP (512U * 1024U)
#define HLS_MAX_SEGMENTS 24

static int hls_fetch_text(const char *url, char *out, size_t capacity)
{
    if (!url || !out || capacity < 2) return -1;
    esp_http_client_config_t config = {
        .url = url,
        .method = HTTP_METHOD_GET,
        .timeout_ms = 6000,
        .buffer_size = 1024,
        .buffer_size_tx = 256,
    };
    esp_http_client_handle_t client = esp_http_client_init(&config);
    if (!client) return -1;
    int total = -1;
    if (esp_http_client_open(client, 0) == ESP_OK &&
            esp_http_client_fetch_headers(client) >= 0 &&
            esp_http_client_get_status_code(client) == 200) {
        total = 0;
        while ((size_t)total + 1U < capacity) {
            const int got = esp_http_client_read(client, out + total,
                                                 (int)(capacity - 1U - (size_t)total));
            if (got <= 0) break;
            total += got;
        }
        out[total] = '\0';
    }
    esp_http_client_close(client);
    esp_http_client_cleanup(client);
    return total;
}

static int hls_fetch_segment(const char *url, uint8_t *out, size_t capacity)
{
    if (!url || !out || capacity == 0) return -1;
    esp_http_client_config_t config = {
        .url = url,
        .method = HTTP_METHOD_GET,
        .timeout_ms = 8000,
        .buffer_size = 2048,
        .buffer_size_tx = 256,
    };
    esp_http_client_handle_t client = esp_http_client_init(&config);
    if (!client) return -1;
    int total = -1;
    if (esp_http_client_open(client, 0) == ESP_OK) {
        const int64_t content_length = esp_http_client_fetch_headers(client);
        if (content_length >= 0 && (uint64_t)content_length <= capacity &&
                esp_http_client_get_status_code(client) == 200) {
            total = 0;
            while ((size_t)total < capacity) {
                const int got = esp_http_client_read(client, (char *)out + total,
                                                     (int)(capacity - (size_t)total));
                if (got <= 0) break;
                total += got;
                if (content_length > 0 && total >= content_length) break;
            }
        }
    }
    esp_http_client_close(client);
    esp_http_client_cleanup(client);
    return total;
}

static size_t hls_parse_segments(const char *playlist, uint32_t *ids, size_t max_ids)
{
    if (!playlist || !ids || max_ids == 0) return 0;
    size_t count = 0;
    const char *line = playlist;
    while (line && *line && count < max_ids) {
        const char *end = strchr(line, '\n');
        if (!end) end = line + strlen(line);
        const char *dot_ts = NULL;
        for (const char *p = line; p + 3 <= end; ++p) {
            if (p[0] == '.' && p[1] == 't' && p[2] == 's') {
                dot_ts = p;
                break;
            }
        }
        if (dot_ts) {
            const char *start = dot_ts;
            while (start > line && start[-1] >= '0' && start[-1] <= '9') start--;
            if (start < dot_ts) {
                char text[16];
                const size_t length = (size_t)(dot_ts - start);
                if (length < sizeof(text)) {
                    memcpy(text, start, length);
                    text[length] = '\0';
                    const uint32_t id = (uint32_t)strtoul(text, NULL, 10);
                    if (id > 0 && (count == 0 || id != ids[count - 1])) ids[count++] = id;
                }
            }
        }
        line = *end ? end + 1 : end;
    }
    return count;
}

static bool radio_hls_prepare(const char *playlist_url)
{
    if (!playlist_url || !strstr(playlist_url, ".m3u8")) return false;
    if (!s_media.hls_segment) {
        s_media.hls_segment = heap_caps_malloc(HLS_SEGMENT_CAP, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!s_media.hls_segment) s_media.hls_segment = malloc(HLS_SEGMENT_CAP);
    }
    if (!s_media.hls_segment) return false;
    copy_text(s_media.hls_playlist_url, sizeof(s_media.hls_playlist_url), playlist_url);
    copy_text(s_media.hls_base_url, sizeof(s_media.hls_base_url), playlist_url);
    char *slash = strrchr(s_media.hls_base_url, '/');
    if (slash) slash[1] = '\0';
    else copy_text(s_media.hls_base_url, sizeof(s_media.hls_base_url), playlist_url);
    s_media.hls_segment_size = 0;
    s_media.hls_segment_pos = 0;
    s_media.hls_last_id = 0;
    s_media.hls_first = true;
    return true;
}

static bool radio_hls_next_segment(media_context_t *media, unsigned generation)
{
    char playlist[1536];
    uint32_t ids[HLS_MAX_SEGMENTS];
    int failures = 0;
    while (!media->radio_destroying &&
           atomic_load(&media->radio_stream_generation) == generation) {
        const int length = hls_fetch_text(media->hls_playlist_url, playlist, sizeof(playlist));
        if (length <= 0) {
            if (++failures >= 6) return false;
            vTaskDelay(pdMS_TO_TICKS(300));
            continue;
        }
        const size_t count = hls_parse_segments(playlist, ids, HLS_MAX_SEGMENTS);
        if (count == 0) {
            if (++failures >= 6) return false;
            vTaskDelay(pdMS_TO_TICKS(500));
            continue;
        }
        if (media->hls_first) {
            media->hls_last_id = count >= 2 ? ids[count - 2] : 0;
            media->hls_first = false;
        }
        bool got = false;
        for (size_t i = 0; i < count; ++i) {
            if (ids[i] <= media->hls_last_id) continue;
            char url[384];
            snprintf(url, sizeof(url), "%s%u.ts", media->hls_base_url, (unsigned)ids[i]);
            const int bytes = hls_fetch_segment(url, media->hls_segment, HLS_SEGMENT_CAP);
            if (bytes <= 0) {
                failures++;
                continue;
            }
            media->hls_segment_size = (size_t)bytes;
            media->hls_segment_pos = 0;
            media->hls_last_id = ids[i];
            got = true;
            break;
        }
        if (got) return true;
        if (failures >= 12) return false;
        vTaskDelay(pdMS_TO_TICKS(500));
    }
    return false;
}

static int radio_stream_read_cb(uint8_t *data, int data_size, void *ctx)
{
    media_context_t *media = ctx;
    if (!media || !data || data_size <= 0) return -1;
    const unsigned generation = atomic_load(&media->radio_stream_generation);
    int written = 0;
    while (written < data_size) {
        if (media->hls_segment_pos >= media->hls_segment_size) {
            if (!radio_hls_next_segment(media, generation)) break;
        }
        size_t count = media->hls_segment_size - media->hls_segment_pos;
        if (count > (size_t)(data_size - written)) count = (size_t)(data_size - written);
        memcpy(data + written, media->hls_segment + media->hls_segment_pos, count);
        media->hls_segment_pos += count;
        written += (int)count;
    }
    if (written > 0) return written;
    return (media->radio_destroying ||
            atomic_load(&media->radio_stream_generation) != generation) ? 0 : -1;
}
