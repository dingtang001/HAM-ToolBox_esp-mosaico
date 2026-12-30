/* Included by app_media.c: FMO companion-compatible WebSocket monitor. */
#define FMO_EVENT_CLIENT ((void *)1)
#define FMO_STATION_CLIENT ((void *)2)
#define FMO_QSO_SCAN_PAGE_SIZE 20

static void fmo_set_status(const char *text)
{
    lock_media();
    copy_text(s_media.fmo.status, sizeof(s_media.fmo.status), text);
    unlock_media();
}

static int fmo_send_text(const char *request, int length)
{
    if (length < 0 || !s_media.fmo_station_ws) return -1;
    return esp_websocket_client_send_text(s_media.fmo_station_ws, request, length,
                                          pdMS_TO_TICKS(500));
}

static int fmo_send_current(void)
{
    char request[128];
    const int length = ham_fmo_build_station_current(request, sizeof(request));
    return fmo_send_text(request, length);
}

static int fmo_send_user_info(void)
{
    char request[128];
    const int length = ham_fmo_build_user_info(request, sizeof(request));
    return fmo_send_text(request, length);
}

static int fmo_send_station_list(void)
{
    char request[160];
    const int length = ham_fmo_build_station_list(request, sizeof(request), 0,
                                                  HAM_FMO_MAX_REGULAR_STATIONS);
    return fmo_send_text(request, length);
}

static int fmo_send_pinned_list(void)
{
    char request[160];
    const int length = ham_fmo_build_pinned_station_list(request, sizeof(request), 0,
                                                         HAM_FMO_MAX_STATIONS);
    return fmo_send_text(request, length);
}

static int fmo_send_active_list(void)
{
    char request[160];
    const int length = ham_fmo_build_active_station_list(
        request, sizeof(request), 0, HAM_FMO_MAX_ACTIVE_STATIONS);
    return fmo_send_text(request, length);
}

static int fmo_send_set_station(int uid)
{
    char request[160];
    const int length = ham_fmo_build_set_station(request, sizeof(request), uid);
    return fmo_send_text(request, length);
}

static int fmo_send_qso_page(unsigned page, unsigned page_size)
{
    char request[160];
    const int length = ham_fmo_build_qso_page(request, sizeof(request), page, page_size);
    return fmo_send_text(request, length);
}

static int fmo_send_qso_latest(void)
{
    lock_media();
    s_media.fmo.log_page = 0;
    s_media.fmo.qso_log_loading = true;
    unlock_media();
    const int result = fmo_send_qso_page(0, HAM_FMO_MAX_QSO_LOGS);
    if (result < 0) {
        lock_media();
        s_media.fmo.qso_log_loading = false;
        unlock_media();
    }
    return result;
}

static int fmo_send_host_reachability(void)
{
    static const char device_request[] =
        "{\"type\":\"config\",\"subType\":\"getUserPhyDeviceName\",\"data\":{}}";
    static const char antenna_request[] =
        "{\"type\":\"config\",\"subType\":\"getUserPhyAnt\",\"data\":{}}";
    int result = fmo_send_text(device_request, (int)strlen(device_request));
    if (result >= 0) {
        result = fmo_send_text(antenna_request, (int)strlen(antenna_request));
    }
    return result;
}

static void fmo_reset_call_scan_locked(void)
{
    s_media.fmo_call_scanning = false;
    s_media.fmo_call_scan_restart = false;
    s_media.fmo_call_scan_page = 0;
    s_media.fmo_call_scan_count = 0;
    s_media.fmo_call_scan_target[0] = '\0';
}

static void fmo_send_scan_page(unsigned page)
{
    if (fmo_send_qso_page(page, FMO_QSO_SCAN_PAGE_SIZE) < 0) {
        lock_media();
        fmo_reset_call_scan_locked();
        unlock_media();
    }
}

static void fmo_begin_call_scan(const char *callsign)
{
    char target[24] = {0};
    if (callsign) copy_text(target, sizeof(target), callsign);
    bool send_page = false;
    lock_media();
    if (!target[0]) {
        fmo_reset_call_scan_locked();
    } else if (s_media.fmo_call_scanning) {
        s_media.fmo_call_scan_restart = true;
    } else {
        copy_text(s_media.fmo_call_scan_target, sizeof(s_media.fmo_call_scan_target), target);
        s_media.fmo_call_scanning = true;
        s_media.fmo_call_scan_restart = false;
        s_media.fmo_call_scan_page = 0;
        s_media.fmo_call_scan_count = 0;
        send_page = true;
    }
    unlock_media();
    if (send_page) fmo_send_scan_page(0);
}

static void fmo_refresh_known_call_count(void)
{
    char call[24] = {0};
    lock_media();
    if (s_media.fmo.view.current_callsign[0]) {
        copy_text(call, sizeof(call), s_media.fmo.view.current_callsign);
    } else if (s_media.fmo.view.last_callsign[0]) {
        copy_text(call, sizeof(call), s_media.fmo.view.last_callsign);
    }
    unlock_media();
    if (call[0]) fmo_begin_call_scan(call);
}

static bool fmo_handle_call_scan_response(const char *buf, uint32_t page,
                                          uint32_t page_size, uint32_t count,
                                          uint32_t reported_total)
{
    if (page_size != FMO_QSO_SCAN_PAGE_SIZE) return false;
    unsigned next_page = 0;
    bool send_next = false;
    lock_media();
    if (!s_media.fmo_call_scanning) {
        unlock_media();
        return false;
    }

    if (s_media.fmo_call_scan_restart) {
        const char *wanted = s_media.fmo.view.speaking && s_media.fmo.view.current_callsign[0]
                                 ? s_media.fmo.view.current_callsign
                                 : (s_media.fmo.view.current_callsign[0]
                                        ? s_media.fmo.view.current_callsign
                                        : s_media.fmo.view.last_callsign);
        s_media.fmo_call_scan_restart = false;
        if (wanted && wanted[0]) {
            copy_text(s_media.fmo_call_scan_target, sizeof(s_media.fmo_call_scan_target), wanted);
            s_media.fmo_call_scan_page = 0;
            s_media.fmo_call_scan_count = 0;
            s_media.fmo_call_scanning = true;
            next_page = 0;
            send_next = true;
        } else {
            fmo_reset_call_scan_locked();
        }
        unlock_media();
        if (send_next) fmo_send_scan_page(0);
        return true;
    }

    char target[24];
    copy_text(target, sizeof(target), s_media.fmo_call_scan_target);
    if (strcmp(s_media.fmo.view.current_callsign, target) != 0 &&
            strcmp(s_media.fmo.view.last_callsign, target) != 0) {
        const char *wanted = s_media.fmo.view.current_callsign[0]
                                 ? s_media.fmo.view.current_callsign
                                 : s_media.fmo.view.last_callsign;
        if (wanted && wanted[0]) {
            copy_text(s_media.fmo_call_scan_target, sizeof(s_media.fmo_call_scan_target), wanted);
            s_media.fmo_call_scan_page = 0;
            s_media.fmo_call_scan_count = 0;
            s_media.fmo_call_scanning = true;
            next_page = 0;
            send_next = true;
        } else {
            fmo_reset_call_scan_locked();
        }
        unlock_media();
        if (send_next) fmo_send_scan_page(0);
        return true;
    }

    s_media.fmo_call_scan_count += ham_fmo_count_qso_callsign(buf, target);
    const bool finished = reported_total != UINT32_MAX
                              ? ((page + 1U) * page_size >= reported_total)
                              : (count < page_size);
    if (finished) {
        const uint32_t total = s_media.fmo_call_scan_count;
        if (strcmp(s_media.fmo.view.current_callsign, target) == 0) {
            s_media.fmo.view.current_qso_count = total;
            s_media.fmo.view.current_qso_count_known = true;
        }
        if (strcmp(s_media.fmo.view.last_callsign, target) == 0) {
            s_media.fmo.view.last_qso_count = total;
            s_media.fmo.view.last_qso_count_known = true;
        }
        const char *wanted = s_media.fmo.view.current_callsign[0]
                                 ? s_media.fmo.view.current_callsign
                                 : s_media.fmo.view.last_callsign;
        if (wanted && wanted[0] && strcmp(wanted, target) != 0) {
            copy_text(s_media.fmo_call_scan_target, sizeof(s_media.fmo_call_scan_target), wanted);
            s_media.fmo_call_scan_page = 0;
            s_media.fmo_call_scan_count = 0;
            s_media.fmo_call_scanning = true;
            s_media.fmo_call_scan_restart = false;
            send_next = true;
            next_page = 0;
        } else {
            fmo_reset_call_scan_locked();
        }
    } else {
        next_page = page + 1U;
        s_media.fmo_call_scan_page = next_page;
        send_next = true;
    }
    unlock_media();
    if (send_next) fmo_send_scan_page(next_page);
    return true;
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

    bool refresh_current = false;
    bool refresh_station_list = false;
    char scan_callsign[24] = {0};
    bool scan_callsign_now = false;
    bool refresh_host_reachability = false;
    if (event_client) {
        lock_media();
        const uint32_t previous_seq = s_media.fmo.view.callsign_seq;
        const bool was_speaking = s_media.fmo.view.speaking;
        ham_fmo_parse_event(&s_media.fmo.view, buf);
        if (s_media.fmo.view.callsign_seq != previous_seq) {
            s_media.fmo.callsign_seen_ms = esp_timer_get_time() / 1000;
            if (s_media.fmo.view.current_callsign[0]) {
                copy_text(scan_callsign, sizeof(scan_callsign),
                          s_media.fmo.view.current_callsign);
                scan_callsign_now = true;
            }
        } else if (was_speaking && !s_media.fmo.view.speaking &&
                   s_media.fmo.view.current_callsign[0]) {
            copy_text(scan_callsign, sizeof(scan_callsign),
                      s_media.fmo.view.current_callsign);
            scan_callsign_now = true;
        }
        refresh_host_reachability = s_media.fmo.view.speaking && s_media.fmo.view.is_host &&
                                    (!s_media.fmo.view.host_device[0] ||
                                     !s_media.fmo.view.host_antenna[0]);
        unlock_media();
    } else {
        const bool is_qso = strstr(buf, "\"type\":\"qso\"") != NULL ||
                            strstr(buf, "\"type\": \"qso\"") != NULL;
        if (is_qso) {
            uint32_t page = 0, page_size = 0, count = 0, reported_total = UINT32_MAX;
            if (ham_fmo_parse_qso_page_meta(buf, &page, &page_size, &count, &reported_total)) {
                if (page_size != FMO_QSO_SCAN_PAGE_SIZE ||
                        !fmo_handle_call_scan_response(buf, page, page_size, count,
                                                       reported_total)) {
                    if (page_size == FMO_QSO_SCAN_PAGE_SIZE) {
                        *used = 0;
                        return;
                    }
                    lock_media();
                    ham_fmo_parse_event(&s_media.fmo.view, buf);
                    if (s_media.fmo.log_page == page) {
                        s_media.fmo.qso_log_loading = false;
                    }
                    unlock_media();
                }
            }
        } else {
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
    if (scan_callsign_now) fmo_begin_call_scan(scan_callsign);
    if (refresh_host_reachability) (void)fmo_send_host_reachability();
    if (refresh_current) (void)fmo_send_current();
    if (refresh_station_list) {
        (void)fmo_send_pinned_list();
        (void)fmo_send_station_list();
        (void)fmo_send_active_list();
    }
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
            (void)fmo_send_user_info();
            (void)fmo_send_current();
            (void)fmo_send_pinned_list();
            (void)fmo_send_station_list();
            (void)fmo_send_active_list();
            (void)fmo_send_qso_latest();
            (void)fmo_send_host_reachability();
            fmo_refresh_known_call_count();
        }
    } else if (event_id == WEBSOCKET_EVENT_DISCONNECTED) {
        lock_media();
        if (event_client) s_media.fmo.event_connected = false;
        else s_media.fmo.station_connected = false;
        fmo_reset_call_scan_locked();
        s_media.fmo.qso_log_loading = false;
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
    fmo_reset_call_scan_locked();
    s_media.fmo.qso_log_loading = false;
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
    s_media.fmo.callsign_seen_ms = 0;
    s_media.fmo.log_page = 0;
    s_media.fmo.qso_log_loading = false;
    s_media.fmo.remote_address_grid[0] = '\0';
    s_media.fmo.remote_address_resolved_grid[0] = '\0';
    s_media.fmo.remote_address_requested_us = 0;
    memset(&s_media.fmo.remote_address, 0, sizeof(s_media.fmo.remote_address));
    fmo_reset_call_scan_locked();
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

void app_media_fmo_log_page(unsigned page)
{
    media_cmd_t *cmd = new_command(MEDIA_CMD_FMO_LOG_PAGE);
    if (cmd) {
        cmd->value = (int)page;
        (void)post_command(cmd);
    }
}

void app_media_fmo_select_station(int uid)
{
    media_cmd_t *cmd = new_command(MEDIA_CMD_FMO_SET_STATION);
    if (cmd) {
        cmd->value = uid;
        (void)post_command(cmd);
    }
}

void app_media_fmo_request_address(const char *grid)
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
        double lat = 0.0;
        double lon = 0.0;
        if (!ham_grid_to_latlon(normalized, &lat, &lon)) normalized[0] = '\0';
    }

    bool wake = false;
    lock_media();
    if (strcmp(s_media.fmo.remote_address_grid, normalized) != 0) {
        copy_text(s_media.fmo.remote_address_grid,
                  sizeof(s_media.fmo.remote_address_grid), normalized);
        s_media.fmo.remote_address_resolved_grid[0] = '\0';
        s_media.fmo.remote_address_requested_us = 0;
        memset(&s_media.fmo.remote_address, 0, sizeof(s_media.fmo.remote_address));
        wake = normalized[0] != '\0';
    } else if (normalized[0] && s_media.fmo.remote_address_requested_us == 0 &&
               !s_media.fmo.remote_address.valid) {
        wake = true;
    }
    unlock_media();
    if (wake && s_media.events) {
        xEventGroupSetBits(s_media.events, NET_FMO_ADDRESS_BIT);
    }
}

void app_media_fmo_get(app_media_fmo_t *out)
{
    if (!out) return;
    lock_media();
    *out = s_media.fmo;
    unlock_media();
}
