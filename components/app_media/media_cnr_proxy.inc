/* Included by app_media.c: local HLS-to-TS proxy for CNR live radio. */

#define CNR_PROXY_PORT 18081
#define CNR_PROXY_SEGMENT_CAP (512U * 1024U)
#define CNR_PROXY_MAX_SEGMENTS 24

static const char *const s_cnr_playlists[] = {
    "http://ngcdn001.cnr.cn/live/zgzs/index.m3u8",
    "http://ngcdn002.cnr.cn/live/jjzs/index.m3u8",
    "http://ngcdn003.cnr.cn/live/yyzs/index.m3u8",
};

static const char *const s_cnr_bases[] = {
    "http://ngcdn001.cnr.cn/live/zgzs/",
    "http://ngcdn002.cnr.cn/live/jjzs/",
    "http://ngcdn003.cnr.cn/live/yyzs/",
};

static int cnr_proxy_fetch_text(const char *url, char *out, size_t capacity)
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

static int cnr_proxy_fetch_segment(const char *url, uint8_t *out, size_t capacity)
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

static size_t cnr_proxy_parse_segments(const char *playlist, uint32_t *ids, size_t max_ids)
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

static esp_err_t cnr_proxy_handler(httpd_req_t *req)
{
    const int channel = (int)(intptr_t)req->user_ctx;
    if (channel < 0 || channel >= 3) return ESP_ERR_NOT_FOUND;
    uint8_t *segment = heap_caps_malloc(CNR_PROXY_SEGMENT_CAP, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!segment) segment = malloc(CNR_PROXY_SEGMENT_CAP);
    if (!segment) return ESP_ERR_NO_MEM;
    httpd_resp_set_type(req, "video/mp2t");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    const unsigned generation = atomic_load(&s_media.cnr_proxy_generation);
    uint32_t last_id = 0;
    bool first = true;
    int failures = 0;
    char playlist[1536];
    uint32_t ids[CNR_PROXY_MAX_SEGMENTS];
    while (atomic_load(&s_media.cnr_proxy_generation) == generation) {
        const int length = cnr_proxy_fetch_text(s_cnr_playlists[channel], playlist, sizeof(playlist));
        if (length <= 0) {
            if (++failures >= 12) break;
            vTaskDelay(pdMS_TO_TICKS(500));
            continue;
        }
        const size_t count = cnr_proxy_parse_segments(playlist, ids, CNR_PROXY_MAX_SEGMENTS);
        if (count == 0) {
            if (++failures >= 12) break;
            vTaskDelay(pdMS_TO_TICKS(700));
            continue;
        }
        if (first) {
            last_id = count >= 2 ? ids[count - 2] : 0;
            first = false;
        }
        bool sent = false;
        for (size_t i = 0; i < count; ++i) {
            if (ids[i] <= last_id) continue;
            char url[128];
            snprintf(url, sizeof(url), "%s%u.ts", s_cnr_bases[channel], (unsigned)ids[i]);
            const int bytes = cnr_proxy_fetch_segment(url, segment, CNR_PROXY_SEGMENT_CAP);
            if (bytes <= 0) {
                failures++;
                break;
            }
            if (httpd_resp_send_chunk(req, (const char *)segment, bytes) != ESP_OK) {
                failures = 99;
                break;
            }
            last_id = ids[i];
            sent = true;
            failures = 0;
        }
        if (failures >= 12) break;
        vTaskDelay(pdMS_TO_TICKS(sent ? 150 : 800));
    }
    (void)httpd_resp_send_chunk(req, NULL, 0);
    free(segment);
    return ESP_OK;
}

static void cnr_proxy_server_start(void)
{
    if (s_media.cnr_proxy_started) return;
    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    config.server_port = CNR_PROXY_PORT;
    config.ctrl_port = CNR_PROXY_PORT + 1;
    config.stack_size = 8192;
    config.max_uri_handlers = 4;
    config.max_open_sockets = 2;
    config.lru_purge_enable = true;
    config.recv_wait_timeout = 5;
    config.send_wait_timeout = 10;
    esp_err_t err = httpd_start(&s_media.cnr_proxy_server, &config);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "CNR HLS proxy unavailable: %s", esp_err_to_name(err));
        return;
    }
    const httpd_uri_t routes[] = {
        {.uri = "/cnr1.ts", .method = HTTP_GET, .handler = cnr_proxy_handler, .user_ctx = (void *)0},
        {.uri = "/cnr2.ts", .method = HTTP_GET, .handler = cnr_proxy_handler, .user_ctx = (void *)1},
        {.uri = "/cnr3.ts", .method = HTTP_GET, .handler = cnr_proxy_handler, .user_ctx = (void *)2},
    };
    for (size_t i = 0; i < sizeof(routes) / sizeof(routes[0]); ++i) {
        err = httpd_register_uri_handler(s_media.cnr_proxy_server, &routes[i]);
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "CNR proxy route %s unavailable: %s", routes[i].uri, esp_err_to_name(err));
            (void)httpd_stop(s_media.cnr_proxy_server);
            s_media.cnr_proxy_server = NULL;
            return;
        }
    }
    s_media.cnr_proxy_started = true;
    ESP_LOGI(TAG, "CNR HLS proxy ready on 127.0.0.1:%d", CNR_PROXY_PORT);
}
