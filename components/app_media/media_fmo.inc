/* Included by app_media.c: FMO companion-compatible WebSocket monitor. */
#define FMO_EVENT_CLIENT ((void *)1)
#define FMO_STATION_CLIENT ((void *)2)

static void fmo_set_status(const char *text)
{
    lock_media();
    copy_text(s_media.fmo.status, sizeof(s_media.fmo.status), text);
    unlock_media();
}

static int fmo_send_current(void)
{
    char request[128];
    const int length = ham_fmo_build_station_current(request, sizeof(request));
    if (length < 0 || !s_media.fmo_station_ws) return -1;
    return esp_websocket_client_send_text(s_media.fmo_station_ws, request, length,
                                          pdMS_TO_TICKS(500));
}

static int fmo_send_qso_latest(void)
{
    char request[160];
    const int length = ham_fmo_build_qso_latest(request, sizeof(request));
    if (length < 0 || !s_media.fmo_station_ws) return -1;
    return esp_websocket_client_send_text(s_media.fmo_station_ws, request, length,
                                          pdMS_TO_TICKS(500));
}

static void fmo_handle_ws_data(bool event_client, esp_websocket_event_data_t *data)
{
    if (!data || !data->data_ptr || data->data_len <= 0) return;
    char *buf = event_client ? s_media.fmo_event_buf : s_media.fmo_station_buf;
    const size_t capacity = event_client ? sizeof(s_media.fmo_event_buf)
                                         : sizeof(s_media.fmo_station_buf);
    size_t *used = event_client ? &s_media.fmo_event_len : &s_media.fmo_station_len;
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
    lock_media();
    if (event_client || strstr(buf, "\"type\":\"qso\"") || strstr(buf, "\"type\": \"qso\"")) {
        ham_fmo_parse_event(&s_media.fmo.view, buf);
    } else {
        (void)ham_fmo_parse_station(&s_media.fmo.view, buf);
    }
    *used = 0;
    unlock_media();
}

static void fmo_ws_event_handler(void *handler_args, esp_event_base_t base,
                                 int32_t event_id, void *event_data)
{
    (void)base;
    const bool event_client = handler_args == FMO_EVENT_CLIENT;
    esp_websocket_event_data_t *data = event_data;
    if (event_id == WEBSOCKET_EVENT_CONNECTED) {
        lock_media();
        if (event_client) s_media.fmo.event_connected = true;
        else s_media.fmo.station_connected = true;
        copy_text(s_media.fmo.status, sizeof(s_media.fmo.status),
                  s_media.fmo.event_connected && s_media.fmo.station_connected
                      ? "事件与站点通道已连接" : "部分通道已连接…");
        unlock_media();
        if (!event_client) {
            (void)fmo_send_current();
            (void)fmo_send_qso_latest();
        }
    } else if (event_id == WEBSOCKET_EVENT_DISCONNECTED) {
        lock_media();
        if (event_client) s_media.fmo.event_connected = false;
        else s_media.fmo.station_connected = false;
        copy_text(s_media.fmo.status, sizeof(s_media.fmo.status), "连接断开，正在重连…");
        unlock_media();
    } else if (event_id == WEBSOCKET_EVENT_DATA) {
        fmo_handle_ws_data(event_client, data);
    } else if (event_id == WEBSOCKET_EVENT_ERROR) {
        fmo_set_status("WebSocket 错误，正在重试…");
    }
}

static void fmo_stop_clients(void)
{
    if (s_media.fmo_event_ws) {
        esp_websocket_client_stop(s_media.fmo_event_ws);
        esp_websocket_client_destroy(s_media.fmo_event_ws);
        s_media.fmo_event_ws = NULL;
    }
    if (s_media.fmo_station_ws) {
        esp_websocket_client_stop(s_media.fmo_station_ws);
        esp_websocket_client_destroy(s_media.fmo_station_ws);
        s_media.fmo_station_ws = NULL;
    }
    lock_media();
    s_media.fmo.event_connected = false;
    s_media.fmo.station_connected = false;
    s_media.fmo_event_len = 0;
    s_media.fmo_station_len = 0;
    unlock_media();
    s_media.fmo_started = false;
}

static esp_websocket_client_handle_t fmo_start_client(const char *uri, bool event_client)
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
                                      event_client ? FMO_EVENT_CLIENT : FMO_STATION_CLIENT) != ESP_OK ||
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
    char host[64];
    lock_media();
    connected = s_media.network.connected;
    copy_text(host, sizeof(host), s_media.fmo.host);
    unlock_media();
    if (!host[0]) {
        fmo_set_status("请先填写局域网 FMO 主机地址");
        return;
    }
    if (!connected) {
        fmo_set_status("等待 Wi-Fi 连接后启动监控…");
        return;
    }
    char event_uri[128], station_uri[128];
    snprintf(event_uri, sizeof(event_uri), "ws://%s/events", host);
    snprintf(station_uri, sizeof(station_uri), "ws://%s/ws", host);
    s_media.fmo_event_ws = fmo_start_client(event_uri, true);
    s_media.fmo_station_ws = fmo_start_client(station_uri, false);
    s_media.fmo_started = s_media.fmo_event_ws || s_media.fmo_station_ws;
    if (s_media.fmo_started) {
        lock_media();
        copy_text(s_media.fmo.status, sizeof(s_media.fmo.status), "正在连接 FMO 主机…");
        unlock_media();
    } else {
        fmo_set_status("无法启动 WebSocket 客户端");
    }
}

static void fmo_load_saved_host(void)
{
    nvs_handle_t nvs;
    char host[64] = {0};
    size_t length = sizeof(host);
    if (nvs_open("ham", NVS_READONLY, &nvs) == ESP_OK) {
        (void)nvs_get_str(nvs, "fmo_host", host, &length);
        nvs_close(nvs);
    }
    copy_text(s_media.fmo.host, sizeof(s_media.fmo.host), host);
    s_media.fmo.configured = host[0] != '\0';
    copy_text(s_media.fmo.status, sizeof(s_media.fmo.status),
              host[0] ? "等待网络连接" : "请填写 FMO 主机地址");
}

static void fmo_normalize_host(char *host)
{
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
}

void app_media_fmo_set_host(const char *host)
{
    char normalized[64] = {0};
    if (host) copy_text(normalized, sizeof(normalized), host);
    fmo_normalize_host(normalized);
    lock_media();
    copy_text(s_media.fmo.host, sizeof(s_media.fmo.host), normalized);
    s_media.fmo.configured = normalized[0] != '\0';
    ham_fmo_view_reset(&s_media.fmo.view);
    unlock_media();
    nvs_handle_t nvs;
    if (nvs_open("ham", NVS_READWRITE, &nvs) == ESP_OK) {
        (void)nvs_set_str(nvs, "fmo_host", normalized);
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

void app_media_fmo_refresh_station(void)
{
    media_cmd_t *cmd = new_command(MEDIA_CMD_FMO_REFRESH_STATION);
    if (cmd) (void)post_command(cmd);
}

void app_media_fmo_get(app_media_fmo_t *out)
{
    if (!out) return;
    lock_media();
    *out = s_media.fmo;
    unlock_media();
}
