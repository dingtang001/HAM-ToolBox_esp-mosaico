// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef ESP_PLATFORM
#include "esp_err.h"
#else
#include "esp_gsp.h"
#endif
#include "ham_fmo.h"
#include "ham_sat_catalog.h"
#include "ham_sat_event.h"
#include "ham_shortwave.h"

#define APP_MEDIA_FMO_MAX_HOSTS 4

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    bool configured;
    bool connected;
    bool ap_active;
    char ssid[33];
    char ip[16];
    char ap_ssid[33];
    char ap_ip[16];
    int rssi;
    bool time_valid;
} app_media_network_t;

typedef struct {
    bool valid;
    bool fresh;
    float temperature_c;
    float apparent_c;
    float humidity;
    float pressure_hpa;
    float wind_kmh;
    float wind_dir_deg;
    int weather_code;
    char condition[20];
    int64_t updated_unix;
} app_media_weather_t;

typedef struct {
    bool active;
    bool paused;
    bool loading;
    bool error;
    int volume;
    char title[64];
    char message[128];
} app_media_radio_t;

typedef struct {
    bool listening;
    bool playing_tone;
    int tone_hz;
    int wpm;
    float input_level;
    char decoded[192];
    char status[96];
} app_media_cw_t;

typedef struct {
    bool valid;
    double lat;
    double lon;
    double alt_m;
    int satellites;
    char source[12];
} app_media_location_t;

typedef struct {
    bool valid;
    double lat;
    double lon;
    int64_t updated_unix;
    char text[128];
} app_media_address_t;

typedef struct {
    bool refreshing;
    char date[16];
    char message[64];
} app_media_ephemeris_t;

typedef struct {
    size_t event_count;
    size_t auto_count;
    bool refreshing;
    bool attempted;
    bool updated;
} app_media_sstv_schedule_t;

typedef struct {
    bool receiving;
    bool transmitting;
    bool has_image;
    bool recording;
    bool has_recording;
    bool camera_available;
    bool camera_ready;
    bool camera_source;
    int progress;
    int decoder_status;
    uint32_t recording_ms;
    char status[96];
} app_media_sstv_t;

typedef struct {
    bool configured;
    bool event_connected;
    bool station_connected;
    bool qso_log_loading;
    uint32_t log_page;
    uint32_t qso_local_count;
    int64_t callsign_seen_ms;
    char host[192];
    char hosts[APP_MEDIA_FMO_MAX_HOSTS][40];
    uint8_t host_count;
    uint8_t primary_index;
    char primary_host[40];
    char status[96];
    char qso_sync_status[96];
    bool audio_connected;
    bool audio_muted;
    char audio_status[48];
    char remote_address_grid[16];
    char remote_address_resolved_grid[16];
    char remote_address_key[64];
    char remote_address_resolved_key[64];
    bool remote_address_has_gps;
    double remote_address_lat;
    double remote_address_lon;
    int64_t remote_address_requested_us;
    app_media_address_t remote_address;
    ham_fmo_view_t view;
} app_media_fmo_t;

/** Start Wi-Fi/NTP/weather, media workers, and optional NMEA UART. Call once. */
esp_err_t app_media_start(const char *wifi_ssid, const char *wifi_password);

/** Increments whenever the LAN configuration page saves tool settings. */
uint32_t app_media_settings_version(void);

void app_media_network_get(app_media_network_t *out);
void app_media_weather_get(app_media_weather_t *out);
void app_media_weather_refresh(void);
void app_media_space_weather_get(ham_space_weather_t *out);
void app_media_space_weather_refresh(void);
void app_media_set_weather_location(double lat, double lon, double alt_m);
void app_media_location_get(app_media_location_t *out);
void app_media_address_get(app_media_address_t *out);
void app_media_ephemeris_get(app_media_ephemeris_t *out);
void app_media_ephemeris_refresh(void);
size_t app_media_sat_count(void);
bool app_media_sat_at(size_t index, ham_sat_gp_t *out);
bool app_media_sat_find(uint32_t norad, ham_sat_gp_t *out);
size_t app_media_sat_search(const char *query, size_t offset, ham_sat_gp_t *out,
                            size_t max_results, size_t *total_matches);
/** Satellites active in an announced SSTV transmission window. */
size_t app_media_sat_auto_tracked(uint32_t *ids, size_t max_ids);
void app_media_sstv_schedule_get(app_media_sstv_schedule_t *out);

/** Queue an online audio stream URL ending in .mp3/.aac/.m4a/.wav, or toggle/stop. */
bool app_media_radio_play(const char *url, const char *title);
void app_media_radio_toggle(void);
void app_media_radio_stop(void);
void app_media_radio_set_volume(int volume_percent);
void app_media_radio_get(app_media_radio_t *out);

/** Queue CW tone playback or live microphone decoding; all calls are non-blocking. */
bool app_media_cw_play(const char *text, int tone_hz, int wpm);
void app_media_cw_stop_tone(void);
bool app_media_cw_listen(bool enable, int tone_hz);
void app_media_cw_clear(void);
void app_media_cw_get(app_media_cw_t *out);
/** Mechanical interaction keys: 1 = dot (left key), 2 = dash (right key). */
bool app_media_cw_key_pop(uint8_t *event);
void app_media_cw_key_clear(void);

void app_media_sstv_get(app_media_sstv_t *out);
bool app_media_sstv_start_rx(void);
void app_media_sstv_stop_rx(void);
bool app_media_sstv_start_tx(void);
void app_media_sstv_stop_tx(void);
const uint8_t *app_media_sstv_pixels(void);
const uint8_t *app_media_sstv_active_pixels(void);
bool app_media_sstv_camera_capture(void);
bool app_media_sstv_replay(void);

void app_media_fmo_get(app_media_fmo_t *out);
void app_media_fmo_set_host(const char *host);
void app_media_fmo_reconnect(void);
void app_media_fmo_refresh_station(void);
void app_media_fmo_log_page(unsigned page);
void app_media_fmo_sync_all(void);
void app_media_fmo_cycle_primary(void);
void app_media_fmo_set_primary(int index);
void app_media_fmo_audio_set_muted(bool muted);
void app_media_fmo_select_station(int uid);
/** Asynchronously resolve the reverse-geocoded address for a remote FMO
 * Maidenhead locator. Repeated calls with the same locator are cached. */
void app_media_fmo_request_address(const char *grid);
void app_media_fmo_request_location(const char *grid, bool has_gps,
                                    double lat, double lon);

/** Display brightness: automatic LDR mode by default, manual via +/- steps. */
int app_media_brightness_get(bool *automatic);
void app_media_brightness_step(int delta);
/** Apply a pending brightness target to the panel. Call only from the GSP/UI
 * timer thread so CO5300 commands stay serialized with display updates. */
bool app_media_brightness_apply(void);

/** Consume one pending IMU page gesture: -1 left, +1 right, -2 up, +2 down.
 * Returns false when no gesture is pending. */
bool app_media_gesture_get(int *direction);

/** Read the latest stable display rotation (0/90/180/270 degrees) derived
 * from BMI270 gravity. Returns false until orientation is available. */
bool app_media_orientation_get(int *clockwise_degrees);

#ifdef __cplusplus
}
#endif
