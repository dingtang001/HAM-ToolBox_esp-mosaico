// SPDX-License-Identifier: Apache-2.0
#include "app_media.h"

#include <ctype.h>
#include <errno.h>
#include <math.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#include "bsp/esp_mosaico.h"
#include "bsp/display.h"
#include "cJSON.h"
#include "driver/uart.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_codec_dev.h"
#include "esp_crt_bundle.h"
#include "esp_event.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_sntp.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "esp_websocket_client.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "freertos/idf_additions.h"
#include "ham_fmo.h"
#include "ham_morse.h"
#include "ham_sat.h"
#include "ham_sat_catalog.h"
#include "ham_sat_tracked.h"
#include "ham_util.h"
#include "mosaico_nand_storage.h"
#include "mosaico_module_camera.h"
#include "mosaico_module_interact.h"
#include "mbedtls/platform_util.h"
#include "nvs.h"
#include "sdkconfig.h"
#include "soc/soc_caps.h"
#include "sstv_decoder.h"
#include "sstv_encoder.h"
#include "esp_audio_simple_player.h"

static const char *TAG = "app_media";

#define AUDIO_RATE_HZ 16000
#define AUDIO_CHUNK_SAMPLES 320
#define AUDIO_BUF_SAMPLES 1024
#define MIC_CHUNK_SAMPLES 512
#define WEATHER_REFRESH_MS (15 * 60 * 1000)
#define SPACE_WEATHER_REFRESH_MS (30 * 60 * 1000)
#define SSTV_EVENT_REFRESH_MS (6 * 60 * 60 * 1000)
#define SSTV_EVENT_RETRY_MS (30 * 60 * 1000)
#define ADDRESS_RETRY_US 60000000LL
#define ADDRESS_REFRESH_SEC (24 * 60 * 60)
#define ADDRESS_RESPONSE_MAX 8192
#define CELESTRAK_ACTIVE_CSV \
    "https://celestrak.org/NORAD/elements/gp.php?GROUP=active&FORMAT=csv"
#define EPHEM_LINE_MAX 512

#define NET_ONLINE_BIT BIT0
#define NET_WEATHER_BIT BIT1
#define NET_EPHEM_BIT BIT2
#define NET_FMO_BIT BIT3
#define NET_FMO_ADDRESS_BIT BIT4
#define NET_SPACE_WEATHER_BIT BIT5
#define NET_SSTV_EVENT_BIT BIT6

typedef enum {
    MEDIA_CMD_RADIO_START = 1,
    MEDIA_CMD_RADIO_TOGGLE,
    MEDIA_CMD_RADIO_STOP,
    MEDIA_CMD_RADIO_VOLUME,
    MEDIA_CMD_CW_PLAY,
    MEDIA_CMD_CW_STOP,
    MEDIA_CMD_CW_LISTEN_ON,
    MEDIA_CMD_CW_LISTEN_OFF,
    MEDIA_CMD_CW_CLEAR,
    MEDIA_CMD_SSTV_RX_TOGGLE,
    MEDIA_CMD_SSTV_TX_START,
    MEDIA_CMD_SSTV_STOP,
    MEDIA_CMD_SSTV_CAMERA_CAPTURE,
    MEDIA_CMD_SSTV_REPLAY,
    MEDIA_CMD_FMO_RECONNECT,
    MEDIA_CMD_FMO_REFRESH_STATION,
    MEDIA_CMD_FMO_LOG_PAGE,
    MEDIA_CMD_FMO_FULL_SYNC,
    MEDIA_CMD_FMO_PRIMARY_NEXT,
    MEDIA_CMD_FMO_SET_PRIMARY,
    MEDIA_CMD_FMO_SET_STATION,
} media_cmd_type_t;

typedef struct {
    media_cmd_type_t type;
    int value;
    int tone_hz;
    int wpm;
    char text[384];
    char title[64];
} media_cmd_t;

typedef struct {
    SemaphoreHandle_t lock;
    QueueHandle_t commands;
    EventGroupHandle_t events;
    TaskHandle_t worker;
    TaskHandle_t network_worker;
    TaskHandle_t cw_task;
    TaskHandle_t sstv_task;
#if CONFIG_HAM_NMEA_UART_ENABLE
    TaskHandle_t nmea_task;
#endif
#if CONFIG_HAM_IMU_GESTURE_ENABLE || CONFIG_HAM_IMU_ORIENTATION_ENABLE
    TaskHandle_t imu_task;
#endif
    TaskHandle_t interact_task;
    QueueHandle_t cw_key_events;
    atomic_int brightness_target;
    atomic_int brightness_applied;
    atomic_bool brightness_manual;
    int ldr_level;
    int ldr_smoothed;

    app_media_network_t network;
    app_media_weather_t weather;
    ham_space_weather_t space_weather;
    app_media_address_t address;
    app_media_radio_t radio;
    app_media_cw_t cw;
    app_media_location_t nmea;
    double weather_lat;
    double weather_lon;
    double weather_alt;
    int64_t weather_requested_us;
    int64_t space_weather_requested_us;
    int64_t space_weather_updated_us;
    int64_t address_requested_us;

    esp_codec_dev_handle_t speaker;
    esp_codec_dev_handle_t microphone;
    bool speaker_open;
    bool mic_open;
    int volume;

    esp_asp_handle_t player;
    volatile bool radio_destroying;
    char radio_url[384];

    atomic_bool cw_stop;
    atomic_bool cw_clear;
    atomic_bool cw_task_running;
    char cw_text[160];
    float tone_phase;
    int16_t audio_buf[AUDIO_BUF_SAMPLES];
    ham_cw_decoder_t decoder;

    uint8_t *catalog_memory;
    size_t catalog_size;
    bool catalog_from_file;
    char ephem_line[EPHEM_LINE_MAX];
    int ephem_last_day;
    bool ephem_refreshing;
    char ephem_date[16];
    char ephem_message[64];
    ham_sat_event_t sstv_events[HAM_SAT_EVENT_MAX];
    size_t sstv_event_count;
    int64_t sstv_events_requested_us;
    int64_t sstv_events_updated_us;
    bool sstv_events_refreshing;
    bool sstv_events_attempted;
    bool wifi_started;
    bool web_started;
    httpd_handle_t web_server;
    atomic_uint radio_stream_generation;
    uint8_t *hls_segment;
    size_t hls_segment_size;
    size_t hls_segment_pos;
    uint32_t hls_last_id;
    bool hls_first;
    char hls_playlist_url[256];
    char hls_base_url[256];
    char ap_ssid[33];
    atomic_uint settings_version;
    bool sntp_started;
    bool active;

    sstv_decoder_t *sstv_decoder;
    sstv_encoder_t *sstv_encoder;
    uint8_t *sstv_camera_image;
    app_media_sstv_t sstv;
    atomic_bool sstv_stop;
    atomic_bool sstv_task_running;
    bool sstv_rx_from_waiting;
    FILE *sstv_record_file;
    uint32_t sstv_record_samples;

    app_media_fmo_t fmo;
    esp_websocket_client_handle_t fmo_event_ws[APP_MEDIA_FMO_MAX_HOSTS];
    esp_websocket_client_handle_t fmo_station_ws[APP_MEDIA_FMO_MAX_HOSTS];
    char *fmo_event_buf[APP_MEDIA_FMO_MAX_HOSTS];
    char *fmo_station_buf[APP_MEDIA_FMO_MAX_HOSTS];
    size_t fmo_event_len[APP_MEDIA_FMO_MAX_HOSTS];
    size_t fmo_station_len[APP_MEDIA_FMO_MAX_HOSTS];
    bool fmo_event_up[APP_MEDIA_FMO_MAX_HOSTS];
    bool fmo_station_up[APP_MEDIA_FMO_MAX_HOSTS];
    esp_websocket_client_handle_t fmo_audio_ws;
    int16_t *fmo_audio_ring;
    size_t fmo_audio_head, fmo_audio_tail, fmo_audio_count;
    TaskHandle_t fmo_audio_task;
    atomic_bool fmo_audio_stop;
    atomic_bool fmo_audio_running;
    uint8_t fmo_audio_carry;
    bool fmo_audio_has_carry;
    int64_t fmo_audio_last_data_us;
    bool fmo_started;
    atomic_int imu_gesture;
#if CONFIG_HAM_IMU_ORIENTATION_ENABLE
    atomic_int imu_orientation_deg;
#endif
} media_context_t;

static media_context_t s_media;

static void lock_media(void)
{
    if (s_media.lock) {
        xSemaphoreTake(s_media.lock, portMAX_DELAY);
    }
}

static void unlock_media(void)
{
    if (s_media.lock) {
        xSemaphoreGive(s_media.lock);
    }
}

static void copy_text(char *dst, size_t capacity, const char *src)
{
    if (!dst || capacity == 0) {
        return;
    }
    if (!src) {
        dst[0] = '\0';
        return;
    }
    size_t length = 0;
    while (length + 1 < capacity && src[length]) length++;
    memcpy(dst, src, length);
    dst[length] = '\0';
}

static esp_err_t post_command(media_cmd_t *cmd)
{
    if (!cmd || !s_media.active || !s_media.commands) {
        free(cmd);
        return ESP_ERR_INVALID_STATE;
    }
    if (xQueueSend(s_media.commands, &cmd, pdMS_TO_TICKS(50)) != pdTRUE) {
        free(cmd);
        return ESP_ERR_TIMEOUT;
    }
    return ESP_OK;
}

static media_cmd_t *new_command(media_cmd_type_t type)
{
    media_cmd_t *cmd = calloc(1, sizeof(*cmd));
    if (cmd) {
        cmd->type = type;
    }
    return cmd;
}

static void zero_audio_buf(size_t samples)
{
    if (samples > AUDIO_BUF_SAMPLES) {
        samples = AUDIO_BUF_SAMPLES;
    }
    memset(s_media.audio_buf, 0, samples * sizeof(s_media.audio_buf[0]));
}

static bool close_output_locked(void)
{
    if (s_media.speaker && s_media.speaker_open) {
        (void)esp_codec_dev_close(s_media.speaker);
    }
    s_media.speaker_open = false;
    return true;
}

static bool open_output_locked(int sample_rate, int bits, int channels)
{
    if (!s_media.speaker) {
        s_media.speaker = bsp_audio_codec_speaker_init();
    }
    if (!s_media.speaker) {
        return false;
    }
    close_output_locked();
    esp_codec_dev_sample_info_t info = {
        .sample_rate = sample_rate,
        .bits_per_sample = (uint8_t)bits,
        .channel = (uint8_t)channels,
        .channel_mask = 0,
    };
    if (esp_codec_dev_open(s_media.speaker, &info) != ESP_CODEC_DEV_OK) {
        return false;
    }
    s_media.speaker_open = true;
    (void)esp_codec_dev_set_out_vol(s_media.speaker, s_media.volume);
    return true;
}

static bool close_input_locked(void)
{
    if (s_media.microphone && s_media.mic_open) {
        (void)esp_codec_dev_close(s_media.microphone);
    }
    s_media.mic_open = false;
    return true;
}

static bool open_input_locked(int sample_rate)
{
    if (!s_media.microphone) {
        s_media.microphone = bsp_audio_codec_microphone_init();
    }
    if (!s_media.microphone) {
        return false;
    }
    close_input_locked();
    esp_codec_dev_sample_info_t info = {
        .sample_rate = sample_rate,
        .bits_per_sample = 16,
        .channel = 1,
        .channel_mask = 0,
    };
    if (esp_codec_dev_open(s_media.microphone, &info) != ESP_CODEC_DEV_OK) {
        return false;
    }
    s_media.mic_open = true;
    (void)esp_codec_dev_set_in_gain(s_media.microphone, 36.0f);
    return true;
}

/* ------------------------------------------------------------- Network */

#define HAM_AP_PASSWORD "hamtoolbox"

static bool wifi_password_valid(const char *password)
{
    if (!password) return false;
    const size_t length = strlen(password);
    if (length == 0) return true;
    if (length < 8 || length > 64) return false;
    for (size_t i = 0; i < length; ++i) {
        const unsigned char c = (unsigned char)password[i];
        if (length == 64) {
            if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') ||
                    (c >= 'A' && c <= 'F'))) return false;
        } else if (c < 0x20 || c > 0x7e) {
            return false;
        }
    }
    return true;
}

static bool wifi_credentials_valid(const char *ssid, const char *password)
{
    return ssid && ssid[0] && strlen(ssid) <= 32 && wifi_password_valid(password);
}

static void network_fill_sta_config(const char *ssid, const char *password,
                                    wifi_config_t *config)
{
    memset(config, 0, sizeof(*config));
    const size_t ssid_length = strlen(ssid);
    const size_t password_length = password ? strlen(password) : 0;
    memcpy(config->sta.ssid, ssid, ssid_length);
    if (password_length) memcpy(config->sta.password, password, password_length);
    config->sta.threshold.authmode = password_length ? WIFI_AUTH_WPA2_PSK : WIFI_AUTH_OPEN;
    config->sta.pmf_cfg.capable = true;
    config->sta.scan_method = WIFI_ALL_CHANNEL_SCAN;
    config->sta.sort_method = WIFI_CONNECT_AP_BY_SIGNAL;
}

static bool network_load_saved_wifi(char *ssid, size_t ssid_capacity,
                                    char *password, size_t password_capacity)
{
    if (!ssid || !password || ssid_capacity < 33 || password_capacity < 65) return false;
    nvs_handle_t nvs;
    size_t ssid_length = ssid_capacity;
    size_t password_length = password_capacity;
    ssid[0] = '\0';
    password[0] = '\0';
    esp_err_t err = nvs_open("ham", NVS_READONLY, &nvs);
    if (err == ESP_OK) {
        err = nvs_get_str(nvs, "wifi_ssid", ssid, &ssid_length);
        if (err == ESP_OK) err = nvs_get_str(nvs, "wifi_password", password, &password_length);
        nvs_close(nvs);
    }
    if (err != ESP_OK || !wifi_credentials_valid(ssid, password)) {
        mbedtls_platform_zeroize(ssid, ssid_capacity);
        mbedtls_platform_zeroize(password, password_capacity);
        return false;
    }
    return true;
}

static esp_err_t network_save_wifi(const char *ssid, const char *password)
{
    nvs_handle_t nvs;
    esp_err_t err = nvs_open("ham", NVS_READWRITE, &nvs);
    if (err != ESP_OK) return err;
    err = nvs_set_str(nvs, "wifi_ssid", ssid);
    if (err == ESP_OK) err = nvs_set_str(nvs, "wifi_password", password);
    if (err == ESP_OK) err = nvs_commit(nvs);
    nvs_close(nvs);
    return err;
}

static void network_snapshot_update(void)
{
    lock_media();
    if (s_media.network.connected) {
        wifi_ap_record_t ap;
        if (esp_wifi_sta_get_ap_info(&ap) == ESP_OK) {
            s_media.network.rssi = ap.rssi;
        }
    }
    s_media.network.time_valid = time(NULL) > 1700000000;
    unlock_media();
}

static void wifi_event_handler(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        lock_media();
        const bool configured = s_media.network.configured;
        unlock_media();
        if (configured) (void)esp_wifi_connect();
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        lock_media();
        s_media.network.connected = false;
        s_media.network.ip[0] = '\0';
        s_media.network.rssi = 0;
        const bool configured = s_media.network.configured;
        unlock_media();
        xEventGroupClearBits(s_media.events, NET_ONLINE_BIT);
        if (configured) (void)esp_wifi_connect();
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_AP_START) {
        lock_media();
        s_media.network.ap_active = true;
        unlock_media();
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        const ip_event_got_ip_t *event = data;
        lock_media();
        s_media.network.connected = true;
        snprintf(s_media.network.ip, sizeof(s_media.network.ip), IPSTR, IP2STR(&event->ip_info.ip));
        s_media.network.rssi = -55;
        unlock_media();
        xEventGroupSetBits(s_media.events, NET_ONLINE_BIT);
        ESP_LOGI(TAG, "Wi-Fi connected: %s", s_media.network.ip);
    }
}

static esp_err_t network_configure_runtime(const char *ssid, const char *password, bool persist)
{
    if (!wifi_credentials_valid(ssid, password)) return ESP_ERR_INVALID_ARG;
    if (persist) {
        const esp_err_t saved = network_save_wifi(ssid, password);
        if (saved != ESP_OK) return saved;
    }
    if (!s_media.wifi_started) return ESP_ERR_INVALID_STATE;
    wifi_config_t config;
    network_fill_sta_config(ssid, password, &config);
    const esp_err_t err = esp_wifi_set_config(WIFI_IF_STA, &config);
    mbedtls_platform_zeroize(&config, sizeof(config));
    if (err != ESP_OK) return err;
    lock_media();
    copy_text(s_media.network.ssid, sizeof(s_media.network.ssid), ssid);
    s_media.network.configured = true;
    s_media.network.connected = false;
    s_media.network.ip[0] = '\0';
    s_media.network.rssi = 0;
    unlock_media();
    xEventGroupClearBits(s_media.events, NET_ONLINE_BIT);
    return ESP_OK;
}

static void network_kick_reconnect(void)
{
    if (!s_media.wifi_started) return;
    if (esp_wifi_disconnect() != ESP_OK) (void)esp_wifi_connect();
}

static bool network_init(const char *ssid, const char *password)
{
    if (esp_netif_init() != ESP_OK || esp_event_loop_create_default() != ESP_OK) {
        return false;
    }
    if (!esp_netif_create_default_wifi_sta() || !esp_netif_create_default_wifi_ap()) {
        return false;
    }
    wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    if (esp_wifi_init(&init) != ESP_OK ||
            esp_wifi_set_storage(WIFI_STORAGE_RAM) != ESP_OK ||
            esp_wifi_set_mode(WIFI_MODE_APSTA) != ESP_OK) {
        return false;
    }
    uint8_t mac[6] = {0};
    (void)esp_read_mac(mac, ESP_MAC_WIFI_STA);
    snprintf(s_media.ap_ssid, sizeof(s_media.ap_ssid), "HAM-Toolbox-%02X%02X",
             mac[4], mac[5]);
    wifi_config_t ap = {0};
    const size_t ap_ssid_length = strlen(s_media.ap_ssid);
    memcpy(ap.ap.ssid, s_media.ap_ssid, ap_ssid_length);
    ap.ap.ssid_len = (uint8_t)ap_ssid_length;
    snprintf((char *)ap.ap.password, sizeof(ap.ap.password), "%s", HAM_AP_PASSWORD);
    ap.ap.channel = 1;
    ap.ap.authmode = WIFI_AUTH_WPA2_PSK;
    ap.ap.max_connection = 2;
    const esp_err_t ap_err = esp_wifi_set_config(WIFI_IF_AP, &ap);
    mbedtls_platform_zeroize(&ap, sizeof(ap));
    if (ap_err != ESP_OK) return false;
    if (esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, wifi_event_handler, NULL) != ESP_OK ||
            esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, wifi_event_handler, NULL) != ESP_OK) {
        return false;
    }
    const bool have_sta = wifi_credentials_valid(ssid, password);
    if (have_sta) {
        wifi_config_t config;
        network_fill_sta_config(ssid, password, &config);
        const esp_err_t sta_err = esp_wifi_set_config(WIFI_IF_STA, &config);
        mbedtls_platform_zeroize(&config, sizeof(config));
        if (sta_err != ESP_OK) return false;
    }
    lock_media();
    if (have_sta) copy_text(s_media.network.ssid, sizeof(s_media.network.ssid), ssid);
    s_media.network.configured = have_sta;
    s_media.network.ap_active = true;
    copy_text(s_media.network.ap_ssid, sizeof(s_media.network.ap_ssid), s_media.ap_ssid);
    copy_text(s_media.network.ap_ip, sizeof(s_media.network.ap_ip), "192.168.4.1");
    unlock_media();
    if (esp_wifi_start() != ESP_OK) {
        return false;
    }
    (void)esp_wifi_set_ps(WIFI_PS_NONE);
    return true;
}

static const char *weather_name(int code)
{
    if (code == 0) return "晴";
    if (code == 1 || code == 2) return "多云";
    if (code == 3) return "阴";
    if (code == 45 || code == 48) return "雾";
    if (code >= 51 && code <= 57) return "毛毛雨";
    if ((code >= 61 && code <= 67) || (code >= 80 && code <= 82)) return "雨";
    if ((code >= 71 && code <= 77) || code == 85 || code == 86) return "雪";
    if (code >= 95) return "雷暴";
    return "天气";
}

typedef struct {
    char *body;
    size_t capacity;
    size_t length;
    bool overflow;
} http_body_t;

static esp_err_t weather_http_event(esp_http_client_event_t *event)
{
    http_body_t *body = event ? event->user_data : NULL;
    if (!body || !body->body || body->capacity == 0) {
        return ESP_OK;
    }
    if (event->event_id == HTTP_EVENT_ON_DATA && event->data && event->data_len > 0) {
        size_t room = body->capacity - 1 - body->length;
        size_t take = (size_t)event->data_len < room ? (size_t)event->data_len : room;
        if (take < (size_t)event->data_len) body->overflow = true;
        memcpy(body->body + body->length, event->data, take);
        body->length += take;
        body->body[body->length] = '\0';
    }
    return ESP_OK;
}

static bool fetch_weather(double lat, double lon, app_media_weather_t *out)
{
    char url[384];
    snprintf(url, sizeof(url),
             "https://api.open-meteo.com/v1/forecast?latitude=%.4f&longitude=%.4f"
             "&current=temperature_2m,relative_humidity_2m,apparent_temperature,"
             "surface_pressure,wind_speed_10m,wind_direction_10m,weather_code&timezone=auto",
             lat, lon);
    char response[2048] = {0};
    http_body_t body = {.body = response, .capacity = sizeof(response), .length = 0};
    esp_http_client_config_t config = {
        .url = url,
        .method = HTTP_METHOD_GET,
        .timeout_ms = 12000,
        .buffer_size = 1024,
        .buffer_size_tx = 512,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .event_handler = weather_http_event,
        .user_data = &body,
    };
    esp_http_client_handle_t client = esp_http_client_init(&config);
    if (!client) {
        return false;
    }
    esp_err_t err = esp_http_client_perform(client);
    const int status = esp_http_client_get_status_code(client);
    esp_http_client_cleanup(client);
    if (err != ESP_OK || status != 200 || body.length == 0) {
        ESP_LOGW(TAG, "weather request failed: %s status=%d", esp_err_to_name(err), status);
        return false;
    }
    cJSON *root = cJSON_Parse(response);
    cJSON *current = root ? cJSON_GetObjectItem(root, "current") : NULL;
    if (!current) {
        cJSON_Delete(root);
        return false;
    }
    cJSON *temp = cJSON_GetObjectItem(current, "temperature_2m");
    if (!cJSON_IsNumber(temp)) {
        cJSON_Delete(root);
        return false;
    }
    memset(out, 0, sizeof(*out));
    out->valid = true;
    out->fresh = true;
    out->temperature_c = (float)temp->valuedouble;
    cJSON *v = cJSON_GetObjectItem(current, "apparent_temperature");
    out->apparent_c = cJSON_IsNumber(v) ? (float)v->valuedouble : out->temperature_c;
    v = cJSON_GetObjectItem(current, "relative_humidity_2m");
    out->humidity = cJSON_IsNumber(v) ? (float)v->valuedouble : 0.0f;
    v = cJSON_GetObjectItem(current, "surface_pressure");
    out->pressure_hpa = cJSON_IsNumber(v) ? (float)v->valuedouble : 0.0f;
    v = cJSON_GetObjectItem(current, "wind_speed_10m");
    out->wind_kmh = cJSON_IsNumber(v) ? (float)v->valuedouble : 0.0f;
    v = cJSON_GetObjectItem(current, "wind_direction_10m");
    out->wind_dir_deg = cJSON_IsNumber(v) ? (float)v->valuedouble : 0.0f;
    v = cJSON_GetObjectItem(current, "weather_code");
    out->weather_code = cJSON_IsNumber(v) ? v->valueint : -1;
    copy_text(out->condition, sizeof(out->condition), weather_name(out->weather_code));
    out->updated_unix = time(NULL);
    cJSON_Delete(root);
    return true;
}

static bool fetch_space_weather(ham_space_weather_t *out)
{
    char response[4096] = {0};
    http_body_t body = {
        .body = response,
        .capacity = sizeof(response),
        .length = 0,
    };
    esp_http_client_config_t config = {
        .url = "https://www.hamqsl.com/solarxml.php",
        .method = HTTP_METHOD_GET,
        .timeout_ms = 12000,
        .buffer_size = 1024,
        .buffer_size_tx = 512,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .event_handler = weather_http_event,
        .user_data = &body,
    };
    esp_http_client_handle_t client = esp_http_client_init(&config);
    if (!client) return false;
    const esp_err_t err = esp_http_client_perform(client);
    const int status = esp_http_client_get_status_code(client);
    esp_http_client_cleanup(client);
    ham_space_weather_t parsed;
    const bool ok = err == ESP_OK && status == 200 && body.length > 0 &&
                    ham_space_weather_parse_xml(response, &parsed);
    if (!ok) {
        ESP_LOGW(TAG, "space weather request failed: %s status=%d",
                 esp_err_to_name(err), status);
        return false;
    }
    parsed.updated_unix = (int64_t)time(NULL);
    parsed.fresh = true;
    *out = parsed;
    return true;
}

static void address_append_part(char *out, size_t capacity, const char *part)
{
    if (!out || capacity == 0 || !part || !part[0]) return;
    if (out[0]) {
        const char *last = out;
        for (const char *p = out; *p;) {
            const char *next = strchr(p, ' ');
            if (!next) {
                last = p;
                break;
            }
            last = p;
            p = next + 1;
        }
        if (strcmp(last, part) == 0) return;
    }
    size_t used = strlen(out);
    const size_t length = strlen(part);
    if (used && used + 1 < capacity) out[used++] = ' ';
    const size_t room = used < capacity ? capacity - used - 1 : 0;
    const size_t take = length < room ? length : room;
    if (take) memcpy(out + used, part, take);
    out[used + take] = '\0';
}

static const char *address_json_string(const cJSON *object, const char *key)
{
    if (!object || !key) return NULL;
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(object, key);
    return cJSON_IsString(item) && item->valuestring ? item->valuestring : NULL;
}

static bool parse_nominatim_address(const char *json, char *out, size_t capacity)
{
    if (!json || !out || capacity == 0) return false;
    out[0] = '\0';
    cJSON *root = cJSON_Parse(json);
    if (!cJSON_IsObject(root)) {
        cJSON_Delete(root);
        return false;
    }
    const cJSON *address = cJSON_GetObjectItemCaseSensitive(root, "address");
    if (cJSON_IsObject(address)) {
        static const char *const city_keys[] = {
            "city", "municipality", "town", "prefecture",
        };
        static const char *const district_keys[] = {
            "city_district", "district", "county", "suburb",
        };
        address_append_part(out, capacity,
                            address_json_string(address, "state"));
        const char *city = NULL;
        for (size_t i = 0; i < sizeof(city_keys) / sizeof(city_keys[0]); ++i) {
            city = address_json_string(address, city_keys[i]);
            if (city && city[0]) break;
        }
        address_append_part(out, capacity, city);
        const char *district = NULL;
        for (size_t i = 0; i < sizeof(district_keys) / sizeof(district_keys[0]); ++i) {
            district = address_json_string(address, district_keys[i]);
            if (district && district[0]) break;
        }
        address_append_part(out, capacity, district);
    }
    if (!out[0]) {
        const char *display = address_json_string(root, "display_name");
        if (display) copy_text(out, capacity, display);
    }
    cJSON_Delete(root);
    return out[0] != '\0';
}

static bool fetch_nominatim_address(double lat, double lon, app_media_address_t *out)
{
    char url[384];
    snprintf(url, sizeof(url),
             "https://nominatim.openstreetmap.org/reverse"
             "?format=jsonv2&lat=%.6f&lon=%.6f&zoom=10&addressdetails=1"
             "&accept-language=zh-CN",
             lat, lon);
    char *response = heap_caps_calloc(1, ADDRESS_RESPONSE_MAX,
                                      MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!response) response = calloc(1, ADDRESS_RESPONSE_MAX);
    if (!response) return false;
    http_body_t body = {
        .body = response,
        .capacity = ADDRESS_RESPONSE_MAX,
        .length = 0,
    };
    esp_http_client_config_t config = {
        .url = url,
        .method = HTTP_METHOD_GET,
        .timeout_ms = 12000,
        .buffer_size = 1024,
        .buffer_size_tx = 512,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .event_handler = weather_http_event,
        .user_data = &body,
    };
    esp_http_client_handle_t client = esp_http_client_init(&config);
    if (!client) {
        free(response);
        return false;
    }
    esp_http_client_set_header(client, "User-Agent", "MosaicoHAM/1.0");
    const esp_err_t err = esp_http_client_perform(client);
    const int status = esp_http_client_get_status_code(client);
    esp_http_client_cleanup(client);
    app_media_address_t parsed = {0};
    const bool ok = err == ESP_OK && status == 200 && body.length > 0 &&
                    parse_nominatim_address(response, parsed.text,
                                            sizeof(parsed.text));
    free(response);
    if (!ok) {
        ESP_LOGW(TAG, "Nominatim address request failed: %s status=%d",
                 esp_err_to_name(err), status);
        return false;
    }
    parsed.valid = true;
    parsed.lat = lat;
    parsed.lon = lon;
    parsed.updated_unix = time(NULL);
    *out = parsed;
    return true;
}

static bool fetch_address(double lat, double lon, app_media_address_t *out)
{
    char url[320];
    snprintf(url, sizeof(url),
             "https://api.bigdatacloud.net/data/reverse-geocode-client"
             "?latitude=%.5f&longitude=%.5f&localityLanguage=zh-Hans",
             lat, lon);
    char *response = calloc(1, ADDRESS_RESPONSE_MAX);
    if (!response) return false;
    http_body_t body = {
        .body = response,
        .capacity = ADDRESS_RESPONSE_MAX,
        .length = 0,
    };
    esp_http_client_config_t config = {
        .url = url,
        .method = HTTP_METHOD_GET,
        .timeout_ms = 12000,
        .buffer_size = 1024,
        .buffer_size_tx = 512,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .event_handler = weather_http_event,
        .user_data = &body,
    };
    esp_http_client_handle_t client = esp_http_client_init(&config);
    if (!client) {
        free(response);
        return false;
    }
    esp_err_t err = esp_http_client_perform(client);
    const int status = esp_http_client_get_status_code(client);
    esp_http_client_cleanup(client);

    app_media_address_t parsed = {0};
    bool ok = err == ESP_OK && status == 200 && body.length > 0 &&
              ham_geo_address_parse(response, parsed.text, sizeof(parsed.text));
    free(response);
    if (!ok) {
        ESP_LOGW(TAG, "address request failed: %s status=%d", esp_err_to_name(err), status);
        return fetch_nominatim_address(lat, lon, out);
    }
    parsed.valid = true;
    parsed.lat = lat;
    parsed.lon = lon;
    parsed.updated_unix = time(NULL);
    *out = parsed;
    return true;
}

#include "media_geo_cache.inc"

static void weather_refresh_now(void)
{
    double lat;
    double lon;
    lock_media();
    lat = s_media.weather_lat;
    lon = s_media.weather_lon;
    s_media.weather.fresh = false;
    unlock_media();
    app_media_weather_t weather;
    const bool ok = fetch_weather(lat, lon, &weather);
    if (ok) {
        lock_media();
        s_media.weather = weather;
        s_media.weather_requested_us = esp_timer_get_time();
        unlock_media();
        ESP_LOGI(TAG, "weather %.1f C, %s", weather.temperature_c, weather.condition);
    } else {
        lock_media();
        s_media.weather_requested_us = esp_timer_get_time();
        unlock_media();
    }
}

static void space_weather_refresh_now(void)
{
    lock_media();
    s_media.space_weather.fresh = false;
    unlock_media();
    ham_space_weather_t space;
    const bool ok = fetch_space_weather(&space);
    const int64_t now_us = esp_timer_get_time();
    lock_media();
    s_media.space_weather_requested_us = now_us;
    if (ok) {
        s_media.space_weather = space;
        s_media.space_weather_updated_us = now_us;
    }
    unlock_media();
    if (ok) {
        ESP_LOGI(TAG, "space weather SSN=%d F10.7=%.0f Kp=%d A=%d",
                 space.sunspots, space.solar_flux, space.k_index, space.a_index);
    }
}

static void address_refresh_now(void)
{
    double lat;
    double lon;
    lock_media();
    lat = s_media.weather_lat;
    lon = s_media.weather_lon;
    unlock_media();

    char key[GEO_CACHE_KEY_SIZE] = {0};
    snprintf(key, sizeof(key), "GPS:%.4f,%.4f", lat, lon);
    app_media_address_t cached = {0};
    bool cache_fresh = false;
    const bool cache_hit = geo_cache_lookup(key, &cached, &cache_fresh);
    if (cache_hit && cache_fresh) {
        lock_media();
        if (fabs(lat - s_media.weather_lat) <= 0.01 &&
                fabs(lon - s_media.weather_lon) <= 0.01) {
            s_media.address = cached;
        }
        s_media.address_requested_us = esp_timer_get_time();
        unlock_media();
        return;
    }

    app_media_address_t address;
    const bool ok = fetch_address(lat, lon, &address);
    if (ok) (void)geo_cache_put(key, &address);
    lock_media();
    if (fabs(lat - s_media.weather_lat) <= 0.01 &&
            fabs(lon - s_media.weather_lon) <= 0.01) {
        if (ok) s_media.address = address;
        else if (cache_hit) s_media.address = cached;
    }
    s_media.address_requested_us = esp_timer_get_time();
    unlock_media();
}

static void fmo_remote_address_refresh_now(void)
{
    char key[64] = {0};
    char grid[16];
    double lat = 0.0, lon = 0.0;
    bool has_gps = false;
    lock_media();
    copy_text(key, sizeof(key), s_media.fmo.remote_address_key);
    copy_text(grid, sizeof(grid), s_media.fmo.remote_address_grid);
    has_gps = s_media.fmo.remote_address_has_gps;
    lat = s_media.fmo.remote_address_lat;
    lon = s_media.fmo.remote_address_lon;
    unlock_media();
    if (!key[0]) return;

    app_media_address_t cached = {0};
    bool cache_fresh = false;
    const bool cache_hit = geo_cache_lookup(key, &cached, &cache_fresh);
    if (cache_hit && cache_fresh) {
        ESP_LOGI(TAG, "FMO remote address cache hit: %s", key);
        const int64_t requested_us = esp_timer_get_time();
        lock_media();
        if (strcmp(key, s_media.fmo.remote_address_key) == 0) {
            s_media.fmo.remote_address = cached;
            s_media.fmo.remote_address_requested_us = requested_us;
            copy_text(s_media.fmo.remote_address_resolved_key,
                      sizeof(s_media.fmo.remote_address_resolved_key), key);
            copy_text(s_media.fmo.remote_address_resolved_grid,
                      sizeof(s_media.fmo.remote_address_resolved_grid), grid);
        } else {
            s_media.fmo.remote_address_requested_us = 0;
        }
        unlock_media();
        return;
    }

    bool coords_ok = has_gps;
    if (cache_hit && !has_gps) {
        lat = cached.lat;
        lon = cached.lon;
        coords_ok = true;
    } else if (!has_gps) {
        coords_ok = ham_grid_to_latlon(grid, &lat, &lon);
    }
    app_media_address_t address = {0};
    const bool ok = coords_ok && fetch_address(lat, lon, &address);
    if (ok) {
        if (has_gps && grid[0]) {
            char grid_key[GEO_CACHE_KEY_SIZE] = {0};
            snprintf(grid_key, sizeof(grid_key), "GRID:%s", grid);
            (void)geo_cache_put_keys(key, grid_key, &address);
        } else {
            (void)geo_cache_put(key, &address);
        }
    }
    const int64_t requested_us = esp_timer_get_time();
    lock_media();
    if (strcmp(key, s_media.fmo.remote_address_key) == 0) {
        s_media.fmo.remote_address_requested_us = requested_us;
        copy_text(s_media.fmo.remote_address_resolved_key,
                  sizeof(s_media.fmo.remote_address_resolved_key), key);
        copy_text(s_media.fmo.remote_address_resolved_grid,
                  sizeof(s_media.fmo.remote_address_resolved_grid), grid);
        if (ok) {
            s_media.fmo.remote_address = address;
        } else if (!s_media.fmo.remote_address.valid) {
            memset(&s_media.fmo.remote_address, 0, sizeof(s_media.fmo.remote_address));
        }
    } else {
        /* A newer caller arrived while the request was in flight. Let the
         * network worker start that request immediately on the next pass. */
        s_media.fmo.remote_address_requested_us = 0;
    }
    unlock_media();
    if (ok) {
        ESP_LOGI(TAG, "FMO remote address %s: %s", key, address.text);
    } else {
        ESP_LOGW(TAG, "FMO remote address request failed: %s", key);
    }
}

#include "media_sat.inc"
#include "media_aprs.inc"
#include "media_fmo.inc"
#include "media_web.inc"
#include "media_hls.inc"

static void network_worker(void *arg)
{
    (void)arg;
    for (;;) {
        const EventBits_t bits = xEventGroupWaitBits(
            s_media.events,
            NET_ONLINE_BIT | NET_WEATHER_BIT | NET_EPHEM_BIT | NET_FMO_BIT |
                NET_FMO_ADDRESS_BIT | NET_SPACE_WEATHER_BIT | NET_SSTV_EVENT_BIT,
            pdTRUE, pdFALSE, pdMS_TO_TICKS(1000));
        if (!s_media.network.configured) {
            continue;
        }
        bool connected;
        lock_media();
        connected = s_media.network.connected;
        unlock_media();
        if (!connected) {
            continue;
        }
        if ((bits & NET_FMO_BIT) || (s_media.fmo.configured && !s_media.fmo_started)) {
            fmo_restart_clients();
        }
        if (!s_media.sntp_started) {
            esp_sntp_setoperatingmode(SNTP_OPMODE_POLL);
            esp_sntp_setservername(0, "ntp.aliyun.com");
            esp_sntp_setservername(1, "pool.ntp.org");
            esp_sntp_init();
            s_media.sntp_started = true;
        }
        network_snapshot_update();
        const time_t now = time(NULL);
        if (now <= 1700000000) {
            continue;
        }
        fmo_periodic_sync();
        const int today = (int)(now / 86400);
        bool ephem_due;
        bool sstv_events_due;
        bool weather_due;
        bool space_weather_due;
        bool address_due;
        bool fmo_address_due;
        lock_media();
        ephem_due = (bits & NET_EPHEM_BIT) || s_media.ephem_last_day != today;
        const int64_t sstv_events_elapsed_us =
            esp_timer_get_time() - s_media.sstv_events_requested_us;
        const int64_t sstv_events_age_us =
            esp_timer_get_time() - s_media.sstv_events_updated_us;
        sstv_events_due = (bits & NET_SSTV_EVENT_BIT) ||
                          !s_media.sstv_events_attempted ||
                          (s_media.sstv_events_updated_us == 0
                               ? sstv_events_elapsed_us >
                                     (int64_t)SSTV_EVENT_RETRY_MS * 1000
                               : sstv_events_age_us >
                                     (int64_t)SSTV_EVENT_REFRESH_MS * 1000);
        const int64_t elapsed_us = esp_timer_get_time() - s_media.weather_requested_us;
        const int64_t space_elapsed_us =
            esp_timer_get_time() - s_media.space_weather_requested_us;
        const int64_t space_age_us =
            esp_timer_get_time() - s_media.space_weather_updated_us;
        const int64_t address_elapsed_us = esp_timer_get_time() - s_media.address_requested_us;
        const bool address_retry_ok =
            s_media.address_requested_us == 0 || address_elapsed_us > ADDRESS_RETRY_US;
        weather_due = (bits & NET_WEATHER_BIT) || (!s_media.weather.valid && elapsed_us > 60000000LL) ||
                      elapsed_us > (int64_t)WEATHER_REFRESH_MS * 1000;
        space_weather_due = (bits & NET_SPACE_WEATHER_BIT) ||
                            (!s_media.space_weather.valid &&
                             (s_media.space_weather_requested_us == 0 ||
                              space_elapsed_us > 60000000LL)) ||
                            (s_media.space_weather.valid &&
                             space_age_us > (int64_t)SPACE_WEATHER_REFRESH_MS * 1000);
        address_due = (bits & NET_WEATHER_BIT) ||
                      (s_media.address.valid
                           ? ((now - s_media.address.updated_unix >= ADDRESS_REFRESH_SEC) &&
                              address_retry_ok)
                           : address_retry_ok);
        const int64_t fmo_address_elapsed_us =
            esp_timer_get_time() - s_media.fmo.remote_address_requested_us;
        const bool fmo_remote_ready =
            s_media.fmo.remote_address.valid &&
            strcmp(s_media.fmo.remote_address_key,
                   s_media.fmo.remote_address_resolved_key) == 0 &&
            now - s_media.fmo.remote_address.updated_unix < ADDRESS_REFRESH_SEC;
        fmo_address_due = s_media.fmo.remote_address_key[0] && !fmo_remote_ready &&
                          (s_media.fmo.remote_address_requested_us == 0 ||
                           fmo_address_elapsed_us > ADDRESS_RETRY_US);
        unlock_media();
        if (sstv_events_due) {
            sat_events_refresh_now();
        }
        if (ephem_due) {
            ephemeris_refresh_now();
        }
        if (weather_due) {
            weather_refresh_now();
        }
        if (space_weather_due) {
            space_weather_refresh_now();
        }
        if (address_due) {
            address_refresh_now();
        }
        if (fmo_address_due) {
            fmo_remote_address_refresh_now();
        }
        vTaskDelay(pdMS_TO_TICKS(200));
    }
}

/* ---------------------------------------------------------- Radio/CW */

static int radio_output_cb(uint8_t *data, int size, void *ctx)
{
    media_context_t *media = ctx;
    if (!data || size <= 0 || !media) {
        return 0;
    }
    lock_media();
    if (media->speaker && media->speaker_open && media->radio.active) {
        (void)esp_codec_dev_write(media->speaker, data, size);
    }
    unlock_media();
    return 0;
}

static int radio_event_cb(esp_asp_event_pkt_t *packet, void *ctx)
{
    media_context_t *media = ctx;
    if (!media || !packet || media->radio_destroying) {
        return 0;
    }
    if (packet->type == ESP_ASP_EVENT_TYPE_MUSIC_INFO && packet->payload) {
        esp_asp_music_info_t info;
        memcpy(&info, packet->payload, sizeof(info));
        lock_media();
        const bool opened = info.sample_rate > 0 && info.channels > 0 && info.bits > 0 &&
                            open_output_locked(info.sample_rate, info.bits, info.channels);
        media->radio.loading = false;
        media->radio.error = !opened;
        media->radio.active = opened;
        copy_text(media->radio.message, sizeof(media->radio.message),
                  opened ? "正在播放网络音频流" : "扬声器打开失败");
        unlock_media();
    } else if (packet->type == ESP_ASP_EVENT_TYPE_STATE && packet->payload) {
        esp_asp_state_t state = ESP_ASP_STATE_NONE;
        memcpy(&state, packet->payload, sizeof(state));
        lock_media();
        if (state == ESP_ASP_STATE_RUNNING) {
            media->radio.loading = false;
            media->radio.paused = false;
            media->radio.error = false;
            media->radio.active = true;
            copy_text(media->radio.message, sizeof(media->radio.message), "正在播放网络音频流");
        } else if (state == ESP_ASP_STATE_PAUSED) {
            media->radio.paused = true;
            copy_text(media->radio.message, sizeof(media->radio.message), "已暂停");
        } else if (state == ESP_ASP_STATE_ERROR) {
            media->radio.active = false;
            media->radio.loading = false;
            media->radio.paused = false;
            media->radio.error = true;
            copy_text(media->radio.message, sizeof(media->radio.message),
                      "音频流停止：请检查 URL 或网络");
        } else if (state == ESP_ASP_STATE_STOPPED || state == ESP_ASP_STATE_FINISHED) {
            media->radio.active = false;
            media->radio.loading = false;
            media->radio.paused = false;
            copy_text(media->radio.message, sizeof(media->radio.message),
                      state == ESP_ASP_STATE_FINISHED ? "播放结束" : "已停止");
        }
        unlock_media();
    }
    return 0;
}

static void radio_destroy_player(void)
{
    atomic_fetch_add(&s_media.radio_stream_generation, 1);
    s_media.radio_destroying = true;
    if (s_media.player) {
        esp_asp_state_t state = ESP_ASP_STATE_NONE;
        if (esp_audio_simple_player_get_state(s_media.player, &state) == ESP_GMF_ERR_OK &&
                (state == ESP_ASP_STATE_RUNNING || state == ESP_ASP_STATE_PAUSED)) {
            (void)esp_audio_simple_player_stop(s_media.player);
        }
        (void)esp_audio_simple_player_destroy(s_media.player);
        s_media.player = NULL;
    }
    s_media.radio_destroying = false;
    lock_media();
    close_output_locked();
    s_media.radio.active = false;
    s_media.radio.paused = false;
    s_media.radio.loading = false;
    unlock_media();
}

static bool radio_start_now(const char *url, const char *title)
{
    if (!url || !url[0]) {
        return false;
    }
    radio_destroy_player();
    lock_media();
    copy_text(s_media.radio_url, sizeof(s_media.radio_url), url);
    copy_text(s_media.radio.title, sizeof(s_media.radio.title),
              title && title[0] ? title : "自定义电台");
    copy_text(s_media.radio.message, sizeof(s_media.radio.message), "正在连接音频流…");
    s_media.radio.active = true;
    s_media.radio.loading = true;
    s_media.radio.paused = false;
    s_media.radio.error = false;
    unlock_media();
    const bool hls = strstr(url, ".m3u8") != NULL;
    if (hls && !radio_hls_prepare(url)) {
        lock_media();
        s_media.radio.active = false;
        s_media.radio.loading = false;
        s_media.radio.error = true;
        copy_text(s_media.radio.message, sizeof(s_media.radio.message), "HLS 电台初始化失败");
        unlock_media();
        return false;
    }
    esp_asp_cfg_t config = {
        .in = {.cb = hls ? radio_stream_read_cb : NULL, .user_ctx = &s_media},
        .out = {.cb = radio_output_cb, .user_ctx = &s_media},
        .task_prio = 5,
        .task_stack = 8192,
        .task_core = 0,
        .task_stack_in_ext = true,
    };
    esp_gmf_err_t err = esp_audio_simple_player_new(&config, &s_media.player);
    if (err == ESP_GMF_ERR_OK) {
        err = esp_audio_simple_player_set_event(s_media.player, radio_event_cb, &s_media);
    }
    if (err == ESP_GMF_ERR_OK) {
        err = esp_audio_simple_player_run(s_media.player,
                                          hls ? "raw://radio/stream.ts" : url, NULL);
    }
    if (err != ESP_GMF_ERR_OK) {
        ESP_LOGW(TAG, "radio start failed: %d", (int)err);
        radio_destroy_player();
        lock_media();
        s_media.radio.error = true;
        copy_text(s_media.radio.message, sizeof(s_media.radio.message),
                  "无法打开音频流，请检查 URL 与网络");
        unlock_media();
        return false;
    }
    return true;
}

static void stop_cw_task(void)
{
    if (s_media.cw_task) {
        atomic_store(&s_media.cw_stop, true);
        for (int i = 0; i < 60 && s_media.cw_task; ++i) {
            vTaskDelay(pdMS_TO_TICKS(10));
        }
    }
}

static bool write_audio_locked(const int16_t *samples, size_t count)
{
    if (!s_media.speaker || !s_media.speaker_open) {
        return false;
    }
    return esp_codec_dev_write(s_media.speaker, (void *)samples, count * sizeof(*samples)) == ESP_CODEC_DEV_OK;
}

static bool emit_tone(int tone_hz, int duration_ms)
{
    const int total = (int)((int64_t)AUDIO_RATE_HZ * duration_ms / 1000);
    int done = 0;
    while (done < total && !atomic_load(&s_media.cw_stop)) {
        int count = total - done;
        if (count > AUDIO_CHUNK_SAMPLES) {
            count = AUDIO_CHUNK_SAMPLES;
        }
        for (int i = 0; i < count; ++i) {
            const int index = done + i;
            float envelope = 1.0f;
            if (index < 80) {
                envelope = (float)index / 80.0f;
            } else if (index > total - 80) {
                envelope = (float)(total - index) / 80.0f;
                if (envelope < 0.0f) envelope = 0.0f;
            }
            s_media.audio_buf[i] = (int16_t)(sinf(s_media.tone_phase) * envelope * 11500.0f);
            s_media.tone_phase += 2.0f * 3.14159265358979323846f * (float)tone_hz / AUDIO_RATE_HZ;
            if (s_media.tone_phase > 2.0f * 3.14159265358979323846f) {
                s_media.tone_phase -= 2.0f * 3.14159265358979323846f;
            }
        }
        lock_media();
        write_audio_locked(s_media.audio_buf, (size_t)count);
        unlock_media();
        done += count;
    }
    return !atomic_load(&s_media.cw_stop);
}

static bool emit_silence(int duration_ms)
{
    const int total = (int)((int64_t)AUDIO_RATE_HZ * duration_ms / 1000);
    int done = 0;
    while (done < total && !atomic_load(&s_media.cw_stop)) {
        int count = total - done;
        if (count > AUDIO_CHUNK_SAMPLES) {
            count = AUDIO_CHUNK_SAMPLES;
        }
        zero_audio_buf((size_t)count);
        lock_media();
        write_audio_locked(s_media.audio_buf, (size_t)count);
        unlock_media();
        done += count;
    }
    return !atomic_load(&s_media.cw_stop);
}

static void cw_tone_task(void *arg)
{
    (void)arg;
    lock_media();
    const bool opened = open_output_locked(AUDIO_RATE_HZ, 16, 1);
    s_media.cw.playing_tone = opened;
    copy_text(s_media.cw.status, sizeof(s_media.cw.status),
              opened ? "正在发报" : "扬声器不可用");
    const int tone_hz = s_media.cw.tone_hz;
    const int wpm = s_media.cw.wpm;
    unlock_media();
    if (opened) {
        const int unit_ms = 1200 / (wpm > 0 ? wpm : 20);
        bool active_text = false;
        for (const char *p = s_media.cw_text; *p && !atomic_load(&s_media.cw_stop); ++p) {
            if (*p == ' ') {
                active_text = false;
                if (!emit_silence(unit_ms * 7)) break;
                continue;
            }
            const char *code = ham_morse_code(*p);
            if (!code) {
                continue;
            }
            if (active_text && !emit_silence(unit_ms * 2)) break;
            active_text = true;
            for (const char *symbol = code; *symbol && !atomic_load(&s_media.cw_stop); ++symbol) {
                const int mark_ms = *symbol == '-' ? unit_ms * 3 : unit_ms;
                if (!emit_tone(tone_hz, mark_ms)) break;
                if (!emit_silence(unit_ms)) break;
            }
        }
        if (!atomic_load(&s_media.cw_stop)) {
            (void)emit_silence(unit_ms * 7);
        }
    }
    lock_media();
    close_output_locked();
    s_media.cw.playing_tone = false;
    copy_text(s_media.cw.status, sizeof(s_media.cw.status),
              atomic_load(&s_media.cw_stop) ? "发报已停止" : "发报完成");
    unlock_media();
    atomic_store(&s_media.cw_task_running, false);
    s_media.cw_task = NULL;
    vTaskDelete(NULL);
}

static void cw_listen_task(void *arg)
{
    (void)arg;
    lock_media();
    const bool opened = open_input_locked(AUDIO_RATE_HZ);
    const int tone_hz = s_media.cw.tone_hz;
    if (opened) {
        ham_cw_decoder_init(&s_media.decoder, AUDIO_RATE_HZ, (float)tone_hz);
    }
    s_media.cw.listening = opened;
    s_media.cw.playing_tone = false;
    copy_text(s_media.cw.status, sizeof(s_media.cw.status),
              opened ? "正在监听麦克风…" : "麦克风不可用");
    unlock_media();
    uint32_t updates = 0;
    while (opened && !atomic_load(&s_media.cw_stop)) {
        if (atomic_exchange(&s_media.cw_clear, false)) {
            lock_media();
            ham_cw_decoder_init(&s_media.decoder, AUDIO_RATE_HZ, (float)tone_hz);
            s_media.cw.decoded[0] = '\0';
            unlock_media();
        }
        int got = 0;
        lock_media();
        if (s_media.microphone && s_media.mic_open) {
            got = esp_codec_dev_read(s_media.microphone, s_media.audio_buf,
                                     MIC_CHUNK_SAMPLES * sizeof(int16_t));
        }
        ham_cw_decoder_feed(&s_media.decoder, s_media.audio_buf, MIC_CHUNK_SAMPLES);
        if (++updates % 3 == 0) {
            double sum = 0.0;
            for (int i = 0; i < MIC_CHUNK_SAMPLES; ++i) {
                const double x = (double)s_media.audio_buf[i] / 32768.0;
                sum += x * x;
            }
            s_media.cw.input_level = (float)sqrt(sum / MIC_CHUNK_SAMPLES);
            copy_text(s_media.cw.decoded, sizeof(s_media.cw.decoded), s_media.decoder.output);
            if (s_media.decoder.marks > 0) {
                snprintf(s_media.cw.status, sizeof(s_media.cw.status), "监听中 · %u WPM · 信号 %s",
                         (unsigned)ham_cw_decoder_wpm(&s_media.decoder),
                         s_media.cw.input_level > 0.01f ? "正常" : "等待音频");
            }
        }
        unlock_media();
        if (got <= 0) {
            vTaskDelay(pdMS_TO_TICKS(10));
        }
    }
    lock_media();
    close_input_locked();
    s_media.cw.listening = false;
    s_media.cw.input_level = 0.0f;
    copy_text(s_media.cw.status, sizeof(s_media.cw.status), "监听已停止");
    unlock_media();
    atomic_store(&s_media.cw_task_running, false);
    s_media.cw_task = NULL;
    vTaskDelete(NULL);
}

#include "media_sstv.inc"
#include "media_imu.inc"
#include "media_cw_keys.inc"

static void handle_command(media_cmd_t *cmd)
{
    switch (cmd->type) {
    case MEDIA_CMD_RADIO_START:
        stop_cw_task();
        stop_sstv_task();
        (void)radio_start_now(cmd->text, cmd->title);
        break;
    case MEDIA_CMD_RADIO_TOGGLE:
        stop_cw_task();
        stop_sstv_task();
        if (s_media.player) {
            esp_asp_state_t state = ESP_ASP_STATE_NONE;
            if (esp_audio_simple_player_get_state(s_media.player, &state) == ESP_GMF_ERR_OK) {
                if (state == ESP_ASP_STATE_RUNNING) {
                    (void)esp_audio_simple_player_pause(s_media.player);
                } else if (state == ESP_ASP_STATE_PAUSED) {
                    (void)esp_audio_simple_player_resume(s_media.player);
                }
            }
        } else if (s_media.radio_url[0]) {
            (void)radio_start_now(s_media.radio_url, s_media.radio.title);
        }
        break;
    case MEDIA_CMD_RADIO_STOP:
        radio_destroy_player();
        lock_media();
        copy_text(s_media.radio.message, sizeof(s_media.radio.message), "已停止");
        unlock_media();
        break;
    case MEDIA_CMD_RADIO_VOLUME:
        lock_media();
        s_media.volume = cmd->value;
        s_media.radio.volume = cmd->value;
        if (s_media.speaker && s_media.speaker_open) {
            (void)esp_codec_dev_set_out_vol(s_media.speaker, cmd->value);
        }
        unlock_media();
        break;
    case MEDIA_CMD_CW_PLAY:
        stop_cw_task();
        stop_sstv_task();
        radio_destroy_player();
        lock_media();
        copy_text(s_media.cw_text, sizeof(s_media.cw_text), cmd->text);
        s_media.cw.tone_hz = cmd->tone_hz;
        s_media.cw.wpm = cmd->wpm;
        s_media.cw.playing_tone = true;
        s_media.cw.listening = false;
        copy_text(s_media.cw.status, sizeof(s_media.cw.status), "准备发报…");
        atomic_store(&s_media.cw_stop, false);
        atomic_store(&s_media.cw_task_running, true);
        const BaseType_t created = xTaskCreate(cw_tone_task, "cw_tone", 4096, NULL, 5, &s_media.cw_task);
        if (created != pdPASS) {
            s_media.cw_task = NULL;
            s_media.cw.playing_tone = false;
            atomic_store(&s_media.cw_task_running, false);
            copy_text(s_media.cw.status, sizeof(s_media.cw.status), "电码任务创建失败");
        }
        unlock_media();
        break;
    case MEDIA_CMD_CW_STOP:
    case MEDIA_CMD_CW_LISTEN_OFF:
        atomic_store(&s_media.cw_stop, true);
        break;
    case MEDIA_CMD_CW_LISTEN_ON:
        stop_cw_task();
        stop_sstv_task();
        radio_destroy_player();
        lock_media();
        s_media.cw.tone_hz = cmd->tone_hz;
        s_media.cw.playing_tone = false;
        s_media.cw.listening = true;
        s_media.cw.decoded[0] = '\0';
        copy_text(s_media.cw.status, sizeof(s_media.cw.status), "正在打开麦克风…");
        atomic_store(&s_media.cw_stop, false);
        atomic_store(&s_media.cw_clear, false);
        atomic_store(&s_media.cw_task_running, true);
        const BaseType_t listen_created = xTaskCreate(cw_listen_task, "cw_listen", 6144,
                                               NULL, 5, &s_media.cw_task);
        if (listen_created != pdPASS) {
            s_media.cw_task = NULL;
            s_media.cw.listening = false;
            atomic_store(&s_media.cw_task_running, false);
            copy_text(s_media.cw.status, sizeof(s_media.cw.status), "监听任务创建失败");
        }
        unlock_media();
        break;
    case MEDIA_CMD_CW_CLEAR:
        atomic_store(&s_media.cw_clear, true);
        lock_media();
        s_media.cw.decoded[0] = '\0';
        unlock_media();
        break;
    case MEDIA_CMD_SSTV_RX_TOGGLE:
        if (s_media.sstv.receiving) {
            media_sstv_stop();
        } else {
            media_sstv_start_rx();
        }
        break;
    case MEDIA_CMD_SSTV_TX_START:
        media_sstv_start_tx();
        break;
    case MEDIA_CMD_SSTV_STOP:
        media_sstv_stop();
        break;
    case MEDIA_CMD_SSTV_CAMERA_CAPTURE:
        sstv_wait_stopped();
        (void)sstv_capture_camera();
        break;
    case MEDIA_CMD_SSTV_REPLAY:
        media_sstv_start_replay();
        break;
    case MEDIA_CMD_FMO_RECONNECT:
        fmo_restart_clients();
        break;
    case MEDIA_CMD_FMO_REFRESH_STATION:
        {
            int primary = 0;
            lock_media();
            primary = s_media.fmo.primary_index;
            unlock_media();
            (void)fmo_send_current(primary);
            (void)fmo_send_pinned_list(primary);
            (void)fmo_send_station_list(primary);
            (void)fmo_send_active_list(primary);
        }
        fmo_refresh_known_call_count();
        break;
    case MEDIA_CMD_FMO_LOG_PAGE:
        if (cmd->value >= 0) {
            lock_media();
            s_media.fmo.log_page = (uint32_t)cmd->value;
            s_media.fmo.qso_log_loading = false;
            fmo_local_render_page_locked();
            unlock_media();
        }
        break;
    case MEDIA_CMD_FMO_FULL_SYNC:
        fmo_queue_full_sync_all();
        break;
    case MEDIA_CMD_FMO_PRIMARY_NEXT:
        fmo_cycle_primary_now();
        break;
    case MEDIA_CMD_FMO_SET_PRIMARY:
        fmo_set_primary_now(cmd->value);
        break;
    case MEDIA_CMD_FMO_SET_STATION:
        if (cmd->value >= 0) {
            int primary = 0;
            lock_media();
            primary = s_media.fmo.primary_index;
            unlock_media();
            (void)fmo_send_set_station(primary, cmd->value);
        }
        break;
    }
}

static void media_worker(void *arg)
{
    (void)arg;
    for (;;) {
        media_cmd_t *cmd = NULL;
        if (xQueueReceive(s_media.commands, &cmd, portMAX_DELAY) == pdTRUE && cmd) {
            handle_command(cmd);
            free(cmd);
        }
    }
}

/* -------------------------------------------------------------- NMEA */

#if CONFIG_HAM_NMEA_UART_ENABLE
static bool nmea_field(const char *line, int wanted, char *out, size_t capacity)
{
    if (!line || !out || capacity == 0) return false;
    int field = 0;
    const char *start = line;
    while (*start) {
        const char *end = strchr(start, ',');
        if (!end) end = start + strlen(start);
        if (field == wanted) {
            size_t len = (size_t)(end - start);
            if (len >= capacity) return false;
            memcpy(out, start, len);
            out[len] = '\0';
            return true;
        }
        if (*end == '\0') break;
        field++;
        start = end + 1;
    }
    return false;
}

static double nmea_coordinate(const char *value, const char *hemisphere)
{
    if (!value || !value[0] || !hemisphere || !hemisphere[0]) return NAN;
    const double raw = strtod(value, NULL);
    const double degrees = floor(raw / 100.0);
    const double minutes = raw - degrees * 100.0;
    double out = degrees + minutes / 60.0;
    if (hemisphere[0] == 'S' || hemisphere[0] == 'W') out = -out;
    return out;
}

static void nmea_worker(void *arg)
{
    (void)arg;
    const uart_port_t port = (uart_port_t)CONFIG_HAM_NMEA_UART_PORT;
    const uart_config_t config = {
        .baud_rate = CONFIG_HAM_NMEA_UART_BAUD,
        .data_bits = UART_DATA_8_BITS,
        .parity = UART_PARITY_DISABLE,
        .stop_bits = UART_STOP_BITS_1,
        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
        .source_clk = UART_SCLK_DEFAULT,
    };
    if (uart_driver_install(port, 1024, 0, 0, NULL, 0) != ESP_OK ||
            uart_param_config(port, &config) != ESP_OK ||
            uart_set_pin(port, CONFIG_HAM_NMEA_UART_TX_GPIO, CONFIG_HAM_NMEA_UART_RX_GPIO,
                         UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE) != ESP_OK) {
        while (true) vTaskDelay(pdMS_TO_TICKS(1000));
    }
    char line[128];
    size_t used = 0;
    uint8_t byte;
    for (;;) {
        const int got = uart_read_bytes(port, &byte, 1, pdMS_TO_TICKS(100));
        if (got <= 0) continue;
        if (byte == '\r') continue;
        if (byte == '\n') {
            line[used] = '\0';
            used = 0;
            const bool rmc = strncmp(line, "$GPRMC,", 7) == 0 || strncmp(line, "$GNRMC,", 7) == 0;
            const bool gga = strncmp(line, "$GPGGA,", 7) == 0 || strncmp(line, "$GNGGA,", 7) == 0;
            if (rmc || gga) {
                char lat_s[20], ns[4], lon_s[24], ew[6], status[6], sats_s[8], alt_s[16];
                bool valid = false;
                double alt = NAN;
                int sats = 0;
                if (rmc) {
                    valid = nmea_field(line, 2, status, sizeof(status)) && status[0] == 'A' &&
                            nmea_field(line, 3, lat_s, sizeof(lat_s)) &&
                            nmea_field(line, 4, ns, sizeof(ns)) &&
                            nmea_field(line, 5, lon_s, sizeof(lon_s)) &&
                            nmea_field(line, 6, ew, sizeof(ew));
                } else {
                    valid = nmea_field(line, 6, status, sizeof(status)) && atoi(status) > 0 &&
                            nmea_field(line, 2, lat_s, sizeof(lat_s)) &&
                            nmea_field(line, 3, ns, sizeof(ns)) &&
                            nmea_field(line, 4, lon_s, sizeof(lon_s)) &&
                            nmea_field(line, 5, ew, sizeof(ew));
                    if (nmea_field(line, 7, sats_s, sizeof(sats_s))) sats = atoi(sats_s);
                    if (nmea_field(line, 9, alt_s, sizeof(alt_s))) alt = strtod(alt_s, NULL);
                }
                if (valid) {
                    const double lat = nmea_coordinate(lat_s, ns);
                    const double lon = nmea_coordinate(lon_s, ew);
                    if (isfinite(lat) && isfinite(lon)) {
                        lock_media();
                        s_media.nmea.valid = true;
                        s_media.nmea.lat = lat;
                        s_media.nmea.lon = lon;
                        if (isfinite(alt)) s_media.nmea.alt_m = alt;
                        if (sats > 0) s_media.nmea.satellites = sats;
                        copy_text(s_media.nmea.source, sizeof(s_media.nmea.source), "NMEA");
                        unlock_media();
                    }
                }
            }
        } else if (used + 1 < sizeof(line)) {
            line[used++] = (char)byte;
        } else {
            used = 0;
        }
    }
}
#endif

/* ------------------------------------------------------------- Public */

esp_err_t app_media_start(const char *wifi_ssid, const char *wifi_password)
{
    if (s_media.active) return ESP_OK;
    memset(&s_media, 0, sizeof(s_media));
    s_media.lock = xSemaphoreCreateMutex();
    s_media.commands = xQueueCreate(8, sizeof(media_cmd_t *));
    s_media.events = xEventGroupCreate();
    if (!s_media.lock || !s_media.commands || !s_media.events) return ESP_ERR_NO_MEM;
    s_media.cw_key_events = xQueueCreate(16, sizeof(uint8_t));
    atomic_init(&s_media.cw_stop, true);
    atomic_init(&s_media.cw_clear, false);
    atomic_init(&s_media.cw_task_running, false);
    atomic_init(&s_media.sstv_stop, true);
    atomic_init(&s_media.sstv_task_running, false);
    atomic_init(&s_media.imu_gesture, 0);
#if CONFIG_HAM_IMU_ORIENTATION_ENABLE
    atomic_init(&s_media.imu_orientation_deg, -1);
#endif
    atomic_init(&s_media.settings_version, 0);
    atomic_init(&s_media.radio_stream_generation, 0);
    atomic_init(&s_media.brightness_target, 60);
    atomic_init(&s_media.brightness_applied, 60);
    atomic_init(&s_media.brightness_manual, false);
    s_media.volume = 65;
    s_media.weather_lat = 45.8038;
    s_media.weather_lon = 126.5349;
    s_media.weather_alt = 150.0;
    s_media.radio.volume = 65;
    copy_text(s_media.cw.status, sizeof(s_media.cw.status), "未开始");
    s_media.sstv_decoder = heap_caps_calloc(1, sizeof(*s_media.sstv_decoder),
                                            MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    s_media.sstv_encoder = heap_caps_calloc(1, sizeof(*s_media.sstv_encoder),
                                            MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    s_media.sstv_camera_image = heap_caps_calloc(1, SSTV_BYTES,
                                                 MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!s_media.sstv_decoder) s_media.sstv_decoder = calloc(1, sizeof(*s_media.sstv_decoder));
    if (!s_media.sstv_encoder) s_media.sstv_encoder = calloc(1, sizeof(*s_media.sstv_encoder));
    if (!s_media.sstv_camera_image) s_media.sstv_camera_image = calloc(1, SSTV_BYTES);
    copy_text(s_media.sstv.status, sizeof(s_media.sstv.status), "Robot36 · 等待操作");
    s_media.fmo.audio_muted = true;
    copy_text(s_media.fmo.audio_status, sizeof(s_media.fmo.audio_status),
              "FMO 语音默认静音");
    for (int i = 0; i < APP_MEDIA_FMO_MAX_HOSTS; ++i) {
        s_media.fmo_event_buf[i] = heap_caps_calloc(1, 2048,
                                                    MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!s_media.fmo_event_buf[i]) s_media.fmo_event_buf[i] = calloc(1, 2048);
        s_media.fmo_station_buf[i] = heap_caps_calloc(1, 4096,
                                                      MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!s_media.fmo_station_buf[i]) s_media.fmo_station_buf[i] = calloc(1, 4096);
    }
    s_media.fmo_audio_ring = heap_caps_calloc(FMO_AUDIO_RING_SAMPLES,
                                              sizeof(s_media.fmo_audio_ring[0]),
                                              MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!s_media.fmo_audio_ring)
        s_media.fmo_audio_ring = calloc(FMO_AUDIO_RING_SAMPLES,
                                        sizeof(s_media.fmo_audio_ring[0]));
    atomic_init(&s_media.fmo_audio_stop, false);
    atomic_init(&s_media.fmo_audio_running, false);
    fmo_load_saved_host();
    fmo_local_logs_load();
    (void)fmo_store_start();
    geo_cache_init();
    (void)aprs_reach_start();
    (void)fmo_map_start();
    (void)load_sat_catalog();
    sat_events_load();
    s_media.active = true;
    if (xTaskCreate(media_worker, "media_worker", 8192, NULL, 4, &s_media.worker) != pdPASS) {
        s_media.active = false;
        return ESP_ERR_NO_MEM;
    }
    if (s_media.fmo_audio_ring) {
        (void)xTaskCreate(fmo_audio_task, "fmo_audio", 4096, NULL, 3,
                          &s_media.fmo_audio_task);
    }
    char selected_ssid[33] = {0};
    char selected_password[65] = {0};
    if (!network_load_saved_wifi(selected_ssid, sizeof(selected_ssid),
                                 selected_password, sizeof(selected_password)) &&
            wifi_credentials_valid(wifi_ssid, wifi_password)) {
        copy_text(selected_ssid, sizeof(selected_ssid), wifi_ssid);
        copy_text(selected_password, sizeof(selected_password), wifi_password);
    }
    s_media.wifi_started = network_init(selected_ssid[0] ? selected_ssid : NULL,
                                        selected_ssid[0] ? selected_password : NULL);
    mbedtls_platform_zeroize(selected_password, sizeof(selected_password));
    mbedtls_platform_zeroize(selected_ssid, sizeof(selected_ssid));
    if (s_media.wifi_started) {
        (void)web_server_start();
        if (xTaskCreate(network_worker, "ham_network", 8192, NULL, 3, &s_media.network_worker) != pdPASS) {
            ESP_LOGW(TAG, "network worker allocation failed; UI remains available");
        }
    }
#if CONFIG_HAM_NMEA_UART_ENABLE
    if (xTaskCreate(nmea_worker, "nmea_uart", 4096, NULL, 4, &s_media.nmea_task) != pdPASS) {
        ESP_LOGW(TAG, "NMEA task allocation failed");
    }
#endif
#if CONFIG_HAM_IMU_GESTURE_ENABLE || CONFIG_HAM_IMU_ORIENTATION_ENABLE
    if (xTaskCreate(imu_task, "imu", 4096, NULL, 4, &s_media.imu_task) != pdPASS) {
        ESP_LOGW(TAG, "IMU task allocation failed");
    }
#endif
    if (s_media.cw_key_events &&
            xTaskCreate(interact_worker, "cw_keys", 3072, NULL, 4, &s_media.interact_task) != pdPASS) {
        ESP_LOGW(TAG, "Interaction CW key task allocation failed");
    }
    ESP_LOGI(TAG, "media service ready (wifi=%d, ephem-day=%d)",
             s_media.wifi_started, s_media.ephem_last_day);
    return ESP_OK;
}

uint32_t app_media_settings_version(void)
{
    return atomic_load(&s_media.settings_version);
}

bool app_media_cw_key_pop(uint8_t *event)
{
    if (!event || !s_media.cw_key_events) return false;
    return xQueueReceive(s_media.cw_key_events, event, 0) == pdTRUE;
}

void app_media_cw_key_clear(void)
{
    if (s_media.cw_key_events) xQueueReset(s_media.cw_key_events);
}

int app_media_brightness_get(bool *automatic)
{
    if (automatic) *automatic = !atomic_load(&s_media.brightness_manual);
    return atomic_load(&s_media.brightness_applied);
}

void app_media_brightness_step(int delta)
{
    int current = atomic_load(&s_media.brightness_target);
    if (current < 0) current = atomic_load(&s_media.brightness_applied);
    current += delta;
    if (current < 5) current = 5;
    if (current > 100) current = 100;
    atomic_store(&s_media.brightness_manual, true);
    atomic_store(&s_media.brightness_target, current);
}

bool app_media_brightness_apply(void)
{
    const int target = atomic_load(&s_media.brightness_target);
    const int applied = atomic_load(&s_media.brightness_applied);
    if (target < 0 || target > 100 || target == applied) return false;
    if (bsp_display_brightness_set(target) != ESP_OK) return false;
    atomic_store(&s_media.brightness_applied, target);
    return true;
}

void app_media_network_get(app_media_network_t *out)
{
    if (!out) return;
    lock_media();
    *out = s_media.network;
    out->time_valid = time(NULL) > 1700000000;
    unlock_media();
}

void app_media_weather_get(app_media_weather_t *out)
{
    if (!out) return;
    lock_media();
    *out = s_media.weather;
    out->fresh = out->valid && (esp_timer_get_time() - s_media.weather_requested_us) < 1800000000LL;
    unlock_media();
}

void app_media_weather_refresh(void)
{
    if (s_media.events) xEventGroupSetBits(s_media.events, NET_WEATHER_BIT);
}

void app_media_space_weather_get(ham_space_weather_t *out)
{
    if (!out) return;
    lock_media();
    *out = s_media.space_weather;
    out->fresh = out->valid && s_media.space_weather_updated_us != 0 &&
                 (esp_timer_get_time() - s_media.space_weather_updated_us) <
                     (int64_t)SPACE_WEATHER_REFRESH_MS * 1000;
    unlock_media();
}

void app_media_space_weather_refresh(void)
{
    if (s_media.events) xEventGroupSetBits(s_media.events, NET_SPACE_WEATHER_BIT);
}

void app_media_set_weather_location(double lat, double lon, double alt_m)
{
    lock_media();
    const bool moved = fabs(lat - s_media.weather_lat) > 0.01 ||
                       fabs(lon - s_media.weather_lon) > 0.01;
    s_media.weather_lat = lat;
    s_media.weather_lon = lon;
    s_media.weather_alt = alt_m;
    if (moved) {
        s_media.weather.valid = false;
        s_media.address.valid = false;
        s_media.address_requested_us = 0;
    }
    unlock_media();
    if (moved && s_media.events) xEventGroupSetBits(s_media.events, NET_WEATHER_BIT);
}

void app_media_location_get(app_media_location_t *out)
{
    if (!out) return;
    lock_media();
    *out = s_media.nmea;
    unlock_media();
}

void app_media_address_get(app_media_address_t *out)
{
    if (!out) return;
    lock_media();
    *out = s_media.address;
    unlock_media();
}

void app_media_ephemeris_get(app_media_ephemeris_t *out)
{
    if (!out) return;
    lock_media();
    out->refreshing = s_media.ephem_refreshing;
    copy_text(out->date, sizeof(out->date), s_media.ephem_date);
    copy_text(out->message, sizeof(out->message), s_media.ephem_message);
    unlock_media();
}

void app_media_ephemeris_refresh(void)
{
    if (s_media.events) xEventGroupSetBits(s_media.events, NET_EPHEM_BIT);
}

bool app_media_radio_play(const char *url, const char *title)
{
    if (!url || !url[0] || strlen(url) >= 380) return false;
    media_cmd_t *cmd = new_command(MEDIA_CMD_RADIO_START);
    if (!cmd) return false;
    copy_text(cmd->text, sizeof(cmd->text), url);
    copy_text(cmd->title, sizeof(cmd->title), title ? title : "");
    return post_command(cmd) == ESP_OK;
}

void app_media_radio_toggle(void)
{
    media_cmd_t *cmd = new_command(MEDIA_CMD_RADIO_TOGGLE);
    if (cmd) (void)post_command(cmd);
}

void app_media_radio_stop(void)
{
    media_cmd_t *cmd = new_command(MEDIA_CMD_RADIO_STOP);
    if (cmd) (void)post_command(cmd);
}

void app_media_radio_set_volume(int volume_percent)
{
    if (volume_percent < 0) volume_percent = 0;
    if (volume_percent > 100) volume_percent = 100;
    media_cmd_t *cmd = new_command(MEDIA_CMD_RADIO_VOLUME);
    if (cmd) {
        cmd->value = volume_percent;
        (void)post_command(cmd);
    }
}

void app_media_radio_get(app_media_radio_t *out)
{
    if (!out) return;
    lock_media();
    *out = s_media.radio;
    unlock_media();
}

bool app_media_cw_play(const char *text, int tone_hz, int wpm)
{
    if (!text || !text[0] || strlen(text) >= 156) return false;
    media_cmd_t *cmd = new_command(MEDIA_CMD_CW_PLAY);
    if (!cmd) return false;
    copy_text(cmd->text, sizeof(cmd->text), text);
    cmd->tone_hz = tone_hz;
    cmd->wpm = wpm;
    return post_command(cmd) == ESP_OK;
}

void app_media_cw_stop_tone(void)
{
    media_cmd_t *cmd = new_command(MEDIA_CMD_CW_STOP);
    if (cmd) (void)post_command(cmd);
}

bool app_media_cw_listen(bool enable, int tone_hz)
{
    media_cmd_t *cmd = new_command(enable ? MEDIA_CMD_CW_LISTEN_ON : MEDIA_CMD_CW_LISTEN_OFF);
    if (!cmd) return false;
    cmd->tone_hz = tone_hz;
    return post_command(cmd) == ESP_OK;
}

void app_media_cw_clear(void)
{
    media_cmd_t *cmd = new_command(MEDIA_CMD_CW_CLEAR);
    if (cmd) (void)post_command(cmd);
}

void app_media_cw_get(app_media_cw_t *out)
{
    if (!out) return;
    lock_media();
    *out = s_media.cw;
    unlock_media();
}
