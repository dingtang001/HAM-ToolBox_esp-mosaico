// SPDX-License-Identifier: Apache-2.0
#include "app_ham.h"

#include <ctype.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "app_media.h"
#ifdef ESP_PLATFORM
#include "app_display.h"
#endif
#include "bundle_gsp.h"
#include "fmo_china_map.h"
#include "ham_exam.h"
#include "ham_fmo.h"
#include "ham_morse.h"
#include "ham_sat.h"
#include "ham_sat_catalog.h"
#include "ham_sat_tracked.h"
#include "ham_settings.h"
#include "ham_shortwave.h"
#include "ham_util.h"
#include "sstv_decoder.h"

#ifdef ESP_PLATFORM
#include "esp_log.h"
#include "esp_timer.h"
#include "nvs.h"
static const char *TAG = "app_ham";
#endif

#define TICK_MS 500
#define TRANSITION_MS 220
#define TRANSITION_STEP_MS 16
#define TRANSITION_STEPS 14
#define TRACKED_MAX HAM_SAT_TRACKED_MAX
#define SEARCH_PAGE_SIZE 5
#define SAT_LIST_PAGE_SIZE 5
#define SAT_ORBIT_MAX_VISIBLE 8
#define SAT_ORBIT_POINTS 48
#define FMO_QTH_VIEW_WIDTH 286
#define FMO_QTH_PADDING_X 14
#define FMO_POPUP_ADDRESS_VIEW_WIDTH 424
#define FMO_POPUP_ADDRESS_FONT_SIZE 28
#define MENU_SCROLL_BOTTOM (-114)
#define MENU_SCROLL_STEP 120
#define EXAM_MAGIC 0x48455831u

#define COLOR_BG 0x08131Bu
#define COLOR_CARD 0x11232Fu
#define COLOR_TEXT 0xF2F7F8u
#define COLOR_MUTED 0x8EA7B5u
#define COLOR_AMBER 0xFFB454u
#define COLOR_TEAL 0x51D6C4u
#define COLOR_RED 0xFF7A6Bu
#define COLOR_GREEN 0x8CDF77u
#define COLOR_BLUE 0x66B8FFu
#define COLOR_DIM 0x24394Au
#define COLOR_YELLOW 0xFFD43Bu

enum {
    PG_HOME = 0, PG_MENU, PG_RADIO, PG_SETTINGS, PG_EXAM, PG_EXAM_QUIZ,
    PG_SHORTWAVE, PG_CW, PG_SAT, PG_SAT_LIST, PG_SAT_DETAIL, PG_SAT_SEARCH,
    PG_SSTV, PG_FMO, PG_KEYBOARD,
    PG_CW_KEYBOARD, PG_SHORTWAVE_DETAIL, PG_FMO_SERVERS, PG_FMO_HOSTS, PG_FMO_LOGS,
    PG_WEATHER_DETAIL, PG_ABOUT, PG_COUNT
};
enum { KB_URL = 0, KB_CW, KB_SAT_SEARCH, KB_FMO_HOST };
enum { FMO_PICKER_FAVORITES = 0, FMO_PICKER_ACTIVE, FMO_PICKER_ALL };

typedef esp_gsp_err_t (*ham_vis_fn_t)(esp_gsp_handle_t, bool);
typedef esp_gsp_err_t (*ham_text_fn_t)(esp_gsp_handle_t, const char *);
typedef esp_gsp_err_t (*ham_rgb_fn_t)(esp_gsp_handle_t, uint32_t);

static const ham_vis_fn_t s_page_vis[PG_COUNT] = {
    gsp_ham_toolbox_pg_home_set_visible, gsp_ham_toolbox_pg_menu_set_visible,
    gsp_ham_toolbox_pg_radio_set_visible, gsp_ham_toolbox_pg_settings_set_visible,
    gsp_ham_toolbox_pg_exam_set_visible, gsp_ham_toolbox_pg_exam_quiz_set_visible,
    gsp_ham_toolbox_pg_shortwave_set_visible, gsp_ham_toolbox_pg_cw_set_visible,
    gsp_ham_toolbox_pg_sat_set_visible, gsp_ham_toolbox_pg_sat_list_set_visible,
    gsp_ham_toolbox_pg_sat_detail_set_visible, gsp_ham_toolbox_pg_sat_search_set_visible,
    gsp_ham_toolbox_pg_sstv_set_visible, gsp_ham_toolbox_pg_fmo_set_visible,
    gsp_ham_toolbox_pg_keyboard_set_visible, gsp_ham_toolbox_pg_cw_keyboard_set_visible,
    gsp_ham_toolbox_pg_shortwave_detail_set_visible,
    gsp_ham_toolbox_pg_fmo_servers_set_visible, gsp_ham_toolbox_pg_fmo_hosts_set_visible,
    gsp_ham_toolbox_pg_fmo_logs_set_visible,
    gsp_ham_toolbox_pg_weather_detail_set_visible,
    gsp_ham_toolbox_pg_about_set_visible,
};

static const gsp_component_key_t s_page_keys[PG_COUNT] = {
    GSP_HAM_TOOLBOX_OBJ_KEY_PG_HOME, GSP_HAM_TOOLBOX_OBJ_KEY_PG_MENU,
    GSP_HAM_TOOLBOX_OBJ_KEY_PG_RADIO, GSP_HAM_TOOLBOX_OBJ_KEY_PG_SETTINGS,
    GSP_HAM_TOOLBOX_OBJ_KEY_PG_EXAM, GSP_HAM_TOOLBOX_OBJ_KEY_PG_EXAM_QUIZ,
    GSP_HAM_TOOLBOX_OBJ_KEY_PG_SHORTWAVE, GSP_HAM_TOOLBOX_OBJ_KEY_PG_CW,
    GSP_HAM_TOOLBOX_OBJ_KEY_PG_SAT, GSP_HAM_TOOLBOX_OBJ_KEY_PG_SAT_LIST,
    GSP_HAM_TOOLBOX_OBJ_KEY_PG_SAT_DETAIL, GSP_HAM_TOOLBOX_OBJ_KEY_PG_SAT_SEARCH,
    GSP_HAM_TOOLBOX_OBJ_KEY_PG_SSTV, GSP_HAM_TOOLBOX_OBJ_KEY_PG_FMO,
    GSP_HAM_TOOLBOX_OBJ_KEY_PG_KEYBOARD, GSP_HAM_TOOLBOX_OBJ_KEY_PG_CW_KEYBOARD,
    GSP_HAM_TOOLBOX_OBJ_KEY_PG_SHORTWAVE_DETAIL,
    GSP_HAM_TOOLBOX_OBJ_KEY_PG_FMO_SERVERS, GSP_HAM_TOOLBOX_OBJ_KEY_PG_FMO_HOSTS,
    GSP_HAM_TOOLBOX_OBJ_KEY_PG_FMO_LOGS,
    GSP_HAM_TOOLBOX_OBJ_KEY_PG_WEATHER_DETAIL,
    GSP_HAM_TOOLBOX_OBJ_KEY_PG_ABOUT,
};

static const unsigned s_page_ring[] = {
    PG_HOME, PG_MENU, PG_SETTINGS, PG_EXAM,
    PG_SHORTWAVE, PG_CW, PG_SAT, PG_SSTV, PG_FMO,
};

typedef struct {
    uint32_t magic, index[3], total[3], correct[3], best[3];
} stored_exam_t;
typedef struct { ham_text_fn_t fn; char value[192]; } text_cache_t;
typedef struct { ham_rgb_fn_t fn; uint32_t value; } color_cache_t;

typedef struct {
    uint32_t norad;
    unsigned tracked_index;
    int64_t aos_unix;
    float max_elevation_deg;
    bool valid;
    bool overhead;
    char name[28];
} sat_pass_row_t;

typedef struct {
    float x[SAT_ORBIT_POINTS];
    float y[SAT_ORBIT_POINTS];
    uint8_t front[SAT_ORBIT_POINTS];
    float cur_x, cur_y;
    bool cur_front;
    bool valid;
    bool selected;
    bool overhead;
} sat_orbit_trace_t;

struct app_ham {
    esp_gsp_handle_t ui;
    void *timer;
    void *transition_timer;
    void *orientation_timer;
    int display_rotation;
    unsigned page, keyboard_origin, ticks;
    unsigned transition_from, transition_to;
    int transition_dx, transition_dy;
    unsigned transition_step;
    bool transitioning;
    int pending_gesture;
    esp_gsp_err_t last_error;
    text_cache_t tcache[96];
    unsigned tcache_count;
    color_cache_t ccache[32];
    unsigned ccache_count;

    ham_settings_t settings;
    uint32_t settings_version;
    stored_exam_t exam_saved;
    uint32_t tracked[TRACKED_MAX];
    unsigned tracked_count, sat_selected, sat_recalc_ticks;
    bool sat_dirty, sat_gp_valid, sat_pos_valid;
    ham_sat_gp_t sat_gp;
    ham_sat_position_t sat_pos;
    ham_sat_pass_t passes[3];
    unsigned pass_count;
    sat_pass_row_t sat_rows[TRACKED_MAX];
    sat_orbit_trace_t sat_orbits[SAT_ORBIT_MAX_VISIBLE];
    unsigned sat_row_count, sat_list_page, sat_search_origin;
    unsigned sat_orbit_trace_count;
    double sat_view_lat, sat_view_lon, sat_view_alt;

    int exam_bank, exam_mode, session_answered, session_correct;
    unsigned selected_mask;
    bool answered, answer_correct, question_valid;
    ham_exam_question_t question;
    char prompt_wrapped[900], prompt_compact[900], option_wrapped[420], exam_notice[112];
    unsigned prompt_lines;
    bool prompt_compact_needed;

    unsigned sw_selected, sw_page;
    unsigned fmo_server_page, fmo_log_page;
    char fmo_notice[96];
    int pending_volume_steps, pending_brightness_steps, pending_fmo_page_delta;
    int pending_fmo_volume_percent;
    int pending_sat_page_delta;
    int pending_nav_swipe;
    int menu_scroll_offset, pending_menu_scroll;
    bool touch_down, touch_swipe_handled;
    int32_t touch_start_x, touch_start_y;
    char cw_text[160], cw_code[1024];
    bool cw_digit_mode;
    int cw_key_last, cw_key_cycle, cw_key_pos;
    unsigned cw_key_tick;
    char cw_notice[128];
    int kb_target, kb_charset;
    char kb_buf[240];
    char radio_current_title[64], radio_current_url[300];
    int home_wifi_icon;
    double service_lat, service_lon, service_alt;
    bool service_location_valid, service_nmea;
    char fmo_qth_text[128];
    unsigned fmo_qth_scroll_limit, fmo_qth_scroll_x, fmo_qth_scroll_pause;
    char fmo_popup_address_text[128];
    unsigned fmo_popup_address_scroll_limit, fmo_popup_address_scroll_pause;
    int32_t fmo_popup_address_x, fmo_popup_address_center_x;
    char fmo_popup_call_text[24];
    char fmo_popup_dismissed_call[24];
    int fmo_compass_sector;
    uint32_t fmo_voice_last_tap_ms;
    bool fmo_popup_visible, fmo_server_popup_open;
    bool fmo_map_valid, fmo_map_was_visible;
    float fmo_map_my_lat, fmo_map_my_lon, fmo_map_peer_lat, fmo_map_peer_lon;
    unsigned fmo_picker_tab;
    int fmo_host_slot;
    void *fmo_scroll_timer;
    int search_offset;
    size_t search_total;
    ham_sat_gp_t search_results[SEARCH_PAGE_SIZE];
    char search_query[80];
    bool search_ran;

#ifndef ESP_PLATFORM
    app_media_network_t sim_network;
    app_media_weather_t sim_weather;
    ham_space_weather_t sim_space_weather;
    app_media_radio_t sim_radio;
    app_media_cw_t sim_cw;
    app_media_sstv_t sim_sstv;
    app_media_fmo_t sim_fmo;
    app_media_location_t sim_location;
    char sim_fmo_host[64];
    unsigned sim_radio_ticks, sim_cw_ticks, sim_sstv_ticks, sim_fmo_ticks;
    uint8_t sim_sstv_image[SSTV_BYTES];
#endif
};

typedef struct {
    const char *title;
    const char *url;
} radio_station_t;

static const radio_station_t s_cnr_presets[3] = {
    {"中国之声", "http://ngcdn001.cnr.cn/live/zgzs/index.m3u8"},
    {"经济之声", "http://ngcdn002.cnr.cn/live/jjzs/index.m3u8"},
    {"音乐之声", "http://ngcdn003.cnr.cn/live/yyzs/index.m3u8"},
};

static const radio_station_t s_city_presets[4][3] = {
    {
        {"哈尔滨综合", "http://lhttp.qingting.fm/live/20077/64k.mp3"},
        {"哈尔滨交通", "http://lhttp.qingting.fm/live/838/64k.mp3"},
        {"哈尔滨音乐", "http://lhttp.qingting.fm/live/839/64k.mp3"},
    },
    {
        {"北京新闻", "http://lhttp.qingting.fm/live/339/64k.mp3"},
        {"北京交通", "http://lhttp.qingting.fm/live/336/64k.mp3"},
        {"北京音乐", "http://lhttp.qingting.fm/live/332/64k.mp3"},
    },
    {
        {"上海新闻", "http://lhttp.qingting.fm/live/270/64k.mp3"},
        {"上海交通", "http://lhttp.qingting.fm/live/266/64k.mp3"},
        {"上海经典音乐", "http://lhttp.qingting.fm/live/267/64k.mp3"},
    },
    {
        {"广州新闻", "http://lhttp.qingting.fm/live/4848/64k.mp3"},
        {"广州交通", "http://lhttp.qingting.fm/live/4955/64k.mp3"},
        {"广州汽车音乐", "http://lhttp.qingting.fm/live/20192/64k.mp3"},
    },
};
static const char *const s_charsets[4] = {
    "abcdefghijklmnopqrstuvwxyz ._-",
    "ABCDEFGHIJKLMNOPQRSTUVWXYZ ._-",
    "0123456789.:/_-?=&+@#%,;~()[]!",
    ".-_: /?&=+@#%,;!'\"()[]*$^|<>~",
};
static const char *const s_charset_names[4] = {"小写", "大写", "数字", "符号"};

static void remember_error(struct app_ham *s, esp_gsp_err_t err)
{
    if (err != ESP_GSP_OK) s->last_error = err;
}

static void copy_text(char *dst, size_t capacity, const char *src)
{
    if (!dst || capacity == 0) return;
    if (!src) {
        dst[0] = '\0';
        return;
    }
    size_t length = 0;
    while (length + 1 < capacity && src[length]) {
        dst[length] = src[length];
        length++;
    }
    dst[length] = '\0';
}

static esp_gsp_err_t set_text_cached(struct app_ham *s, ham_text_fn_t fn, const char *text)
{
    if (!fn) return ESP_GSP_ERR_INVALID_ARG;
    char value[192];
    copy_text(value, sizeof(value), text);
    for (unsigned i = 0; i < s->tcache_count; ++i) {
        if (s->tcache[i].fn == fn) {
            if (strcmp(s->tcache[i].value, value) == 0) return ESP_GSP_OK;
            const esp_gsp_err_t err = fn(s->ui, value);
            if (err == ESP_GSP_OK) copy_text(s->tcache[i].value, sizeof(s->tcache[i].value), value);
            else remember_error(s, err);
            return err;
        }
    }
    const esp_gsp_err_t err = fn(s->ui, value);
    if (err == ESP_GSP_OK && s->tcache_count < 96) {
        s->tcache[s->tcache_count].fn = fn;
        copy_text(s->tcache[s->tcache_count].value, sizeof(s->tcache[s->tcache_count].value), value);
        s->tcache_count++;
    } else {
        remember_error(s, err);
    }
    return err;
}

static esp_gsp_err_t set_color_cached(struct app_ham *s, ham_rgb_fn_t fn, uint32_t rgb)
{
    if (!fn) return ESP_GSP_ERR_INVALID_ARG;
    for (unsigned i = 0; i < s->ccache_count; ++i) {
        if (s->ccache[i].fn == fn) {
            if (s->ccache[i].value == rgb) return ESP_GSP_OK;
            const esp_gsp_err_t err = fn(s->ui, rgb);
            if (err == ESP_GSP_OK) s->ccache[i].value = rgb;
            else remember_error(s, err);
            return err;
        }
    }
    const esp_gsp_err_t err = fn(s->ui, rgb);
    if (err == ESP_GSP_OK && s->ccache_count < 32) {
        s->ccache[s->ccache_count].fn = fn;
        s->ccache[s->ccache_count].value = rgb;
        s->ccache_count++;
    } else {
        remember_error(s, err);
    }
    return err;
}

static void default_settings(ham_settings_t *settings)
{
    memset(settings, 0, sizeof(*settings));
    settings->lat = 45.8038;
    settings->lon = 126.5349;
    settings->alt_m = 150.0;
    settings->timezone_hours = 8.0f;
    settings->volume = 65;
    settings->tone_hz = 700;
    settings->wpm = 20;
}

static void default_exam(stored_exam_t *saved)
{
    memset(saved, 0, sizeof(*saved));
    saved->magic = EXAM_MAGIC;
}

static void default_tracked(struct app_ham *s)
{
    memset(s->tracked, 0, sizeof(s->tracked));
    s->tracked_count = ham_sat_tracked_defaults(s->tracked);
}

static void settings_load(struct app_ham *s)
{
    default_settings(&s->settings);
#ifdef ESP_PLATFORM
    nvs_handle_t nvs;
    stored_ham_settings_t stored;
    size_t length = sizeof(stored);
    if (nvs_open("ham", NVS_READONLY, &nvs) == ESP_OK) {
        if (nvs_get_blob(nvs, "settings", &stored, &length) == ESP_OK &&
                stored.magic == HAM_SETTINGS_MAGIC && stored.settings.volume >= 0 &&
                stored.settings.volume <= 100 && stored.settings.tone_hz >= 400 &&
                stored.settings.tone_hz <= 1200 && stored.settings.wpm >= 8 &&
                stored.settings.wpm <= 35) {
            s->settings = stored.settings;
            s->settings.lat = ham_clamp_lat(s->settings.lat);
            s->settings.lon = ham_clamp_lon(s->settings.lon);
            s->settings.alt_m = ham_clamp_alt(s->settings.alt_m);
            s->settings.timezone_hours = ham_clamp_timezone(s->settings.timezone_hours);
        }
        nvs_close(nvs);
    }
#endif
}

static void settings_save(struct app_ham *s)
{
#ifdef ESP_PLATFORM
    nvs_handle_t nvs;
    if (nvs_open("ham", NVS_READWRITE, &nvs) == ESP_OK) {
        const stored_ham_settings_t stored = {.magic = HAM_SETTINGS_MAGIC, .settings = s->settings};
        if (nvs_set_blob(nvs, "settings", &stored, sizeof(stored)) != ESP_OK ||
                nvs_commit(nvs) != ESP_OK) remember_error(s, ESP_GSP_FAIL);
        nvs_close(nvs);
    }
#endif
}

static void exam_load(struct app_ham *s)
{
    default_exam(&s->exam_saved);
#ifdef ESP_PLATFORM
    nvs_handle_t nvs;
    stored_exam_t stored;
    size_t length = sizeof(stored);
    if (nvs_open("ham", NVS_READONLY, &nvs) == ESP_OK) {
        if (nvs_get_blob(nvs, "exam", &stored, &length) == ESP_OK && stored.magic == EXAM_MAGIC)
            s->exam_saved = stored;
        nvs_close(nvs);
    }
#endif
}

static void exam_save(struct app_ham *s)
{
#ifdef ESP_PLATFORM
    nvs_handle_t nvs;
    if (nvs_open("ham", NVS_READWRITE, &nvs) == ESP_OK) {
        (void)nvs_set_blob(nvs, "exam", &s->exam_saved, sizeof(s->exam_saved));
        (void)nvs_commit(nvs);
        nvs_close(nvs);
    }
#endif
}

static void tracked_load(struct app_ham *s)
{
    default_tracked(s);
#ifdef ESP_PLATFORM
    nvs_handle_t nvs;
    ham_sat_tracked_storage_t stored;
    size_t length = sizeof(stored);
    if (nvs_open("ham", NVS_READONLY, &nvs) == ESP_OK) {
        if (nvs_get_blob(nvs, "tracked", &stored, &length) == ESP_OK &&
                length == sizeof(stored) &&
                stored.magic == HAM_SAT_TRACKED_MAGIC &&
                stored.count <= TRACKED_MAX) {
            s->tracked_count = stored.count;
            memcpy(s->tracked, stored.ids, sizeof(s->tracked));
        }
        nvs_close(nvs);
    }
#endif
}

static void tracked_save(struct app_ham *s)
{
#ifdef ESP_PLATFORM
    nvs_handle_t nvs;
    if (nvs_open("ham", NVS_READWRITE, &nvs) == ESP_OK) {
        ham_sat_tracked_storage_t stored = {
            .magic = HAM_SAT_TRACKED_MAGIC,
            .count = s->tracked_count,
        };
        memcpy(stored.ids, s->tracked, sizeof(stored.ids));
        (void)nvs_set_blob(nvs, "tracked", &stored, sizeof(stored));
        (void)nvs_commit(nvs);
        nvs_close(nvs);
    }
#endif
}

#ifndef ESP_PLATFORM
static void host_make_sstv_pattern(uint8_t *pixels)
{
    for (unsigned y = 0; y < SSTV_HEIGHT; ++y) {
        for (unsigned x = 0; x < SSTV_WIDTH; ++x) {
            uint16_t color;
            if (x < 8 || x >= SSTV_WIDTH - 8 || y < 8 || y >= SSTV_HEIGHT - 8) color = 0x56D9;
            else if (y < 28) color = 0x08C3;
            else if (y < 125) {
                static const uint16_t bars[] = {0xFFFF, 0xFFE0, 0x07FF, 0x07E0, 0xF81F, 0xF800, 0x001F};
                color = bars[(x - 8) / 43 < 7 ? (x - 8) / 43 : 6];
            } else if (y >= 164 && y < 212) {
                color = ((x / 20 + y / 16) & 1u) ? 0xFDAA : 0x08C3;
            } else {
                color = (uint16_t)(((30 + (int)x / 3) << 11 & 0xF800) |
                                   ((50 + (int)y / 2) << 5 & 0x07E0) | 0x0018);
            }
            pixels[y * SSTV_WIDTH * 2 + x * 2] = (uint8_t)(color & 0xFF);
            pixels[y * SSTV_WIDTH * 2 + x * 2 + 1] = (uint8_t)(color >> 8);
        }
    }
}

static void host_sim_init(struct app_ham *s)
{
    s->sim_network = (app_media_network_t){
        .configured = true, .connected = true, .ssid = "HAM Simulator",
        .ip = "127.0.0.1", .rssi = -42, .time_valid = true,
    };
    s->sim_weather = (app_media_weather_t){
        .valid = true, .fresh = true, .temperature_c = 18.0f, .apparent_c = 17.0f,
        .humidity = 62.0f, .pressure_hpa = 1016.0f, .wind_kmh = 9.0f, .wind_dir_deg = 135.0f,
        .weather_code = 2,
    };
    copy_text(s->sim_weather.condition, sizeof(s->sim_weather.condition), "多云");
    s->sim_space_weather = (ham_space_weather_t){
        .valid = true, .fresh = true, .sunspots = 95, .solar_flux = 111.0f,
        .a_index = 26, .k_index = 3, .solar_wind_km_s = 589.7f,
        .magnetic_field_nt = -5.6f,
        .hf_day = {0, 2, 1, 0}, .hf_night = {1, 2, 1, 0},
        .updated_unix = (int64_t)time(NULL),
    };
    copy_text(s->sim_space_weather.xray, sizeof(s->sim_space_weather.xray), "B8.5");
    copy_text(s->sim_space_weather.geomag, sizeof(s->sim_space_weather.geomag), "UNSETTLD");
    s->sim_fmo.audio_muted = true;
    copy_text(s->sim_fmo.audio_status, sizeof(s->sim_fmo.audio_status),
              "模拟 FMO 语音默认静音");
    s->sim_radio.volume = s->settings.volume;
    copy_text(s->sim_radio.message, sizeof(s->sim_radio.message), "未播放");
    s->sim_cw.tone_hz = s->settings.tone_hz;
    s->sim_cw.wpm = s->settings.wpm;
    copy_text(s->sim_cw.status, sizeof(s->sim_cw.status), "未开始");
    s->sim_sstv.decoder_status = SSTV_WAITING;
    copy_text(s->sim_sstv.status, sizeof(s->sim_sstv.status), "Robot36 · 等待操作");
    copy_text(s->sim_fmo.status, sizeof(s->sim_fmo.status), "请填写 FMO 主机地址");
    host_make_sstv_pattern(s->sim_sstv_image);
}

static void host_sim_tick(struct app_ham *s)
{
    if (s->sim_radio.active && !s->sim_radio.paused && ++s->sim_radio_ticks > 80) {
        s->sim_radio.active = false;
        copy_text(s->sim_radio.message, sizeof(s->sim_radio.message), "模拟播放结束");
    }
    if (s->sim_cw.playing_tone && ++s->sim_cw_ticks > 16) {
        s->sim_cw.playing_tone = false;
        copy_text(s->sim_cw.status, sizeof(s->sim_cw.status), "发报完成");
    }
    if (s->sim_cw.listening && ++s->sim_cw_ticks == 2) {
        copy_text(s->sim_cw.decoded, sizeof(s->sim_cw.decoded), "CQ CQ DE BH1DEMO");
        copy_text(s->sim_cw.status, sizeof(s->sim_cw.status), "监听中 · 20 WPM · 信号正常");
        s->sim_cw.input_level = 0.08f;
    }
    if (s->sim_sstv.receiving) {
        const int progress = (int)(++s->sim_sstv_ticks * 25);
        s->sim_sstv.progress = progress > 100 ? 100 : progress;
        s->sim_sstv.recording = true;
        s->sim_sstv.recording_ms = (uint32_t)(s->sim_sstv.progress * 370u);
        if (progress >= 100) {
            s->sim_sstv.receiving = false;
            s->sim_sstv.has_image = true;
            s->sim_sstv.recording = false;
            s->sim_sstv.has_recording = true;
            s->sim_sstv.decoder_status = SSTV_COMPLETE;
            copy_text(s->sim_sstv.status, sizeof(s->sim_sstv.status), "Robot36 接收完成 · 录音已保存");
        } else {
            s->sim_sstv.decoder_status = SSTV_RECEIVING;
            snprintf(s->sim_sstv.status, sizeof(s->sim_sstv.status), "接收 %d%% · 录音中", s->sim_sstv.progress);
        }
    } else if (s->sim_sstv.transmitting) {
        const int progress = (int)(++s->sim_sstv_ticks * 25);
        s->sim_sstv.progress = progress > 100 ? 100 : progress;
        if (progress >= 100) {
            s->sim_sstv.transmitting = false;
            copy_text(s->sim_sstv.status, sizeof(s->sim_sstv.status), "Robot36 发射完成");
        } else {
            snprintf(s->sim_sstv.status, sizeof(s->sim_sstv.status), "正在发送 Robot36：%d%%", s->sim_sstv.progress);
        }
    }
    if (s->sim_fmo.configured && s->sim_fmo_host[0] && ++s->sim_fmo_ticks >= 3) {
        s->sim_fmo.event_connected = true;
        s->sim_fmo.station_connected = true;
        s->sim_fmo.audio_connected = true;
        copy_text(s->sim_fmo.audio_status, sizeof(s->sim_fmo.audio_status),
                  "模拟主设备语音通道已连接");
        copy_text(s->sim_fmo.status, sizeof(s->sim_fmo.status), "模拟已连接（未访问真实主机）");
        copy_text(s->sim_fmo.view.current_callsign, sizeof(s->sim_fmo.view.current_callsign), "BG9EQY");
        copy_text(s->sim_fmo.view.grid, sizeof(s->sim_fmo.view.grid), "OM36tf");
        copy_text(s->sim_fmo.view.last_callsign, sizeof(s->sim_fmo.view.last_callsign), "BI4RUX");
        copy_text(s->sim_fmo.view.last_grid, sizeof(s->sim_fmo.view.last_grid), "");
        copy_text(s->sim_fmo.view.owner_callsign, sizeof(s->sim_fmo.view.owner_callsign), "BG2HFY");
        copy_text(s->sim_fmo.view.raw_event, sizeof(s->sim_fmo.view.raw_event),
                  "{\"type\":\"qso\",\"subType\":\"callsign\",\"level\":\"info\","
                  "\"seq\":2300,\"ts\":42260000,\"src\":\"qso\",\"data\":{"
                  "\"callsign\":\"BG9EQY\",\"isSpeaking\":true,\"isHost\":false,"
                  "\"crossServer\":false,\"grid\":\"OM36tf\"}}");
        copy_text(s->sim_fmo.view.raw_event_callsign,
                  sizeof(s->sim_fmo.view.raw_event_callsign), "BG9EQY");
        copy_text(s->sim_fmo.view.device, sizeof(s->sim_fmo.view.device), "QUANSHENG UV-K5");
        copy_text(s->sim_fmo.view.antenna, sizeof(s->sim_fmo.view.antenna), "J型天线");
        copy_text(s->sim_fmo.view.station, sizeof(s->sim_fmo.view.station), "哈尔滨演示站点");
        s->sim_fmo.view.speaking = s->sim_fmo_ticks >= 3;
        s->sim_fmo.view.callsign_seq = 1;
        s->sim_fmo.view.current_source = HAM_FMO_SOURCE_FMO;
        s->sim_fmo.view.last_source = HAM_FMO_SOURCE_SOFTWARE;
        s->sim_fmo.remote_address.valid = true;
        s->sim_fmo.remote_address.lat = 36.22917;
        s->sim_fmo.remote_address.lon = 107.625;
        copy_text(s->sim_fmo.remote_address_grid,
                  sizeof(s->sim_fmo.remote_address_grid), "OM36TF");
        copy_text(s->sim_fmo.remote_address_resolved_grid,
                  sizeof(s->sim_fmo.remote_address_resolved_grid), "OM36TF");
        copy_text(s->sim_fmo.remote_address.text,
                  sizeof(s->sim_fmo.remote_address.text), "甘肃省庆阳市庆城县");
        s->sim_fmo.view.station_uid = 441;
        s->sim_fmo.view.station_valid = true;
        s->sim_fmo.view.qso_count = 128;
        s->sim_fmo.view.qso_count_known = true;
        s->sim_fmo.view.current_qso_count = 5;
        s->sim_fmo.view.current_qso_count_known = true;
        s->sim_fmo.view.last_qso_count = 0;
        s->sim_fmo.view.last_qso_count_known = true;
        s->sim_fmo.view.event_count = s->sim_fmo_ticks;
        s->sim_fmo.view.station_count = 3;
        s->sim_fmo.view.active_station_count = 2;
        s->sim_fmo.view.active_stations[0].uid = 441;
        copy_text(s->sim_fmo.view.active_stations[0].name,
                  sizeof(s->sim_fmo.view.active_stations[0].name), "Active A");
        s->sim_fmo.view.active_stations[1].uid = 443;
        copy_text(s->sim_fmo.view.active_stations[1].name,
                  sizeof(s->sim_fmo.view.active_stations[1].name), "Active B");
        s->sim_fmo.view.stations[0].uid = 441;
        s->sim_fmo.view.stations[0].favorite = true;
        copy_text(s->sim_fmo.view.stations[0].name, sizeof(s->sim_fmo.view.stations[0].name), "哈尔滨演示站点");
        s->sim_fmo.view.stations[1].uid = 442;
        s->sim_fmo.view.stations[1].favorite = true;
        copy_text(s->sim_fmo.view.stations[1].name, sizeof(s->sim_fmo.view.stations[1].name), "北京演示站点");
        s->sim_fmo.view.stations[2].uid = 443;
        copy_text(s->sim_fmo.view.stations[2].name, sizeof(s->sim_fmo.view.stations[2].name), "上海演示站点");
        s->sim_fmo.view.qso_log_valid = true;
        s->sim_fmo.qso_local_count = 2;
        copy_text(s->sim_fmo.qso_sync_status,
                  sizeof(s->sim_fmo.qso_sync_status), "模拟本地日志 2 条");
        s->sim_fmo.view.qso_log_count = 2;
        s->sim_fmo.view.qso_logs[0].timestamp = (int64_t)time(NULL) - 600;
        copy_text(s->sim_fmo.view.qso_logs[0].callsign, sizeof(s->sim_fmo.view.qso_logs[0].callsign), "BH1ABC");
        copy_text(s->sim_fmo.view.qso_logs[0].grid, sizeof(s->sim_fmo.view.qso_logs[0].grid), "PN26");
        s->sim_fmo.view.qso_logs[1].timestamp = (int64_t)time(NULL) - 1800;
        copy_text(s->sim_fmo.view.qso_logs[1].callsign, sizeof(s->sim_fmo.view.qso_logs[1].callsign), "BG2HFY");
        copy_text(s->sim_fmo.view.qso_logs[1].grid, sizeof(s->sim_fmo.view.qso_logs[1].grid), "OM89bv");
    }
}
#endif

static void svc_network_get(struct app_ham *s, app_media_network_t *out)
{
#ifdef ESP_PLATFORM
    (void)s; app_media_network_get(out);
#else
    *out = s->sim_network; out->time_valid = true;
#endif
}
static void svc_weather_get(struct app_ham *s, app_media_weather_t *out)
{
#ifdef ESP_PLATFORM
    (void)s; app_media_weather_get(out);
#else
    *out = s->sim_weather;
#endif
}
static void svc_space_weather_get(struct app_ham *s, ham_space_weather_t *out)
{
#ifdef ESP_PLATFORM
    (void)s; app_media_space_weather_get(out);
#else
    *out = s->sim_space_weather;
#endif
}
static void svc_location_get(struct app_ham *s, app_media_location_t *out)
{
#ifdef ESP_PLATFORM
    (void)s; app_media_location_get(out);
#else
    *out = s->sim_location;
#endif
}
static void svc_ephemeris_get(struct app_ham *s, app_media_ephemeris_t *out)
{
#ifdef ESP_PLATFORM
    (void)s; app_media_ephemeris_get(out);
#else
    memset(out, 0, sizeof(*out));
    copy_text(out->date, sizeof(out->date), "2026-12-29");
    snprintf(out->message, sizeof(out->message), "active 全目录 %u 颗", (unsigned)ham_sat_catalog_count());
#endif
}
static void svc_settings_changed(struct app_ham *s)
{
#ifdef ESP_PLATFORM
    app_media_set_weather_location(s->settings.lat, s->settings.lon, s->settings.alt_m);
    app_media_radio_set_volume(s->settings.volume);
#endif
    s->sat_dirty = true;
    settings_save(s);
}
static void svc_radio_play(struct app_ham *s, const char *url, const char *title)
{
    copy_text(s->radio_current_url, sizeof(s->radio_current_url), url);
    copy_text(s->radio_current_title, sizeof(s->radio_current_title), title);
#ifdef ESP_PLATFORM
    (void)app_media_radio_play(url, title);
#else
    s->sim_radio.active = true; s->sim_radio.paused = false; s->sim_radio.error = false;
    s->sim_radio.loading = false; s->sim_radio.volume = s->settings.volume;
    copy_text(s->sim_radio.title, sizeof(s->sim_radio.title), title);
    copy_text(s->sim_radio.message, sizeof(s->sim_radio.message), "模拟播放中");
    s->sim_radio_ticks = 0;
#endif
}
static void svc_radio_toggle(struct app_ham *s)
{
#ifdef ESP_PLATFORM
    (void)s; app_media_radio_toggle();
#else
    if (!s->sim_radio.active && s->radio_current_url[0]) {
        s->sim_radio.active = true; s->sim_radio.paused = false;
        copy_text(s->sim_radio.message, sizeof(s->sim_radio.message), "模拟播放中");
    } else {
        s->sim_radio.paused = !s->sim_radio.paused;
        copy_text(s->sim_radio.message, sizeof(s->sim_radio.message), s->sim_radio.paused ? "已暂停" : "模拟播放中");
    }
#endif
}
static void svc_radio_stop(struct app_ham *s)
{
#ifdef ESP_PLATFORM
    (void)s; app_media_radio_stop();
#else
    s->sim_radio.active = false; s->sim_radio.paused = false;
    copy_text(s->sim_radio.message, sizeof(s->sim_radio.message), "已停止");
#endif
}
static void svc_radio_volume(struct app_ham *s, int volume)
{
#ifdef ESP_PLATFORM
    (void)s; app_media_radio_set_volume(volume);
#else
    s->sim_radio.volume = volume;
#endif
}
static void svc_radio_get(struct app_ham *s, app_media_radio_t *out)
{
#ifdef ESP_PLATFORM
    (void)s; app_media_radio_get(out);
#else
    *out = s->sim_radio;
#endif
}
static void svc_cw_get(struct app_ham *s, app_media_cw_t *out)
{
#ifdef ESP_PLATFORM
    (void)s; app_media_cw_get(out);
#else
    *out = s->sim_cw;
#endif
}
static void svc_cw_play(struct app_ham *s, const char *text)
{
#ifdef ESP_PLATFORM
    (void)app_media_cw_play(text, s->settings.tone_hz, s->settings.wpm);
#else
    s->sim_cw.playing_tone = true; s->sim_cw.listening = false;
    s->sim_cw.tone_hz = s->settings.tone_hz; s->sim_cw.wpm = s->settings.wpm;
    copy_text(s->sim_cw.status, sizeof(s->sim_cw.status), "正在发报");
    s->sim_cw_ticks = 0;
#endif
}
static void svc_cw_stop(struct app_ham *s)
{
#ifdef ESP_PLATFORM
    (void)s; app_media_cw_stop_tone();
#else
    s->sim_cw.playing_tone = false;
    copy_text(s->sim_cw.status, sizeof(s->sim_cw.status), "发报已停止");
#endif
}
static void svc_cw_listen(struct app_ham *s, bool enable)
{
#ifdef ESP_PLATFORM
    (void)app_media_cw_listen(enable, s->settings.tone_hz);
#else
    s->sim_cw.listening = enable; s->sim_cw.playing_tone = false; s->sim_cw.decoded[0] = '\0';
    s->sim_cw_ticks = 0; s->sim_cw.input_level = 0.0f;
    copy_text(s->sim_cw.status, sizeof(s->sim_cw.status), enable ? "正在监听麦克风…" : "监听已停止");
#endif
}
static void svc_cw_clear(struct app_ham *s)
{
#ifdef ESP_PLATFORM
    (void)s; app_media_cw_clear();
#else
    s->sim_cw.decoded[0] = '\0';
#endif
}
static void svc_sstv_get(struct app_ham *s, app_media_sstv_t *out)
{
#ifdef ESP_PLATFORM
    (void)s; app_media_sstv_get(out);
#else
    *out = s->sim_sstv;
#endif
}
static void svc_sstv_rx(struct app_ham *s, bool enable)
{
#ifdef ESP_PLATFORM
    (void)s;
    if (enable) (void)app_media_sstv_start_rx(); else app_media_sstv_stop_rx();
#else
    if (enable) {
        s->sim_sstv.receiving = true; s->sim_sstv.transmitting = false; s->sim_sstv.progress = 0;
        s->sim_sstv.recording = true; s->sim_sstv.has_recording = false;
        s->sim_sstv.recording_ms = 0;
        s->sim_sstv_ticks = 0;
        copy_text(s->sim_sstv.status, sizeof(s->sim_sstv.status), "模拟接收 Robot36…");
    } else {
        s->sim_sstv.receiving = false;
        s->sim_sstv.recording = false;
        s->sim_sstv.has_recording = true;
        copy_text(s->sim_sstv.status, sizeof(s->sim_sstv.status), "接收已停止");
    }
#endif
}
static void svc_sstv_tx(struct app_ham *s, bool enable)
{
#ifdef ESP_PLATFORM
    (void)s;
    if (enable) (void)app_media_sstv_start_tx(); else app_media_sstv_stop_tx();
#else
    if (enable) {
        s->sim_sstv.receiving = false; s->sim_sstv.transmitting = true; s->sim_sstv.progress = 0;
        s->sim_sstv_ticks = 0;
        copy_text(s->sim_sstv.status, sizeof(s->sim_sstv.status), "模拟发射 Robot36…");
    } else {
        s->sim_sstv.transmitting = false;
        copy_text(s->sim_sstv.status, sizeof(s->sim_sstv.status), "发射已停止");
    }
#endif
}
static bool svc_sstv_replay(struct app_ham *s)
{
#ifdef ESP_PLATFORM
    (void)s;
    return app_media_sstv_replay();
#else
    if (!s->sim_sstv.has_recording) {
        copy_text(s->sim_sstv.status, sizeof(s->sim_sstv.status), "没有可用录音");
        return false;
    }
    s->sim_sstv.has_image = true;
    s->sim_sstv.camera_source = false;
    s->sim_sstv.progress = 100;
    copy_text(s->sim_sstv.status, sizeof(s->sim_sstv.status), "模拟录音重解码完成");
    return true;
#endif
}
static const uint8_t *svc_sstv_pixels(struct app_ham *s)
{
#ifdef ESP_PLATFORM
    (void)s; return app_media_sstv_pixels();
#else
    return s->sim_sstv_image;
#endif
}
static const uint8_t *svc_sstv_active_pixels(struct app_ham *s)
{
#ifdef ESP_PLATFORM
    (void)s; return app_media_sstv_active_pixels();
#else
    return s->sim_sstv_image;
#endif
}
static void svc_fmo_get(struct app_ham *s, app_media_fmo_t *out)
{
#ifdef ESP_PLATFORM
    (void)s; app_media_fmo_get(out);
#else
    *out = s->sim_fmo;
#endif
}
static void svc_fmo_set_host(struct app_ham *s, const char *host)
{
#ifdef ESP_PLATFORM
    (void)s; app_media_fmo_set_host(host);
#else
    char normalized[192] = {0};
    char previous_primary[40] = {0};
    copy_text(previous_primary, sizeof(previous_primary), s->sim_fmo.primary_host);
    memset(s->sim_fmo.hosts, 0, sizeof(s->sim_fmo.hosts));
    s->sim_fmo.host_count = 0;
    const char *p = host ? host : "";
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
        const char *prefixes[] = {"http://", "https://", "ws://", "wss://"};
        for (size_t i = 0; i < sizeof(prefixes) / sizeof(prefixes[0]); ++i) {
            const size_t plen = strlen(prefixes[i]);
            if (strncmp(token, prefixes[i], plen) == 0) {
                memmove(token, token + plen, strlen(token + plen) + 1);
                break;
            }
        }
        char *slash = strchr(token, '/');
        if (slash) *slash = '\0';
        length = strlen(token);
        while (length > 0 && (token[length - 1] == ' ' || token[length - 1] == '\t'))
            token[--length] = '\0';
        for (size_t i = 0; i < length; ++i)
            token[i] = (char)tolower((unsigned char)token[i]);
        if (length > 6 && strcmp(token + length - 6, ".local") == 0)
            token[length - 6] = '\0';
        if (!token[0]) continue;
        bool duplicate = false;
        for (int i = 0; i < s->sim_fmo.host_count; ++i) {
            if (strcmp(s->sim_fmo.hosts[i], token) == 0) duplicate = true;
        }
        if (duplicate || s->sim_fmo.host_count >= APP_MEDIA_FMO_MAX_HOSTS) continue;
        copy_text(s->sim_fmo.hosts[s->sim_fmo.host_count++],
                  sizeof(s->sim_fmo.hosts[0]), token);
    }
    size_t used = 0;
    for (int i = 0; i < s->sim_fmo.host_count; ++i) {
        snprintf(normalized + used, sizeof(normalized) - used, "%s%s",
                 used ? "," : "", s->sim_fmo.hosts[i]);
        used = strlen(normalized);
    }
    copy_text(s->sim_fmo.host, sizeof(s->sim_fmo.host), normalized);
    s->sim_fmo.primary_index = 0;
    s->sim_fmo.primary_host[0] = '\0';
    if (s->sim_fmo.host_count > 0) {
        for (int i = 0; i < s->sim_fmo.host_count; ++i) {
            if (previous_primary[0] &&
                    strcmp(s->sim_fmo.hosts[i], previous_primary) == 0) {
                s->sim_fmo.primary_index = (uint8_t)i;
                break;
            }
        }
        copy_text(s->sim_fmo.primary_host, sizeof(s->sim_fmo.primary_host),
                  s->sim_fmo.hosts[s->sim_fmo.primary_index]);
    }
    copy_text(s->sim_fmo_host, sizeof(s->sim_fmo_host), s->sim_fmo.primary_host);
    s->sim_fmo.configured = s->sim_fmo.host_count > 0;
    s->sim_fmo.event_connected = false; s->sim_fmo.station_connected = false; s->sim_fmo_ticks = 0;
    ham_fmo_view_reset(&s->sim_fmo.view);
    copy_text(s->sim_fmo.status, sizeof(s->sim_fmo.status),
              normalized[0] ? "正在模拟连接 FMO 主机…" : "请填写 FMO 主机地址");
#endif
}
static void svc_fmo_refresh(struct app_ham *s)
{
#ifdef ESP_PLATFORM
    (void)s; app_media_fmo_refresh_station();
#else
    if (s->sim_fmo.configured) s->sim_fmo_ticks = 3;
#endif
}
static void svc_fmo_cycle_primary(struct app_ham *s)
{
#ifdef ESP_PLATFORM
    (void)s; app_media_fmo_cycle_primary();
#else
    if (s->sim_fmo.host_count > 1) {
        s->sim_fmo.primary_index =
            (uint8_t)((s->sim_fmo.primary_index + 1U) % s->sim_fmo.host_count);
        copy_text(s->sim_fmo.primary_host, sizeof(s->sim_fmo.primary_host),
                  s->sim_fmo.hosts[s->sim_fmo.primary_index]);
        copy_text(s->sim_fmo_host, sizeof(s->sim_fmo_host), s->sim_fmo.primary_host);
    }
#endif
}
static void svc_fmo_set_host_slot(struct app_ham *s, int index, const char *host)
{
    if (index < 0 || index >= APP_MEDIA_FMO_MAX_HOSTS) return;
    app_media_fmo_t fmo;
    svc_fmo_get(s, &fmo);
    char list[192] = {0};
    size_t used = 0;
    for (int i = 0; i < fmo.host_count; ++i) {
        const char *entry = i == index ? host : fmo.hosts[i];
        if (!entry || !entry[0]) continue;
        snprintf(list + used, sizeof(list) - used, "%s%s", used ? "," : "", entry);
        used = strlen(list);
    }
    if (index >= fmo.host_count && host && host[0]) {
        snprintf(list + used, sizeof(list) - used, "%s%s", used ? "," : "", host);
    }
    svc_fmo_set_host(s, list);
}
static void svc_fmo_set_primary(struct app_ham *s, int index)
{
    app_media_fmo_t fmo;
    svc_fmo_get(s, &fmo);
    if (index < 0 || index >= fmo.host_count) return;
#ifdef ESP_PLATFORM
    app_media_fmo_set_primary(index);
#else
    if (index == (int)s->sim_fmo.primary_index) return;
    s->sim_fmo.primary_index = (uint8_t)index;
    copy_text(s->sim_fmo.primary_host, sizeof(s->sim_fmo.primary_host),
              s->sim_fmo.hosts[index]);
    copy_text(s->sim_fmo_host, sizeof(s->sim_fmo_host), s->sim_fmo.primary_host);
    s->sim_fmo.event_connected = false;
    s->sim_fmo.station_connected = false;
    s->sim_fmo_ticks = 0;
    s->sim_fmo.view.speaking = false;
    s->sim_fmo.view.current_callsign[0] = '\0';
    s->sim_fmo.view.last_callsign[0] = '\0';
    s->sim_fmo.view.grid[0] = '\0';
    s->sim_fmo.view.last_grid[0] = '\0';
#endif
}
static void svc_fmo_toggle_mute(struct app_ham *s)
{
    app_media_fmo_t fmo;
    svc_fmo_get(s, &fmo);
    const bool muted = !fmo.audio_muted;
#ifdef ESP_PLATFORM
    app_media_fmo_audio_set_muted(muted);
#else
    s->sim_fmo.audio_muted = muted;
    copy_text(s->sim_fmo.audio_status, sizeof(s->sim_fmo.audio_status),
              muted ? "模拟 FMO 语音已静音" : "模拟 FMO 语音已开启");
#endif
}
static size_t svc_sat_count(struct app_ham *s)
{
    (void)s;
#ifdef ESP_PLATFORM
    return app_media_sat_count();
#else
    return ham_sat_catalog_count();
#endif
}
static bool svc_sat_find(struct app_ham *s, uint32_t norad, ham_sat_gp_t *out)
{
    (void)s;
#ifdef ESP_PLATFORM
    return app_media_sat_find(norad, out);
#else
    return ham_sat_catalog_find_norad(norad, out);
#endif
}
static size_t svc_sat_search(struct app_ham *s, const char *query, size_t offset,
                             ham_sat_gp_t *out, size_t max_results, size_t *total)
{
    (void)s;
#ifdef ESP_PLATFORM
    return app_media_sat_search(query, offset, out, max_results, total);
#else
    return ham_sat_catalog_search(query, offset, out, max_results, total);
#endif
}
static void svc_ephemeris_refresh(struct app_ham *s)
{
#ifdef ESP_PLATFORM
    (void)s; app_media_ephemeris_refresh();
#else
    (void)s;
#endif
}
static void effective_location(struct app_ham *s, double *lat, double *lon,
                               double *alt, bool *nmea, int *satellites)
{
    app_media_location_t location;
    svc_location_get(s, &location);
    if (location.valid) {
        *lat = location.lat; *lon = location.lon; *alt = location.alt_m;
        *nmea = true; *satellites = location.satellites;
    } else {
        *lat = s->settings.lat; *lon = s->settings.lon; *alt = s->settings.alt_m;
        *nmea = false; *satellites = 0;
    }
}

static void sync_service_location(struct app_ham *s)
{
#ifdef ESP_PLATFORM
    double lat = 0.0, lon = 0.0, alt = 0.0;
    bool nmea = false;
    int satellites = 0;
    effective_location(s, &lat, &lon, &alt, &nmea, &satellites);
    const bool changed = !s->service_location_valid || nmea != s->service_nmea ||
                         fabs(lat - s->service_lat) > 0.001 ||
                         fabs(lon - s->service_lon) > 0.001 ||
                         fabs(alt - s->service_alt) > 1.0;
    if (changed) {
        s->service_lat = lat;
        s->service_lon = lon;
        s->service_alt = alt;
        s->service_nmea = nmea;
        s->service_location_valid = true;
        app_media_set_weather_location(lat, lon, alt);
    }
#else
    (void)s;
#endif
}

/* ------------------------------------------------------- Refresh helpers */

static void local_time_parts(struct app_ham *s, time_t now, struct tm *out)
{
    const time_t shifted = now + (time_t)llround((double)s->settings.timezone_hours * 3600.0);
    const struct tm *value = gmtime(&shifted);
    if (value) *out = *value;
    else memset(out, 0, sizeof(*out));
}

static void format_local_time(struct app_ham *s, int64_t unix_sec, bool with_date,
                              char *out, size_t capacity)
{
    const time_t now = (time_t)unix_sec;
    struct tm tm_value;
    local_time_parts(s, now, &tm_value);
    if (with_date) strftime(out, capacity, "%m-%d %H:%M", &tm_value);
    else strftime(out, capacity, "%H:%M", &tm_value);
}

static const char *wind_direction(float degree)
{
    static const char *const dirs[] = {"北", "东北", "东", "东南", "南", "西南", "西", "西北"};
    int index = (int)((degree + 22.5f) / 45.0f) % 8;
    if (index < 0) index += 8;
    return dirs[index];
}

static double geo_distance_km(double lat1, double lon1, double lat2, double lon2)
{
    const double p1 = lat1 * 3.14159265358979323846 / 180.0;
    const double p2 = lat2 * 3.14159265358979323846 / 180.0;
    const double dp = (lat2 - lat1) * 3.14159265358979323846 / 180.0;
    const double dl = (lon2 - lon1) * 3.14159265358979323846 / 180.0;
    const double a = sinf((float)(dp / 2.0)) * sinf((float)(dp / 2.0)) +
                     cosf((float)p1) * cosf((float)p2) *
                     sinf((float)(dl / 2.0)) * sinf((float)(dl / 2.0));
    const double c = 2.0 * atan2(sqrt(a), sqrt(1.0 > a ? 1.0 - a : 0.0));
    return 6371.0 * c;
}

static double geo_bearing_deg(double lat1, double lon1, double lat2, double lon2)
{
    const double p1 = lat1 * 3.14159265358979323846 / 180.0;
    const double p2 = lat2 * 3.14159265358979323846 / 180.0;
    const double dl = (lon2 - lon1) * 3.14159265358979323846 / 180.0;
    const double y = sin(dl) * cos(p2);
    const double x = cos(p1) * sin(p2) - sin(p1) * cos(p2) * cos(dl);
    double deg = atan2(y, x) * 180.0 / 3.14159265358979323846;
    if (deg < 0.0) deg += 360.0;
    return deg;
}

static bool fmo_grid_relative(double local_lat, double local_lon, const char *grid,
                              double *distance_km, double *bearing_deg)
{
    double remote_lat, remote_lon;
    if (!ham_grid_to_latlon(grid, &remote_lat, &remote_lon)) return false;
    if (distance_km) *distance_km = geo_distance_km(local_lat, local_lon, remote_lat, remote_lon);
    if (bearing_deg) *bearing_deg = geo_bearing_deg(local_lat, local_lon, remote_lat, remote_lon);
    return true;
}

static void home_update_wifi_icon(struct app_ham *s, int state)
{
    if (s->home_wifi_icon == state) return;
    remember_error(s, gsp_ham_toolbox_home_wifi_ok_set_visible(s->ui, state == 0));
    remember_error(s, gsp_ham_toolbox_home_wifi_wait_set_visible(s->ui, state == 1));
    remember_error(s, gsp_ham_toolbox_home_wifi_off_set_visible(s->ui, state == 2));
    s->home_wifi_icon = state;
}

static void refresh_home(struct app_ham *s)
{
    app_media_network_t network;
    app_media_weather_t weather;
    svc_network_get(s, &network);
    svc_weather_get(s, &weather);
    const time_t now = time(NULL);
    struct tm local;
    local_time_parts(s, now, &local);
    char buffer[160];
    static const char *const weekdays[] = {"周日", "周一", "周二", "周三", "周四", "周五", "周六"};
    strftime(buffer, sizeof(buffer), "%H:%M", &local);
    set_text_cached(s, gsp_ham_toolbox_home_clock_set_text, buffer);
    snprintf(buffer, sizeof(buffer), "%d月%d日  %s  ·  当地时间",
             local.tm_mon + 1, local.tm_mday, weekdays[local.tm_wday % 7]);
    set_text_cached(s, gsp_ham_toolbox_home_date_set_text, buffer);
    home_update_wifi_icon(s, network.connected ? 0
                              : (network.configured ||
                                 (network.ap_active && network.ap_ssid[0])) ? 1 : 2);
    double lat, lon, alt;
    bool nmea;
    int satellites;
    effective_location(s, &lat, &lon, &alt, &nmea, &satellites);
    (void)nmea;
    (void)satellites;
    set_text_cached(s, gsp_ham_toolbox_home_place_set_text, ham_city_name(lat, lon));
    if (weather.valid) {
        snprintf(buffer, sizeof(buffer), "%.0f°", weather.temperature_c);
        set_text_cached(s, gsp_ham_toolbox_home_temp_set_text, buffer);
        set_text_cached(s, gsp_ham_toolbox_home_weather_set_text, weather.condition);
        snprintf(buffer, sizeof(buffer), "体感 %.0f° · 湿度 %.0f%%",
                 weather.apparent_c, weather.humidity);
        set_text_cached(s, gsp_ham_toolbox_home_detail_set_text, buffer);
        snprintf(buffer, sizeof(buffer), "%s风 %.0f km/h · 气压 %.0f hPa",
                 wind_direction(weather.wind_dir_deg), weather.wind_kmh, weather.pressure_hpa);
        set_text_cached(s, gsp_ham_toolbox_home_wind_set_text, buffer);
    } else {
        set_text_cached(s, gsp_ham_toolbox_home_temp_set_text, "--°");
        set_text_cached(s, gsp_ham_toolbox_home_weather_set_text, "等待天气");
        set_text_cached(s, gsp_ham_toolbox_home_detail_set_text, "联网后自动获取 Open-Meteo");
        set_text_cached(s, gsp_ham_toolbox_home_wind_set_text, "风与气压：--");
    }
}

static void refresh_weather_detail(struct app_ham *s)
{
    app_media_weather_t weather;
    svc_weather_get(s, &weather);
    double lat, lon, alt;
    bool nmea;
    int satellites;
    effective_location(s, &lat, &lon, &alt, &nmea, &satellites);
    char buffer[160];

    set_text_cached(s, gsp_ham_toolbox_weather_detail_city_set_text,
                    ham_city_name(lat, lon));
    if (weather.valid) {
        snprintf(buffer, sizeof(buffer), "%.0f°", weather.temperature_c);
        set_text_cached(s, gsp_ham_toolbox_weather_detail_temp_set_text, buffer);
        set_text_cached(s, gsp_ham_toolbox_weather_detail_condition_set_text,
                        weather.condition);
        snprintf(buffer, sizeof(buffer), "体感 %.0f°", weather.apparent_c);
        set_text_cached(s, gsp_ham_toolbox_weather_detail_feels_set_text, buffer);
        snprintf(buffer, sizeof(buffer), "湿度 %.0f%%", weather.humidity);
        set_text_cached(s, gsp_ham_toolbox_weather_detail_humidity_set_text, buffer);
        snprintf(buffer, sizeof(buffer), "%s风 %.0f km/h",
                 wind_direction(weather.wind_dir_deg), weather.wind_kmh);
        set_text_cached(s, gsp_ham_toolbox_weather_detail_wind_set_text, buffer);
        snprintf(buffer, sizeof(buffer), "气压 %.0f hPa", weather.pressure_hpa);
        set_text_cached(s, gsp_ham_toolbox_weather_detail_pressure_set_text, buffer);
        if (weather.updated_unix > 0) {
            char clock[8];
            format_local_time(s, weather.updated_unix, false,
                              clock, sizeof(clock));
            char updated[40];
            snprintf(updated, sizeof(updated), "更新 %s", clock);
            set_text_cached(s, gsp_ham_toolbox_weather_detail_updated_set_text, updated);
        } else {
            set_text_cached(s, gsp_ham_toolbox_weather_detail_updated_set_text,
                            "更新 --:--");
        }
    } else {
        set_text_cached(s, gsp_ham_toolbox_weather_detail_temp_set_text, "--°");
        set_text_cached(s, gsp_ham_toolbox_weather_detail_condition_set_text,
                        "等待天气");
        set_text_cached(s, gsp_ham_toolbox_weather_detail_feels_set_text, "体感 --");
        set_text_cached(s, gsp_ham_toolbox_weather_detail_humidity_set_text, "湿度 --");
        set_text_cached(s, gsp_ham_toolbox_weather_detail_wind_set_text, "风 -- km/h");
        set_text_cached(s, gsp_ham_toolbox_weather_detail_pressure_set_text,
                        "气压 -- hPa");
        set_text_cached(s, gsp_ham_toolbox_weather_detail_updated_set_text,
                        "更新 --:--");
    }
}

static unsigned radio_city_index(struct app_ham *s)
{
    static const double cities[4][2] = {
        {45.8038, 126.5349}, {39.9042, 116.4074},
        {31.2304, 121.4737}, {23.1291, 113.2644},
    };
    double lat, lon, alt;
    bool nmea;
    int satellites;
    effective_location(s, &lat, &lon, &alt, &nmea, &satellites);
    unsigned best = 0;
    double best_distance = 1e30;
    for (unsigned i = 0; i < 4; ++i) {
        const double dlat = lat - cities[i][0];
        const double dlon = lon - cities[i][1];
        const double distance = dlat * dlat + dlon * dlon;
        if (distance < best_distance) {
            best_distance = distance;
            best = i;
        }
    }
    return best;
}

static bool radio_preset_at(struct app_ham *s, unsigned index, const char **title, const char **url)
{
    if (index < 3) {
        if (title) *title = s_cnr_presets[index].title;
        if (url) *url = s_cnr_presets[index].url;
        return true;
    }
    if (index >= 6) return false;
    const unsigned city = radio_city_index(s);
    if (title) *title = s_city_presets[city][index - 3].title;
    if (url) *url = s_city_presets[city][index - 3].url;
    return true;
}

static void refresh_radio(struct app_ham *s)
{
    static const ham_text_fn_t preset_fns[6] = {
        gsp_ham_toolbox_radio_preset0_set_text, gsp_ham_toolbox_radio_preset1_set_text,
        gsp_ham_toolbox_radio_preset2_set_text, gsp_ham_toolbox_radio_preset3_set_text,
        gsp_ham_toolbox_radio_preset4_set_text, gsp_ham_toolbox_radio_preset5_set_text,
    };
    app_media_radio_t radio;
    svc_radio_get(s, &radio);
    set_text_cached(s, gsp_ham_toolbox_radio_name_set_text,
                    s->radio_current_title[0] ? s->radio_current_title : "选择电台或输入 URL");
    set_text_cached(s, gsp_ham_toolbox_radio_url_set_text,
                    s->radio_current_url[0] ? s->radio_current_url
                                            : "默认：中央广播电视总台 + 本地电台");
    set_text_cached(s, gsp_ham_toolbox_radio_state_set_text,
                    radio.message[0] ? radio.message : "未播放");
    set_color_cached(s, gsp_ham_toolbox_radio_state_set_color_rgb888,
                     radio.error ? COLOR_RED : (radio.active ? (radio.paused ? COLOR_AMBER : COLOR_TEAL) : COLOR_MUTED));
    char buffer[48];
    snprintf(buffer, sizeof(buffer), "音量 %d", s->settings.volume);
    set_text_cached(s, gsp_ham_toolbox_radio_volume_set_text, buffer);
    for (unsigned i = 0; i < 6; ++i) {
        const char *title = "";
        (void)radio_preset_at(s, i, &title, NULL);
        set_text_cached(s, preset_fns[i], title);
    }
}

static void refresh_settings(struct app_ham *s)
{
    double lat, lon, alt;
    bool nmea;
    int satellites;
    effective_location(s, &lat, &lon, &alt, &nmea, &satellites);
    char buffer[180];
    snprintf(buffer, sizeof(buffer), "%s · %.2f°%c %.2f°%c · %.0fm · UTC%+.1f",
             ham_city_name(lat, lon), fabs(lat), lat >= 0 ? 'N' : 'S',
             fabs(lon), lon >= 0 ? 'E' : 'W', alt, s->settings.timezone_hours);
    set_text_cached(s, gsp_ham_toolbox_set_summary_set_text, buffer);
    snprintf(buffer, sizeof(buffer), "声音与 CW · 音量 %d · 音调 %dHz · %dWPM",
             s->settings.volume, s->settings.tone_hz, s->settings.wpm);
    set_text_cached(s, gsp_ham_toolbox_set_audio_set_text, buffer);
    if (nmea) {
        snprintf(buffer, sizeof(buffer), "GPS：NMEA 定位有效 · %d 颗卫星 · %.2f, %.2f",
                 satellites, lat, lon);
    } else {
        copy_text(buffer, sizeof(buffer), "GPS：使用上方配置位置 · 串口 NMEA 未定位");
    }
    set_text_cached(s, gsp_ham_toolbox_set_nmea_set_text, buffer);
}

static size_t utf8_cp_len(const char *text)
{
    const unsigned char c = (unsigned char)*text;
    if ((c & 0x80) == 0) return 1;
    if ((c & 0xE0) == 0xC0) return 2;
    if ((c & 0xF0) == 0xE0) return 3;
    if ((c & 0xF8) == 0xF0) return 4;
    return 1;
}

static unsigned wrap_utf8_ex(const char *input, char *output, size_t capacity,
                             size_t columns, size_t max_lines, bool *fits)
{
    if (fits) *fits = true;
    if (!output || capacity == 0) return 1;
    output[0] = '\0';
    if (!input || !input[0]) return 1;
    size_t used = 0, column = 0, line = 1;
    const char *p = input;
    while (*p) {
        const size_t bytes = utf8_cp_len(p);
        if (*p == '\n') {
            if (line >= max_lines) break;
            if (used + 1 < capacity) output[used++] = '\n';
            line++; column = 0; p += bytes; continue;
        }
        if (column >= columns) {
            if (line >= max_lines) break;
            if (used + 1 < capacity) output[used++] = '\n';
            line++; column = 0;
        }
        if (used + bytes + 4 >= capacity) break;
        memcpy(output + used, p, bytes);
        used += bytes; column++; p += bytes;
    }
    if (*p && used + 4 < capacity) {
        memcpy(output + used, "\xE2\x80\xA6", 3);
        used += 3;
    }
    output[used] = '\0';
    if (fits) *fits = *p == '\0';
    return (unsigned)line;
}

static void wrap_utf8(const char *input, char *output, size_t capacity,
                      size_t columns, size_t max_lines)
{
    (void)wrap_utf8_ex(input, output, capacity, columns, max_lines, NULL);
}

static void refresh_exam(struct app_ham *s)
{
    static const char *const classes[] = {"A", "B", "C"};
    static const ham_text_fn_t tabs[3] = {
        gsp_ham_toolbox_exam_tab_a_set_text, gsp_ham_toolbox_exam_tab_b_set_text,
        gsp_ham_toolbox_exam_tab_c_set_text,
    };
    char buffer[160];
    for (int i = 0; i < 3; ++i) {
        snprintf(buffer, sizeof(buffer), "%s%s 类", i == s->exam_bank ? "[*] " : "", classes[i]);
        set_text_cached(s, tabs[i], buffer);
    }
    const size_t count = ham_exam_count((ham_exam_bank_t)s->exam_bank);
    snprintf(buffer, sizeof(buffer), "题库：%d 题 · HAM一点通 20250728", (int)count);
    set_text_cached(s, gsp_ham_toolbox_exam_count_set_text, buffer);
    snprintf(buffer, sizeof(buffer), "模拟最高分：%u 分（A 30 / B 45 / C 70 合格）",
             (unsigned)s->exam_saved.best[s->exam_bank]);
    set_text_cached(s, gsp_ham_toolbox_exam_best_set_text, buffer);
    const uint32_t total = s->exam_saved.total[s->exam_bank];
    const uint32_t correct = s->exam_saved.correct[s->exam_bank];
    snprintf(buffer, sizeof(buffer), "累计练习：%u 题 · 正确率 %.1f%%", (unsigned)total,
             total ? 100.0 * correct / total : 0.0);
    set_text_cached(s, gsp_ham_toolbox_exam_accuracy_set_text, buffer);
    snprintf(buffer, sizeof(buffer), "顺序进度：%u / %d",
             (unsigned)(s->exam_saved.index[s->exam_bank] % (count ? (uint32_t)count : 1u)),
             (int)count);
    set_text_cached(s, gsp_ham_toolbox_exam_progress_set_text, buffer);
    if (!s->exam_notice[0]) {
        copy_text(s->exam_notice, sizeof(s->exam_notice), "点击“开始顺序练习”或“随机练习”进入答题");
    }
}

static bool load_question(struct app_ham *s)
{
    const size_t count = ham_exam_count((ham_exam_bank_t)s->exam_bank);
    if (count == 0) {
        s->question_valid = false;
        copy_text(s->exam_notice, sizeof(s->exam_notice), "题库加载失败，请重新启动");
        return false;
    }
    size_t index = s->exam_saved.index[s->exam_bank] % count;
    if (s->exam_mode == 1) {
        index = (s->exam_saved.index[s->exam_bank] * 73u + s->session_answered + 17u) % count;
    }
    s->question_valid = ham_exam_get((ham_exam_bank_t)s->exam_bank, index, &s->question);
    if (!s->question_valid) return false;
    s->selected_mask = 0;
    s->answered = false;
    s->answer_correct = false;
    bool fits_large = false;
    s->prompt_lines = wrap_utf8_ex(s->question.prompt, s->prompt_wrapped,
                                   sizeof(s->prompt_wrapped), 21, 4, &fits_large);
    s->prompt_compact_needed = !fits_large;
    if (s->prompt_compact_needed) {
        s->prompt_lines = wrap_utf8_ex(s->question.prompt, s->prompt_compact,
                                       sizeof(s->prompt_compact), 27, 7, NULL);
    }
    return true;
}

static void refresh_quiz(struct app_ham *s)
{
    static const char *const classes[] = {"A", "B", "C"};
    static const ham_text_fn_t option_fns[4] = {
        gsp_ham_toolbox_quiz_opt0_set_text, gsp_ham_toolbox_quiz_opt1_set_text,
        gsp_ham_toolbox_quiz_opt2_set_text, gsp_ham_toolbox_quiz_opt3_set_text,
    };
    static const gsp_component_key_t option_keys[4] = {
        GSP_HAM_TOOLBOX_OBJ_KEY_QUIZ_OPT0, GSP_HAM_TOOLBOX_OBJ_KEY_QUIZ_OPT1,
        GSP_HAM_TOOLBOX_OBJ_KEY_QUIZ_OPT2, GSP_HAM_TOOLBOX_OBJ_KEY_QUIZ_OPT3,
    };
    char buffer[160];
    const size_t count = ham_exam_count((ham_exam_bank_t)s->exam_bank);
    const unsigned index = count ? s->exam_saved.index[s->exam_bank] % count : 0;
    snprintf(buffer, sizeof(buffer), "%s 类%s练习", classes[s->exam_bank],
             s->exam_mode ? "随机" : "顺序");
    set_text_cached(s, gsp_ham_toolbox_quiz_title_set_text, buffer);
    snprintf(buffer, sizeof(buffer), "%u / %u", index + 1, (unsigned)count);
    set_text_cached(s, gsp_ham_toolbox_quiz_progress_set_text, buffer);
    const bool compact = s->question_valid && s->prompt_compact_needed;
    const unsigned prompt_lines = s->question_valid && s->prompt_lines ? s->prompt_lines : 1;
    unsigned prompt_height = compact ? prompt_lines * 20U : prompt_lines * 25U;
    if (prompt_height > (compact ? 140U : 100U)) prompt_height = compact ? 140U : 100U;
    (void)esp_gsp_component_set_visible(s->ui, GSP_HAM_TOOLBOX_OBJ_KEY_QUIZ_PROMPT, !compact);
    (void)esp_gsp_component_set_visible(s->ui, GSP_HAM_TOOLBOX_OBJ_KEY_QUIZ_PROMPT_COMPACT, compact);
    set_text_cached(s, gsp_ham_toolbox_quiz_prompt_set_text,
                    compact ? "" : (s->question_valid ? s->prompt_wrapped : "题目读取失败"));
    set_text_cached(s, gsp_ham_toolbox_quiz_prompt_compact_set_text,
                    compact ? s->prompt_compact : "");
    if (s->answered) {
        if (s->answer_correct) {
            set_text_cached(s, gsp_ham_toolbox_quiz_feedback_set_text, "回答正确！");
            set_color_cached(s, gsp_ham_toolbox_quiz_feedback_set_color_rgb888, COLOR_TEAL);
        } else {
            snprintf(buffer, sizeof(buffer), "回答错误 · 正确答案：%s", s->question.answer);
            set_text_cached(s, gsp_ham_toolbox_quiz_feedback_set_text, buffer);
            set_color_cached(s, gsp_ham_toolbox_quiz_feedback_set_color_rgb888, COLOR_RED);
        }
        set_text_cached(s, gsp_ham_toolbox_quiz_action_set_text, "下一题");
    } else {
        if (strlen(s->question.answer) > 1) {
            copy_text(buffer, sizeof(buffer), "多选题：选出全部正确项，再点提交");
        } else {
            copy_text(buffer, sizeof(buffer), "单选题：选择一项后提交");
        }
        set_text_cached(s, gsp_ham_toolbox_quiz_feedback_set_text, buffer);
        set_color_cached(s, gsp_ham_toolbox_quiz_feedback_set_color_rgb888, COLOR_MUTED);
        set_text_cached(s, gsp_ham_toolbox_quiz_action_set_text, "提交答案");
    }
    for (int i = 0; i < 4; ++i) {
        char raw[360];
        snprintf(raw, sizeof(raw), "%s%c. %s",
                 (s->selected_mask & (1u << i)) ? "> " : "  ", 'A' + i,
                 s->question_valid ? s->question.options[i] : "");
        wrap_utf8(raw, s->option_wrapped, sizeof(s->option_wrapped), 26, 2);
        set_text_cached(s, option_fns[i], s->option_wrapped);
    }
    const int feedback_y = 62 + (int)prompt_height + 2;
    const int options_top = feedback_y + 28;
    (void)esp_gsp_component_set_position(s->ui, GSP_HAM_TOOLBOX_OBJ_KEY_QUIZ_FEEDBACK, 20, feedback_y);
    for (int i = 0; i < 4; ++i) {
        (void)esp_gsp_component_set_position(s->ui, option_keys[i], 16,
                                             options_top + i * 49);
    }
    (void)esp_gsp_component_set_position(s->ui, GSP_HAM_TOOLBOX_OBJ_KEY_QUIZ_ACTION,
                                         120, options_top + 4 * 49 + 2);
}

static const ham_rgb_fn_t s_sw_bar_fns[24] = {
    gsp_ham_toolbox_sw_bar0_set_color_rgb888, gsp_ham_toolbox_sw_bar1_set_color_rgb888,
    gsp_ham_toolbox_sw_bar2_set_color_rgb888, gsp_ham_toolbox_sw_bar3_set_color_rgb888,
    gsp_ham_toolbox_sw_bar4_set_color_rgb888, gsp_ham_toolbox_sw_bar5_set_color_rgb888,
    gsp_ham_toolbox_sw_bar6_set_color_rgb888, gsp_ham_toolbox_sw_bar7_set_color_rgb888,
    gsp_ham_toolbox_sw_bar8_set_color_rgb888, gsp_ham_toolbox_sw_bar9_set_color_rgb888,
    gsp_ham_toolbox_sw_bar10_set_color_rgb888, gsp_ham_toolbox_sw_bar11_set_color_rgb888,
    gsp_ham_toolbox_sw_bar12_set_color_rgb888, gsp_ham_toolbox_sw_bar13_set_color_rgb888,
    gsp_ham_toolbox_sw_bar14_set_color_rgb888, gsp_ham_toolbox_sw_bar15_set_color_rgb888,
    gsp_ham_toolbox_sw_bar16_set_color_rgb888, gsp_ham_toolbox_sw_bar17_set_color_rgb888,
    gsp_ham_toolbox_sw_bar18_set_color_rgb888, gsp_ham_toolbox_sw_bar19_set_color_rgb888,
    gsp_ham_toolbox_sw_bar20_set_color_rgb888, gsp_ham_toolbox_sw_bar21_set_color_rgb888,
    gsp_ham_toolbox_sw_bar22_set_color_rgb888, gsp_ham_toolbox_sw_bar23_set_color_rgb888,
};

static const char *hf_condition_char(int condition)
{
    if (condition >= 2) return "优";
    if (condition == 1) return "良";
    return "差";
}

static uint32_t hf_card_color(int condition)
{
    if (condition >= 2) return 0x15544Du;
    if (condition == 1) return 0x5A451Fu;
    return 0x3A2630u;
}

static void hf_range_text(const ham_hf_band_t *band, char *out, size_t capacity)
{
    if (!band || !out || capacity == 0) return;
    char original[48];
    snprintf(original, sizeof(original), "%s", band->range_mhz ? band->range_mhz : "");
    char *unit = strstr(original, " MHz");
    if (unit) *unit = '\0';
    char *dash = strchr(original, '-');
    if (dash) {
        *dash = '\0';
        snprintf(out, capacity, "%s-%s", original, dash + 1);
    } else {
        snprintf(out, capacity, "%s", original);
    }
}

static void refresh_shortwave(struct app_ham *s)
{
    static const ham_text_fn_t card_fns[6] = {
        gsp_ham_toolbox_sw_card0_set_text, gsp_ham_toolbox_sw_card1_set_text,
        gsp_ham_toolbox_sw_card2_set_text, gsp_ham_toolbox_sw_card3_set_text,
        gsp_ham_toolbox_sw_card4_set_text, gsp_ham_toolbox_sw_card5_set_text,
    };
    static const ham_rgb_fn_t card_color_fns[6] = {
        gsp_ham_toolbox_sw_card0_set_color_rgb888, gsp_ham_toolbox_sw_card1_set_color_rgb888,
        gsp_ham_toolbox_sw_card2_set_color_rgb888, gsp_ham_toolbox_sw_card3_set_color_rgb888,
        gsp_ham_toolbox_sw_card4_set_color_rgb888, gsp_ham_toolbox_sw_card5_set_color_rgb888,
    };
    double lat, lon, alt;
    bool nmea;
    int satellites;
    effective_location(s, &lat, &lon, &alt, &nmea, &satellites);
    const time_t now = time(NULL);
    const double elevation = ham_solar_elevation_deg(lat, lon, (long long)now);
    ham_space_weather_t space;
    svc_space_weather_get(s, &space);
    const size_t count = ham_hf_band_count();
    const unsigned pages = 1U + (unsigned)((count + 5) / 6);
    if (s->sw_page >= pages) s->sw_page = pages ? pages - 1 : 0;
    char buffer[180];
    if (s->sw_page == 0) {
        if (space.valid) {
            snprintf(buffer, sizeof(buffer),
                     "N0NBH · SSN %d · F10.7 %.0f · Kp%d/A%d%s%s",
                     space.sunspots, space.solar_flux, space.k_index,
                     space.a_index, space.xray[0] ? " · " : "",
                     space.xray[0] ? space.xray : "");
        } else {
            copy_text(buffer, sizeof(buffer), "太阳活动数据离线 · 使用昼夜模型估算");
        }
        set_text_cached(s, gsp_ham_toolbox_sw_summary_set_text, buffer);
        if (space.valid) {
            snprintf(buffer, sizeof(buffer), "太阳黑子 %d", space.sunspots);
            set_text_cached(s, card_fns[0], buffer);
            set_color_cached(s, card_color_fns[0],
                             space.sunspots >= 100 ? 0x5A451Fu : 0x11232Fu);
            snprintf(buffer, sizeof(buffer), "F10.7 %.0f", space.solar_flux);
            set_text_cached(s, card_fns[1], buffer);
            set_color_cached(s, card_color_fns[1],
                             space.solar_flux >= 120.0f ? 0x5A451Fu : 0x11232Fu);
            snprintf(buffer, sizeof(buffer), "地磁 Kp%d · A%d",
                     space.k_index, space.a_index);
            set_text_cached(s, card_fns[2], buffer);
            set_color_cached(s, card_color_fns[2],
                             space.k_index >= 5 ? 0x3A2630u :
                             (space.k_index >= 3 ? 0x5A451Fu : 0x15544Du));
            snprintf(buffer, sizeof(buffer), "太阳风 %.0f km/s",
                     space.solar_wind_km_s);
            set_text_cached(s, card_fns[3], buffer);
            set_color_cached(s, card_color_fns[3], 0x15544Du);
            set_text_cached(s, card_fns[4], "D层吸收·低频弱");
            set_color_cached(s, card_color_fns[4],
                             space.k_index >= 5 || space.xray[0] == 'M' ||
                                     space.xray[0] == 'X'
                                 ? 0x5A451Fu : 0x11232Fu);
            set_text_cached(s, card_fns[5], "F层反射·低频好");
            set_color_cached(s, card_color_fns[5],
                             space.k_index >= 5 ? 0x3A2630u : 0x15544Du);
        } else {
            static const char *const fallback[6] = {
                "太阳黑子 —", "F10.7 —", "地磁 Kp— · A—",
                "太阳风 — km/s", "D层吸收·低频弱", "F层反射·低频好",
            };
            for (int card = 0; card < 6; ++card) {
                set_text_cached(s, card_fns[card], fallback[card]);
                set_color_cached(s, card_color_fns[card],
                                 card >= 4 ? 0x5A451Fu : 0x11232Fu);
            }
        }
    } else {
        if (space.valid) {
            snprintf(buffer, sizeof(buffer),
                     "%s · 太阳高度 %.0f° · SSN %d · Kp %d · %u/%u",
                     ham_city_name(lat, lon), elevation, space.sunspots,
                     space.k_index, s->sw_page + 1U, pages);
        } else {
            snprintf(buffer, sizeof(buffer), "%s · 太阳高度 %.0f° · %u/%u（离线）",
                     ham_city_name(lat, lon), elevation, s->sw_page + 1U, pages);
        }
        set_text_cached(s, gsp_ham_toolbox_sw_summary_set_text, buffer);
        const size_t base = (size_t)(s->sw_page - 1U) * 6U;
        for (int card = 0; card < 6; ++card) {
            const size_t index = base + (size_t)card;
            buffer[0] = '\0';
            uint32_t color = 0x11232F;
            if (index < count) {
                const ham_hf_band_t *band = ham_hf_band_at(index);
                const int condition =
                    ham_hf_condition_with_weather(band, elevation, &space);
                snprintf(buffer, sizeof(buffer), "%s %s",
                         hf_condition_char(condition), band->name);
                color = hf_card_color(condition);
            }
            set_text_cached(s, card_fns[card], buffer);
            set_color_cached(s, card_color_fns[card], color);
        }
    }
}

static void refresh_shortwave_detail(struct app_ham *s)
{
    const ham_hf_band_t *selected = ham_hf_band_at(s->sw_selected);
    if (!selected) return;
    double lat, lon, alt;
    bool nmea;
    int satellites;
    effective_location(s, &lat, &lon, &alt, &nmea, &satellites);
    const time_t now = time(NULL);
    const double elevation = ham_solar_elevation_deg(lat, lon, (long long)now);
    ham_space_weather_t space;
    svc_space_weather_get(s, &space);
    const int condition = ham_hf_condition_with_weather(selected, elevation, &space);
    struct tm local;
    local_time_parts(s, now, &local);
    char buffer[180];
    snprintf(buffer, sizeof(buffer), "%s %s", hf_condition_char(condition), selected->name);
    set_text_cached(s, gsp_ham_toolbox_sw_detail_title_set_text, buffer);
    snprintf(buffer, sizeof(buffer), "当前 %s", hf_condition_char(condition));
    set_text_cached(s, gsp_ham_toolbox_sw_detail_state_set_text, buffer);
    set_color_cached(s, gsp_ham_toolbox_sw_detail_state_set_color_rgb888,
                     condition == 2 ? COLOR_TEAL : (condition == 1 ? COLOR_AMBER : COLOR_RED));
    hf_range_text(selected, buffer, sizeof(buffer));
    set_text_cached(s, gsp_ham_toolbox_sw_detail_range_set_text, buffer);
    set_text_cached(s, gsp_ham_toolbox_sw_detail_usage_set_text, selected->usage);
    snprintf(buffer, sizeof(buffer), "当前 %02d:%02d · 太阳高度 %.0f°",
             local.tm_hour, local.tm_min, elevation);
    set_text_cached(s, gsp_ham_toolbox_sw_detail_now_set_text, buffer);
    const time_t local_shifted = now + (time_t)llround((double)s->settings.timezone_hours * 3600.0);
    const struct tm *lt = gmtime(&local_shifted);
    const int64_t local_midnight_utc = lt
        ? (int64_t)now - (lt->tm_hour * 3600 + lt->tm_min * 60 + lt->tm_sec)
          - (int64_t)llround((double)s->settings.timezone_hours * 3600.0)
        : (int64_t)now;
    for (int hour = 0; hour < 24; ++hour) {
        const long long sample = (long long)local_midnight_utc + hour * 3600LL;
        const int hour_condition = ham_hf_condition_with_weather(
            selected, ham_solar_elevation_deg(lat, lon, sample), &space);
        set_color_cached(s, s_sw_bar_fns[hour],
                         hour_condition == 2 ? COLOR_TEAL :
                         (hour_condition == 1 ? COLOR_AMBER : 0x344A5Cu));
    }
    set_text_cached(s, gsp_ham_toolbox_sw_detail_legend_set_text,
                    "青绿 = 优    琥珀 = 良    深蓝 = 差");
    set_text_cached(s, gsp_ham_toolbox_sw_detail_note_set_text,
                    space.valid
                        ? "综合 N0NBH 太阳黑子、F10.7 与地磁活动估算；本地时间 24 小时趋势供参考。"
                        : "太阳活动数据离线；当前按昼夜和本地太阳高度估算传播趋势。");
}

static const char *const s_cw_key_groups[10] = {
    "./-", "ABC", "DEF", "GHI", "JKL", "MNO", "PQRS", "TUV", "WXYZ", " "
};
static const char *const s_cw_key_digits[10] = {
    "1", "2", "3", "4", "5", "6", "7", "8", "9", "0"
};

static bool cw_call_token_valid(const char *token, size_t length, bool *has_digit)
{
    bool alpha = false, digit = false;
    for (size_t i = 0; i < length; ++i) {
        const char c = token[i];
        if (c >= 'A' && c <= 'Z') alpha = true;
        else if (c >= '0' && c <= '9') digit = true;
        else if (c != '/') return false;
    }
    *has_digit = digit;
    return length >= 3 && length <= 10 && alpha;
}

static bool cw_call_word_common(const char *token)
{
    static const char *const common[] = {
        "CQ", "DE", "QRZ", "PSE", "TEST", "TNX", "RST", "RIG", "ANT", "QSO"
    };
    for (size_t i = 0; i < sizeof(common) / sizeof(common[0]); ++i)
        if (strcmp(token, common[i]) == 0) return true;
    return false;
}

static void cw_extract_callsign(const char *text, char *out, size_t capacity)
{
    char best[16] = "";
    int best_score = -1;
    char token[16];
    size_t token_length = 0;
    const char *ptr = text ? text : "";
    for (;;) {
        char c = *ptr++;
        if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
        const bool token_char = (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '/';
        if (token_char && token_length + 1 < sizeof(token)) {
            token[token_length++] = c;
            continue;
        }
        if (token_char) {
            token_length = 0;
            continue;
        }
        if (token_length > 0) {
            token[token_length] = '\0';
            bool has_digit = false;
            if (cw_call_token_valid(token, token_length, &has_digit) &&
                    (has_digit || !cw_call_word_common(token))) {
                const int score = (has_digit ? 100 : 0) + (int)token_length;
                if (score > best_score) {
                    best_score = score;
                    snprintf(best, sizeof(best), "%s", token);
                }
            }
            token_length = 0;
        }
        if (c == '\0') break;
    }
    snprintf(out, capacity, "%s", best[0] ? best : "CALL");
}

static void cw_candidate_text(const struct app_ham *s, int index, char *out, size_t capacity)
{
    char callsign[16];
    cw_extract_callsign(s->cw_text, callsign, sizeof(callsign));
    switch (index) {
    case 0: snprintf(out, capacity, "CQ CQ DE %s K", callsign); break;
    case 1: snprintf(out, capacity, "CQ CQ CQ DE %s PSE K", callsign); break;
    case 2: snprintf(out, capacity, "QRZ? DE %s K", callsign); break;
    default: snprintf(out, capacity, "%s TU 73", callsign); break;
    }
}

static void cw_candidate_label(const struct app_ham *s, int index, char *out, size_t capacity)
{
    char callsign[16];
    cw_extract_callsign(s->cw_text, callsign, sizeof(callsign));
    switch (index) {
    case 0: snprintf(out, capacity, "CQ DE %s K", callsign); break;
    case 1: snprintf(out, capacity, "CQ×3 %s", callsign); break;
    case 2: snprintf(out, capacity, "QRZ? %s", callsign); break;
    default: snprintf(out, capacity, "%s TU 73", callsign); break;
    }
}

static void cw_normalize_text(char *text)
{
    char normalized[160];
    size_t used = 0;
    bool pending_space = false;
    for (const char *p = text; p && *p; ++p) {
        char c = *p;
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
            if (used > 0) pending_space = true;
            continue;
        }
        if (pending_space && used + 1 < sizeof(normalized)) {
            normalized[used++] = ' ';
            pending_space = false;
        }
        if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
        if (used + 1 < sizeof(normalized)) normalized[used++] = c;
    }
    normalized[used] = '\0';
    copy_text(text, 160, normalized);
}

static void refresh_cw_keyboard(struct app_ham *s)
{
    static const ham_text_fn_t key_fns[10] = {
        gsp_ham_toolbox_cwk_key0_set_text, gsp_ham_toolbox_cwk_key1_set_text,
        gsp_ham_toolbox_cwk_key2_set_text, gsp_ham_toolbox_cwk_key3_set_text,
        gsp_ham_toolbox_cwk_key4_set_text, gsp_ham_toolbox_cwk_key5_set_text,
        gsp_ham_toolbox_cwk_key6_set_text, gsp_ham_toolbox_cwk_key7_set_text,
        gsp_ham_toolbox_cwk_key8_set_text, gsp_ham_toolbox_cwk_key9_set_text,
    };
    for (int i = 0; i < 10; ++i) {
        set_text_cached(s, key_fns[i], s->cw_digit_mode ? s_cw_key_digits[i]
                         : (i == 9 ? "空格" : s_cw_key_groups[i]));
    }
    set_text_cached(s, gsp_ham_toolbox_cwk_mode_label_set_text,
                    s->cw_digit_mode ? "数字模式" : "字母模式");
    set_text_cached(s, gsp_ham_toolbox_cwk_mode_set_text,
                    s->cw_digit_mode ? "切到字母" : "切到数字");
    set_text_cached(s, gsp_ham_toolbox_cwk_text_set_text,
                    s->kb_buf[0] ? s->kb_buf : "输入呼号或文本…");
}

static void refresh_cw(struct app_ham *s)
{
    ham_morse_encode(s->cw_text, s->cw_code, sizeof(s->cw_code));
    set_text_cached(s, gsp_ham_toolbox_cw_text_set_text,
                    s->cw_text[0] ? s->cw_text : "点击输入呼号或文本…");
    set_text_cached(s, gsp_ham_toolbox_cw_code_set_text, s->cw_code);
    static const ham_text_fn_t quick_fns[4] = {
        gsp_ham_toolbox_cw_quick0_set_text, gsp_ham_toolbox_cw_quick1_set_text,
        gsp_ham_toolbox_cw_quick2_set_text, gsp_ham_toolbox_cw_quick3_set_text,
    };
    for (int i = 0; i < 4; ++i) {
        char label[48];
        cw_candidate_label(s, i, label, sizeof(label));
        set_text_cached(s, quick_fns[i], label);
    }
    app_media_cw_t cw;
    svc_cw_get(s, &cw);
    set_text_cached(s, gsp_ham_toolbox_cw_listen_state_set_text,
                    cw.status[0] ? cw.status : "未开始");
    set_color_cached(s, gsp_ham_toolbox_cw_listen_state_set_color_rgb888,
                     cw.listening ? COLOR_TEAL : (cw.playing_tone ? COLOR_AMBER : COLOR_MUTED));
    set_text_cached(s, gsp_ham_toolbox_cw_decoded_set_text,
                    cw.decoded[0] ? cw.decoded : "等待接收 CW 信号…");
    set_text_cached(s, gsp_ham_toolbox_cw_listen_btn_set_text,
                    cw.listening ? "停止收听" : "开始收听");
}

static void sat_project(double lat_deg, double lon_deg, double radius,
                        double view_lat_deg, double view_lon_deg,
                        float *out_x, float *out_y, bool *out_front)
{
    const double d2r = 3.14159265358979323846 / 180.0;
    const double lat = lat_deg * d2r;
    const double lon = (lon_deg - view_lon_deg) * d2r;
    const double lat0 = view_lat_deg * d2r;
    const double x = cos(lat) * sin(lon);
    const double y = sin(lat);
    const double z = cos(lat) * cos(lon);
    const double y2 = y * cos(lat0) - z * sin(lat0);
    const double z2 = y * sin(lat0) + z * cos(lat0);
    if (out_x) *out_x = (float)(x * radius);
    if (out_y) *out_y = (float)(y2 * radius);
    if (out_front) *out_front = z2 >= 0.02;
}

static bool sat_row_less(const sat_pass_row_t *a, const sat_pass_row_t *b)
{
    if (a->valid != b->valid) return a->valid;
    if (a->aos_unix != b->aos_unix) return a->aos_unix < b->aos_unix;
    return a->norad < b->norad;
}

static void sat_build_overview(struct app_ham *s, int64_t now,
                               double lat, double lon, double alt)
{
    s->sat_row_count = 0;
    for (unsigned i = 0; i < s->tracked_count; ++i) {
        sat_pass_row_t row;
        memset(&row, 0, sizeof(row));
        row.norad = s->tracked[i];
        row.tracked_index = i;
        row.aos_unix = INT64_MAX;
        snprintf(row.name, sizeof(row.name), "#%u", (unsigned)row.norad);
        ham_sat_gp_t gp;
        if (svc_sat_find(s, row.norad, &gp)) {
            copy_text(row.name, sizeof(row.name), gp.name);
            ham_sat_position_t pos;
            if (ham_sat_gp_position(&gp, now, lat, lon, alt, &pos) && pos.elevation_deg > 0.0) {
                row.valid = true;
                row.overhead = true;
                row.aos_unix = now;
                row.max_elevation_deg = (float)pos.elevation_deg;
            } else {
                ham_sat_pass_t pass;
                if (ham_sat_gp_predict_passes(&gp, now, 24, lat, lon, alt, &pass, 1) > 0) {
                    row.valid = true;
                    row.aos_unix = pass.aos_unix;
                    row.max_elevation_deg = pass.max_elevation_deg;
                }
            }
        }
        s->sat_rows[s->sat_row_count++] = row;
    }
    for (unsigned i = 1; i < s->sat_row_count; ++i) {
        const sat_pass_row_t key = s->sat_rows[i];
        unsigned j = i;
        while (j > 0 && sat_row_less(&key, &s->sat_rows[j - 1])) {
            s->sat_rows[j] = s->sat_rows[j - 1];
            --j;
        }
        s->sat_rows[j] = key;
    }
    const unsigned pages = (s->sat_row_count + SAT_LIST_PAGE_SIZE - 1) / SAT_LIST_PAGE_SIZE;
    if (s->sat_list_page >= pages) s->sat_list_page = pages ? pages - 1 : 0;
}

static bool sat_build_orbit_trace(struct app_ham *s, const ham_sat_gp_t *gp,
                                  int64_t now, sat_orbit_trace_t *trace, bool selected)
{
    if (!s || !gp || !trace || gp->mean_motion <= 0.0f) return false;
    memset(trace, 0, sizeof(*trace));
    const double period = 86400.0 / (double)gp->mean_motion;
    for (unsigned i = 0; i < SAT_ORBIT_POINTS; ++i) {
        const int64_t sample = now + (int64_t)llround(
            (((double)i / (double)SAT_ORBIT_POINTS) - 0.5) * period);
        ham_sat_position_t pos;
        if (!ham_sat_gp_position(gp, sample, 0.0, 0.0, 0.0, &pos)) return false;
        double radius = 1.0 + (pos.sub_alt_km / 6371.0) * 3.0;
        if (radius > 1.5) radius = 1.5;
        bool front = false;
        sat_project(pos.sub_lat_deg, pos.sub_lon_deg, radius,
                    s->sat_view_lat, s->sat_view_lon,
                    &trace->x[i], &trace->y[i], &front);
        trace->front[i] = front ? 1 : 0;
    }
    ham_sat_position_t current;
    if (ham_sat_gp_position(gp, now, s->sat_view_lat, s->sat_view_lon,
                            s->sat_view_alt, &current)) {
        trace->overhead = current.elevation_deg > 0.0;
        double radius = 1.0 + (current.sub_alt_km / 6371.0) * 3.0;
        if (radius > 1.5) radius = 1.5;
        bool front = false;
        sat_project(current.sub_lat_deg, current.sub_lon_deg, radius,
                    s->sat_view_lat, s->sat_view_lon,
                    &trace->cur_x, &trace->cur_y, &front);
        trace->cur_front = front;
    }
    trace->selected = selected;
    trace->valid = true;
    return true;
}

static void sat_build_orbit_views(struct app_ham *s, int64_t now)
{
    s->sat_orbit_trace_count = 0;
    const unsigned limit = SAT_ORBIT_MAX_VISIBLE - 1;
    for (unsigned i = 0; i < s->sat_row_count && s->sat_orbit_trace_count < limit; ++i) {
        const sat_pass_row_t *row = &s->sat_rows[i];
        if (row->tracked_index == s->sat_selected) continue;
        ham_sat_gp_t gp;
        if (!svc_sat_find(s, row->norad, &gp)) continue;
        if (sat_build_orbit_trace(s, &gp, now,
                                  &s->sat_orbits[s->sat_orbit_trace_count], false)) {
            s->sat_orbit_trace_count++;
        }
    }
    if (s->sat_gp_valid && s->sat_orbit_trace_count < SAT_ORBIT_MAX_VISIBLE) {
        if (sat_build_orbit_trace(s, &s->sat_gp, now,
                                  &s->sat_orbits[s->sat_orbit_trace_count], true)) {
            s->sat_orbit_trace_count++;
        }
    }
}

static void sat_recalculate(struct app_ham *s)
{
    s->sat_gp_valid = false;
    s->pass_count = 0;
    s->sat_pos_valid = false;
    double lat = 0.0, lon = 0.0, alt = 0.0;
    bool nmea = false;
    int satellites = 0;
    effective_location(s, &lat, &lon, &alt, &nmea, &satellites);
    s->sat_view_lat = lat;
    s->sat_view_lon = lon;
    s->sat_view_alt = alt;
    const int64_t now = (int64_t)time(NULL);
    if (s->tracked_count == 0) {
        s->sat_row_count = 0;
        s->sat_orbit_trace_count = 0;
        s->sat_dirty = false;
        s->sat_recalc_ticks = 0;
        return;
    }
    s->sat_selected %= s->tracked_count;
    s->sat_gp_valid = svc_sat_find(s, s->tracked[s->sat_selected], &s->sat_gp);
    if (s->sat_gp_valid) {
        s->sat_pos_valid = ham_sat_gp_position(&s->sat_gp, now, lat, lon, alt, &s->sat_pos);
        s->pass_count = (unsigned)ham_sat_gp_predict_passes(
            &s->sat_gp, now, 24, lat, lon, alt, s->passes, 3);
    }
    sat_build_overview(s, now, lat, lon, alt);
    sat_build_orbit_views(s, now);
    s->sat_dirty = false;
    s->sat_recalc_ticks = 0;
}

static void sat_refresh_shared_info(struct app_ham *s, double lat, double lon,
                                    double alt, bool nmea,
                                    ham_text_fn_t info_fn, ham_text_fn_t ephem_fn,
                                    ham_text_fn_t location_fn)
{
    char buffer[200];
    const char *mode = "通用轨道";
    const char *down = "目录未含";
    const char *up = "目录未含";
    switch (s->sat_gp.norad) {
    case 25544: mode = "FM/APRS"; down = "145.800"; up = "145.990"; break;
    case 27607: mode = "FM"; down = "436.795"; up = "145.850"; break;
    case 43017: mode = "FM"; down = "145.960"; up = "435.250"; break;
    case 39444: mode = "线性"; down = "145.935"; up = "435.150"; break;
    case 44909: mode = "线性"; down = "145.965"; up = "435.640"; break;
    case 50466: mode = "线性/FM"; down = "145.725"; up = "435.575"; break;
    case 53109: mode = "数字"; down = "435.310"; up = "435.310"; break;
    case 61781: mode = "FM/线性"; down = "435.200"; up = "145.925"; break;
    default: break;
    }
    snprintf(buffer, sizeof(buffer), "%s · 下行 %s MHz · 上行 %s MHz", mode, down, up);
    set_text_cached(s, info_fn, buffer);
    app_media_ephemeris_t ephem;
    svc_ephemeris_get(s, &ephem);
    snprintf(buffer, sizeof(buffer), "星历 %s · %u 颗 · %s",
             ephem.date[0] ? ephem.date : "内置", (unsigned)svc_sat_count(s), ephem.message);
    set_text_cached(s, ephem_fn, buffer);
    snprintf(buffer, sizeof(buffer), "观测点：%s %.2f°%c %.2f°%c · %.0fm%s",
             ham_city_name(lat, lon), fabs(lat), lat >= 0 ? 'N' : 'S',
             fabs(lon), lon >= 0 ? 'E' : 'W', alt, nmea ? " · NMEA" : "");
    set_text_cached(s, location_fn, buffer);
}

static void sat_update_pass_lines(struct app_ham *s, int64_t now,
                                  ham_text_fn_t pass0_fn, ham_text_fn_t pass1_fn,
                                  ham_text_fn_t pass2_fn, ham_text_fn_t time_fn)
{
    char buffer[200];
    const bool overhead = s->sat_pos_valid && s->sat_pos.elevation_deg > 0.0;
    for (int i = 0; i < 3; ++i) {
        buffer[0] = '\0';
        if ((unsigned)i < s->pass_count) {
            const ham_sat_pass_t *pass = &s->passes[i];
            char aos[20], los[20];
            format_local_time(s, pass->aos_unix, false, aos, sizeof(aos));
            format_local_time(s, pass->los_unix, false, los, sizeof(los));
            const unsigned minutes = (unsigned)((pass->los_unix - pass->aos_unix + 30) / 60);
            snprintf(buffer, sizeof(buffer), "%s  %s-%s · 最大 %.0f° · %u分",
                     i == 0 ? (overhead ? "当前" : "下次") : "预告", aos, los,
                     pass->max_elevation_deg, minutes);
        } else if (i == 0) {
            copy_text(buffer, sizeof(buffer), overhead ? "正在过境" : "24 小时内无可见过境");
        }
        if (i == 0) set_text_cached(s, pass0_fn, buffer);
        else if (i == 1) set_text_cached(s, pass1_fn, buffer);
        else set_text_cached(s, pass2_fn, buffer);
    }
    if (s->pass_count > 0) {
        char tbuf[20];
        format_local_time(s, s->passes[0].aos_unix, true, tbuf, sizeof(tbuf));
        snprintf(buffer, sizeof(buffer), "过境时刻：%s（当地时间）", tbuf);
    } else {
        copy_text(buffer, sizeof(buffer), "过境时间均为当地时间");
    }
    set_text_cached(s, time_fn, buffer);
}

static void refresh_sat(struct app_ham *s)
{
    if (s->sat_dirty || s->sat_recalc_ticks++ >= 120) {
        sat_recalculate(s);
    }
    char buffer[200];
    if (s->tracked_count == 0) {
        set_text_cached(s, gsp_ham_toolbox_sat_name_set_text, "尚未关注卫星");
        set_text_cached(s, gsp_ham_toolbox_sat_azel_set_text, "点击右上角“检索”添加关注");
        set_text_cached(s, gsp_ham_toolbox_sat_state_set_text, "关注列表为空");
        set_color_cached(s, gsp_ham_toolbox_sat_state_set_color_rgb888, COLOR_MUTED);
        set_text_cached(s, gsp_ham_toolbox_sat_pass0_set_text, "");
        set_text_cached(s, gsp_ham_toolbox_sat_pass1_set_text, "");
        set_text_cached(s, gsp_ham_toolbox_sat_pass2_set_text, "");
        set_text_cached(s, gsp_ham_toolbox_sat_time_set_text, "无关注卫星");
        remember_error(s, gsp_ham_toolbox_sat_sky_canvas_invalidate(s->ui));
        return;
    }
    if (!s->sat_gp_valid) {
        set_text_cached(s, gsp_ham_toolbox_sat_name_set_text, "星历中未找到该卫星");
        set_text_cached(s, gsp_ham_toolbox_sat_azel_set_text, "请重新检索并添加");
        set_text_cached(s, gsp_ham_toolbox_sat_state_set_text, "无轨道数据");
        set_color_cached(s, gsp_ham_toolbox_sat_state_set_color_rgb888, COLOR_RED);
        set_text_cached(s, gsp_ham_toolbox_sat_pass0_set_text, "");
        set_text_cached(s, gsp_ham_toolbox_sat_pass1_set_text, "");
        set_text_cached(s, gsp_ham_toolbox_sat_pass2_set_text, "");
        remember_error(s, gsp_ham_toolbox_sat_sky_canvas_invalidate(s->ui));
        return;
    }
    snprintf(buffer, sizeof(buffer), "%s · #%u [%u/%u]", s->sat_gp.name,
             (unsigned)s->sat_gp.norad, s->sat_selected + 1, s->tracked_count);
    set_text_cached(s, gsp_ham_toolbox_sat_name_set_text, buffer);
    const int64_t now = (int64_t)time(NULL);
    if (s->sat_pos_valid) {
        snprintf(buffer, sizeof(buffer), "方位 %.0f° · 仰角 %+.0f°",
                 s->sat_pos.azimuth_deg, s->sat_pos.elevation_deg);
        set_text_cached(s, gsp_ham_toolbox_sat_azel_set_text, buffer);
    }
    const bool overhead = s->sat_pos_valid && s->sat_pos.elevation_deg > 0.0;
    if (overhead) {
        snprintf(buffer, sizeof(buffer), "过境中 · 仰角 %.0f°", s->sat_pos.elevation_deg);
        set_text_cached(s, gsp_ham_toolbox_sat_state_set_text, buffer);
        set_color_cached(s, gsp_ham_toolbox_sat_state_set_color_rgb888, COLOR_TEAL);
    } else if (s->pass_count > 0) {
        int64_t wait = s->passes[0].aos_unix - now;
        if (wait < 0) wait = 0;
        snprintf(buffer, sizeof(buffer), "等待过境 · %02lld:%02lld", (long long)(wait / 3600),
                 (long long)((wait % 3600) / 60));
        set_text_cached(s, gsp_ham_toolbox_sat_state_set_text, buffer);
        set_color_cached(s, gsp_ham_toolbox_sat_state_set_color_rgb888, COLOR_AMBER);
    } else {
        set_text_cached(s, gsp_ham_toolbox_sat_state_set_text, "24 小时内无可见过境");
        set_color_cached(s, gsp_ham_toolbox_sat_state_set_color_rgb888, COLOR_MUTED);
    }
    if (s->pass_count > 0) {
        const ham_sat_pass_t *pass = &s->passes[0];
        char aos[20];
        format_local_time(s, pass->aos_unix, false, aos, sizeof(aos));
        snprintf(buffer, sizeof(buffer), "%s %s · 最大 %.0f°",
                 overhead ? "当前" : "下次", aos, pass->max_elevation_deg);
    } else {
        copy_text(buffer, sizeof(buffer), overhead ? "当前正在过境" : "24 小时内无可见过境");
    }
    set_text_cached(s, gsp_ham_toolbox_sat_pass0_set_text, buffer);
    snprintf(buffer, sizeof(buffer), "已关注 %u 颗 · 优先绘制", s->tracked_count);
    set_text_cached(s, gsp_ham_toolbox_sat_pass1_set_text, buffer);
    copy_text(buffer, sizeof(buffer), "中央下滑进入过境列表");
    set_text_cached(s, gsp_ham_toolbox_sat_pass2_set_text, buffer);
    copy_text(buffer, sizeof(buffer), "过境时刻为当地时间");
    set_text_cached(s, gsp_ham_toolbox_sat_time_set_text, buffer);
    double lat, lon, alt;
    bool nmea;
    int satellites;
    effective_location(s, &lat, &lon, &alt, &nmea, &satellites);
    sat_refresh_shared_info(s, lat, lon, alt, nmea,
                            gsp_ham_toolbox_sat_info_set_text,
                            gsp_ham_toolbox_sat_ephem_set_text,
                            gsp_ham_toolbox_sat_location_set_text);
    remember_error(s, gsp_ham_toolbox_sat_sky_canvas_invalidate(s->ui));
}

static void refresh_sat_detail(struct app_ham *s)
{
    if (s->sat_dirty || s->sat_recalc_ticks++ >= 120) {
        sat_recalculate(s);
    }
    char buffer[200];
    if (s->tracked_count == 0) {
        set_text_cached(s, gsp_ham_toolbox_sat_detail_name_set_text, "尚未关注卫星");
        set_text_cached(s, gsp_ham_toolbox_sat_detail_azel_set_text, "返回关注列表并添加卫星");
        set_text_cached(s, gsp_ham_toolbox_sat_detail_state_set_text, "无详情");
        set_color_cached(s, gsp_ham_toolbox_sat_detail_state_set_color_rgb888, COLOR_MUTED);
        return;
    }
    if (!s->sat_gp_valid) {
        set_text_cached(s, gsp_ham_toolbox_sat_detail_name_set_text, "星历中未找到该卫星");
        set_text_cached(s, gsp_ham_toolbox_sat_detail_azel_set_text, "请重新检索并添加");
        set_text_cached(s, gsp_ham_toolbox_sat_detail_state_set_text, "无轨道数据");
        set_color_cached(s, gsp_ham_toolbox_sat_detail_state_set_color_rgb888, COLOR_RED);
        return;
    }
    snprintf(buffer, sizeof(buffer), "%s · #%u [%u/%u]", s->sat_gp.name,
             (unsigned)s->sat_gp.norad, s->sat_selected + 1, s->tracked_count);
    set_text_cached(s, gsp_ham_toolbox_sat_detail_name_set_text, buffer);
    const int64_t now = (int64_t)time(NULL);
    if (s->sat_pos_valid) {
        snprintf(buffer, sizeof(buffer), "方位 %.0f° · 仰角 %+.0f°",
                 s->sat_pos.azimuth_deg, s->sat_pos.elevation_deg);
        set_text_cached(s, gsp_ham_toolbox_sat_detail_azel_set_text, buffer);
    }
    const bool overhead = s->sat_pos_valid && s->sat_pos.elevation_deg > 0.0;
    if (overhead) {
        snprintf(buffer, sizeof(buffer), "过境中 · 仰角 %.0f°", s->sat_pos.elevation_deg);
        set_text_cached(s, gsp_ham_toolbox_sat_detail_state_set_text, buffer);
        set_color_cached(s, gsp_ham_toolbox_sat_detail_state_set_color_rgb888, COLOR_TEAL);
    } else if (s->pass_count > 0) {
        int64_t wait = s->passes[0].aos_unix - now;
        if (wait < 0) wait = 0;
        snprintf(buffer, sizeof(buffer), "等待过境 · %02lld:%02lld", (long long)(wait / 3600),
                 (long long)((wait % 3600) / 60));
        set_text_cached(s, gsp_ham_toolbox_sat_detail_state_set_text, buffer);
        set_color_cached(s, gsp_ham_toolbox_sat_detail_state_set_color_rgb888, COLOR_AMBER);
    } else {
        set_text_cached(s, gsp_ham_toolbox_sat_detail_state_set_text, "24 小时内无可见过境");
        set_color_cached(s, gsp_ham_toolbox_sat_detail_state_set_color_rgb888, COLOR_MUTED);
    }
    sat_update_pass_lines(s, now,
                          gsp_ham_toolbox_sat_detail_pass0_set_text,
                          gsp_ham_toolbox_sat_detail_pass1_set_text,
                          gsp_ham_toolbox_sat_detail_pass2_set_text,
                          gsp_ham_toolbox_sat_detail_time_set_text);
    double lat, lon, alt;
    bool nmea;
    int satellites;
    effective_location(s, &lat, &lon, &alt, &nmea, &satellites);
    sat_refresh_shared_info(s, lat, lon, alt, nmea,
                            gsp_ham_toolbox_sat_detail_info_set_text,
                            gsp_ham_toolbox_sat_detail_ephem_set_text,
                            gsp_ham_toolbox_sat_detail_location_set_text);
}

static void refresh_sat_list(struct app_ham *s)
{
    if (s->sat_dirty || s->sat_recalc_ticks++ >= 120) {
        sat_recalculate(s);
    }
    static const ham_text_fn_t row_fns[SAT_LIST_PAGE_SIZE] = {
        gsp_ham_toolbox_sat_list0_set_text, gsp_ham_toolbox_sat_list1_set_text,
        gsp_ham_toolbox_sat_list2_set_text, gsp_ham_toolbox_sat_list3_set_text,
        gsp_ham_toolbox_sat_list4_set_text,
    };
    const unsigned pages = (s->sat_row_count + SAT_LIST_PAGE_SIZE - 1) / SAT_LIST_PAGE_SIZE;
    if (s->sat_list_page >= pages) s->sat_list_page = pages ? pages - 1 : 0;
    const unsigned base = s->sat_list_page * SAT_LIST_PAGE_SIZE;
    const int64_t now = (int64_t)time(NULL);
    char buffer[180];
    for (unsigned i = 0; i < SAT_LIST_PAGE_SIZE; ++i) {
        const unsigned index = base + i;
        buffer[0] = '\0';
        if (index < s->sat_row_count) {
            const sat_pass_row_t *row = &s->sat_rows[index];
            const char *mark = row->tracked_index == s->sat_selected ? "● " : "  ";
            if (!row->valid) {
                snprintf(buffer, sizeof(buffer), "%s24h无过境 · %s", mark, row->name);
            } else if (row->overhead) {
                snprintf(buffer, sizeof(buffer), "%s过境中 · %s · 仰角 %.0f°",
                         mark, row->name, row->max_elevation_deg);
            } else {
                const int64_t wait = row->aos_unix > now ? row->aos_unix - now : 0;
                char wait_text[24], aos[12];
                if (wait < 3600) {
                    snprintf(wait_text, sizeof(wait_text), "%lld分",
                             (long long)((wait + 59) / 60));
                } else {
                    snprintf(wait_text, sizeof(wait_text), "%lld:%02lld",
                             (long long)(wait / 3600), (long long)((wait % 3600) / 60));
                }
                format_local_time(s, row->aos_unix, false, aos, sizeof(aos));
                snprintf(buffer, sizeof(buffer), "%s%s后 %s · %s · %.0f°",
                         mark, wait_text, aos, row->name, row->max_elevation_deg);
            }
        } else if (i == 0) {
            copy_text(buffer, sizeof(buffer),
                      s->tracked_count ? "本页无关注卫星" : "尚未关注卫星，点击 3D 页“检索”添加");
        }
        set_text_cached(s, row_fns[i], buffer);
    }
    snprintf(buffer, sizeof(buffer), "第 %u / %u 页",
             pages ? s->sat_list_page + 1 : 0, pages);
    set_text_cached(s, gsp_ham_toolbox_sat_list_page_label_set_text, buffer);
}

static void sat_search_refresh(struct app_ham *s)
{
    s->search_total = 0;
    memset(s->search_results, 0, sizeof(s->search_results));
    size_t got = 0;
    if (s->search_query[0]) {
        got = svc_sat_search(s, s->search_query, (size_t)s->search_offset,
                             s->search_results, SEARCH_PAGE_SIZE, &s->search_total);
    }
    if ((int)s->search_offset >= (int)s->search_total && s->search_total > 0) {
        s->search_offset = ((int)s->search_total - 1) / SEARCH_PAGE_SIZE * SEARCH_PAGE_SIZE;
        (void)svc_sat_search(s, s->search_query, (size_t)s->search_offset,
                             s->search_results, SEARCH_PAGE_SIZE, &s->search_total);
    }
    char buffer[180];
    if (!s->search_query[0]) {
        copy_text(buffer, sizeof(buffer), "点击下方输入框，按名称或 NORAD 编号检索");
    } else {
        snprintf(buffer, sizeof(buffer), "“%s”找到 %u 条 · 自定义列表 %u / 32",
                 s->search_query, (unsigned)s->search_total, s->tracked_count);
    }
    set_text_cached(s, gsp_ham_toolbox_sat_search_summary_set_text, buffer);
    set_text_cached(s, gsp_ham_toolbox_sat_search_edit_set_text,
                    s->search_query[0] ? s->search_query : "输入名称或编号…");
    static const ham_text_fn_t row_fns[5] = {
        gsp_ham_toolbox_sat_search_row0_set_text, gsp_ham_toolbox_sat_search_row1_set_text,
        gsp_ham_toolbox_sat_search_row2_set_text, gsp_ham_toolbox_sat_search_row3_set_text,
        gsp_ham_toolbox_sat_search_row4_set_text,
    };
    for (int i = 0; i < 5; ++i) {
        buffer[0] = '\0';
        if ((size_t)i < got) {
            snprintf(buffer, sizeof(buffer), "#%u  %s", (unsigned)s->search_results[i].norad,
                     s->search_results[i].name);
        }
        set_text_cached(s, row_fns[i], buffer);
    }
    if (s->search_query[0]) {
        const int page = s->search_offset / SEARCH_PAGE_SIZE + 1;
        const int pages = (int)((s->search_total + SEARCH_PAGE_SIZE - 1) / SEARCH_PAGE_SIZE);
        snprintf(buffer, sizeof(buffer), "第 %d / %d 页 · 共 %u 条", page, pages > 0 ? pages : 1,
                 (unsigned)s->search_total);
    } else {
        copy_text(buffer, sizeof(buffer), "结果 0");
    }
    set_text_cached(s, gsp_ham_toolbox_sat_search_page_label_set_text, buffer);
    s->search_ran = true;
}

static void refresh_sstv(struct app_ham *s)
{
    app_media_sstv_t st;
    svc_sstv_get(s, &st);
    set_text_cached(s, gsp_ham_toolbox_sstv_status_set_text,
                    st.status[0] ? st.status : "Robot36 · 等待操作");
    set_color_cached(s, gsp_ham_toolbox_sstv_status_set_color_rgb888,
                     (st.receiving || st.transmitting) ? COLOR_AMBER :
                     ((st.has_image || st.camera_ready) ? COLOR_TEAL : COLOR_MUTED));
    set_text_cached(s, gsp_ham_toolbox_sstv_rx_toggle_set_text,
                    st.receiving ? "停止接收" : "开始接收");
    set_text_cached(s, gsp_ham_toolbox_sstv_camera_set_text,
                    st.camera_ready ? "重新取图" : "摄像头取图");
    set_text_cached(s, gsp_ham_toolbox_sstv_replay_set_text,
                    st.has_recording ? "重解录音" : "无录音");
    remember_error(s, gsp_ham_toolbox_sstv_canvas_canvas_invalidate(s->ui));
}

static void fmo_set_visible(struct app_ham *s, gsp_component_key_t key, bool visible)
{
    remember_error(s, esp_gsp_component_set_visible(s->ui, key, visible));
}

static unsigned fmo_text_width_est(const char *text, unsigned font_size)
{
    if (!text) return 0;
    const unsigned char *p = (const unsigned char *)text;
    unsigned width = 0;
    while (*p) {
        unsigned step = 1;
        unsigned factor = 55;
        if (*p >= 0xF0u) {
            step = 4;
            factor = 100;
        } else if (*p >= 0xE0u) {
            step = 3;
            factor = 100;
        } else if (*p >= 0xC0u) {
            step = 2;
            factor = 60;
        } else if (*p == ' ') {
            factor = 32;
        } else if (*p >= '0' && *p <= '9') {
            factor = 58;
        } else if (*p >= 'A' && *p <= 'Z') {
            factor = 64;
        } else if (*p >= 'a' && *p <= 'z') {
            factor = 56;
        }
        width += font_size * factor / 100U;
        p += step;
    }
    return width;
}

static void fmo_update_qth(struct app_ham *s, const char *address)
{
    const char *value = (address && address[0]) ? address : "-";
    if (strcmp(s->fmo_qth_text, value) != 0) {
        copy_text(s->fmo_qth_text, sizeof(s->fmo_qth_text), value);
        const unsigned width = fmo_text_width_est(value, 28);
        s->fmo_qth_scroll_limit = width > FMO_QTH_VIEW_WIDTH
                                      ? width - FMO_QTH_VIEW_WIDTH + 20U : 0U;
        s->fmo_qth_scroll_x = 0;
        s->fmo_qth_scroll_pause = 12;
        remember_error(s, esp_gsp_component_set_position(
            s->ui, GSP_HAM_TOOLBOX_OBJ_KEY_FMO_QTH, FMO_QTH_PADDING_X, 0));
    }
    set_text_cached(s, gsp_ham_toolbox_fmo_qth_set_text, value);
}

static bool fmo_grid_matches(const char *a, const char *b)
{
    if (!a || !b) return false;
    while (*a && *b) {
        while (*a == ' ' || *a == '\t') a++;
        while (*b == ' ' || *b == '\t') b++;
        if (!*a || !*b) break;
        if (toupper((unsigned char)*a) != toupper((unsigned char)*b)) return false;
        a++;
        b++;
    }
    while (*a == ' ' || *a == '\t') a++;
    while (*b == ' ' || *b == '\t') b++;
    return *a == '\0' && *b == '\0';
}

static void fmo_set_compass_sector(struct app_ham *s, int sector)
{
    if (sector < 0 || sector > 8) sector = 8;
    if (s->fmo_compass_sector == sector) return;
    static const gsp_component_key_t keys[8] = {
        GSP_HAM_TOOLBOX_OBJ_KEY_FMO_COMPASS0,
        GSP_HAM_TOOLBOX_OBJ_KEY_FMO_COMPASS1,
        GSP_HAM_TOOLBOX_OBJ_KEY_FMO_COMPASS2,
        GSP_HAM_TOOLBOX_OBJ_KEY_FMO_COMPASS3,
        GSP_HAM_TOOLBOX_OBJ_KEY_FMO_COMPASS4,
        GSP_HAM_TOOLBOX_OBJ_KEY_FMO_COMPASS5,
        GSP_HAM_TOOLBOX_OBJ_KEY_FMO_COMPASS6,
        GSP_HAM_TOOLBOX_OBJ_KEY_FMO_COMPASS7,
    };
    for (int i = 0; i < 8; ++i) fmo_set_visible(s, keys[i], sector == i);
    fmo_set_visible(s, GSP_HAM_TOOLBOX_OBJ_KEY_FMO_COMPASS_IDLE, sector == 8);
    s->fmo_compass_sector = sector;
}

static int32_t fmo_popup_address_center_for(const char *value)
{
    const unsigned width = fmo_text_width_est(value, FMO_POPUP_ADDRESS_FONT_SIZE);
    return width < FMO_POPUP_ADDRESS_VIEW_WIDTH
               ? (int32_t)((FMO_POPUP_ADDRESS_VIEW_WIDTH - width) / 2U)
               : 0;
}

static void fmo_reset_popup_address_scroll(struct app_ham *s)
{
    const char *value = s->fmo_popup_address_text[0]
                            ? s->fmo_popup_address_text : "-";
    s->fmo_popup_address_center_x = fmo_popup_address_center_for(value);
    s->fmo_popup_address_x = s->fmo_popup_address_center_x;
    s->fmo_popup_address_scroll_pause = 12;
    remember_error(s, esp_gsp_component_set_position(
        s->ui, GSP_HAM_TOOLBOX_OBJ_KEY_FMO_POPUP_ADDRESS,
        s->fmo_popup_address_x, 0));
}

static void fmo_update_popup_address(struct app_ham *s, const char *address)
{
    const char *value = (address && address[0]) ? address : "-";
    if (strcmp(s->fmo_popup_address_text, value) != 0) {
        copy_text(s->fmo_popup_address_text,
                  sizeof(s->fmo_popup_address_text), value);
        const unsigned width =
            fmo_text_width_est(value, FMO_POPUP_ADDRESS_FONT_SIZE);
        s->fmo_popup_address_scroll_limit =
            width > FMO_POPUP_ADDRESS_VIEW_WIDTH
                ? width - FMO_POPUP_ADDRESS_VIEW_WIDTH + 20U : 0U;
        fmo_reset_popup_address_scroll(s);
    }
    set_text_cached(s, gsp_ham_toolbox_fmo_popup_address_set_text, value);
}

static void fmo_render_tile_count(struct app_ham *s, const char *callsign,
                                  uint32_t count, bool known)
{
    if (!callsign || !callsign[0]) {
        fmo_set_visible(s, GSP_HAM_TOOLBOX_OBJ_KEY_FMO_QSO_STAR, false);
        fmo_set_visible(s, GSP_HAM_TOOLBOX_OBJ_KEY_FMO_QSO_NEW, false);
        fmo_set_visible(s, GSP_HAM_TOOLBOX_OBJ_KEY_FMO_QSO, true);
        set_text_cached(s, gsp_ham_toolbox_fmo_qso_set_text, "-");
        return;
    }
    if (known && count > 0) {
        char buffer[16];
        snprintf(buffer, sizeof(buffer), "%u", (unsigned)count);
        set_text_cached(s, gsp_ham_toolbox_fmo_qso_set_text, buffer);
        fmo_set_visible(s, GSP_HAM_TOOLBOX_OBJ_KEY_FMO_QSO, true);
        fmo_set_visible(s, GSP_HAM_TOOLBOX_OBJ_KEY_FMO_QSO_STAR, true);
        fmo_set_visible(s, GSP_HAM_TOOLBOX_OBJ_KEY_FMO_QSO_NEW, false);
        return;
    }
    fmo_set_visible(s, GSP_HAM_TOOLBOX_OBJ_KEY_FMO_QSO, false);
    fmo_set_visible(s, GSP_HAM_TOOLBOX_OBJ_KEY_FMO_QSO_STAR, false);
    fmo_set_visible(s, GSP_HAM_TOOLBOX_OBJ_KEY_FMO_QSO_NEW, true);
    set_text_cached(s, gsp_ham_toolbox_fmo_qso_new_set_text, "☆");
    (void)known;
}

static void fmo_render_popup_count(struct app_ham *s, const char *callsign,
                                   uint32_t count, bool known)
{
    if (!callsign || !callsign[0]) {
        fmo_set_visible(s, GSP_HAM_TOOLBOX_OBJ_KEY_FMO_POPUP_STAR, false);
        fmo_set_visible(s, GSP_HAM_TOOLBOX_OBJ_KEY_FMO_POPUP_COUNT, false);
        fmo_set_visible(s, GSP_HAM_TOOLBOX_OBJ_KEY_FMO_POPUP_STATUS, false);
        return;
    }
    if (known && count > 0) {
        char buffer[16];
        snprintf(buffer, sizeof(buffer), "%u", (unsigned)count);
        set_text_cached(s, gsp_ham_toolbox_fmo_popup_count_set_text, buffer);
        set_text_cached(s, gsp_ham_toolbox_fmo_popup_star_set_text, "★");
        fmo_set_visible(s, GSP_HAM_TOOLBOX_OBJ_KEY_FMO_POPUP_STAR, true);
        fmo_set_visible(s, GSP_HAM_TOOLBOX_OBJ_KEY_FMO_POPUP_COUNT, true);
        fmo_set_visible(s, GSP_HAM_TOOLBOX_OBJ_KEY_FMO_POPUP_STATUS, false);
        return;
    }
    set_text_cached(s, gsp_ham_toolbox_fmo_popup_star_set_text, "☆");
    fmo_set_visible(s, GSP_HAM_TOOLBOX_OBJ_KEY_FMO_POPUP_STAR, true);
    fmo_set_visible(s, GSP_HAM_TOOLBOX_OBJ_KEY_FMO_POPUP_COUNT, false);
    fmo_set_visible(s, GSP_HAM_TOOLBOX_OBJ_KEY_FMO_POPUP_STATUS, false);
    (void)known;
}

static void fmo_popup_hide(struct app_ham *s)
{
    s->fmo_popup_visible = false;
    s->fmo_popup_call_text[0] = '\0';
    fmo_set_visible(s, GSP_HAM_TOOLBOX_OBJ_KEY_FMO_POPUP_BACKDROP, false);
    fmo_set_visible(s, GSP_HAM_TOOLBOX_OBJ_KEY_FMO_POPUP, false);
}

static void fmo_server_popup_hide(struct app_ham *s)
{
    s->fmo_server_popup_open = false;
    fmo_set_visible(s, GSP_HAM_TOOLBOX_OBJ_KEY_FMO_SERVER_BACKDROP, false);
    fmo_set_visible(s, GSP_HAM_TOOLBOX_OBJ_KEY_FMO_PICK_PANEL, false);
}

static void fmo_leave_page(struct app_ham *s, unsigned target)
{
    if (s->page == PG_FMO && target != PG_FMO) {
        fmo_popup_hide(s);
        fmo_server_popup_hide(s);
    }
}

static void fmo_scroll_tick(esp_gsp_handle_t ui, void *ctx)
{
    (void)ui;
    struct app_ham *s = ctx;
    if (!s || s->page != PG_FMO || s->transitioning) return;
    if (s->fmo_qth_scroll_limit == 0) {
        if (s->fmo_qth_scroll_x) {
            s->fmo_qth_scroll_x = 0;
            remember_error(s, esp_gsp_component_set_position(
                s->ui, GSP_HAM_TOOLBOX_OBJ_KEY_FMO_QTH, FMO_QTH_PADDING_X, 0));
        }
    } else if (s->fmo_qth_scroll_pause) {
        s->fmo_qth_scroll_pause--;
    } else {
        s->fmo_qth_scroll_x += 2;
        if (s->fmo_qth_scroll_x >= s->fmo_qth_scroll_limit) {
            s->fmo_qth_scroll_x = 0;
            s->fmo_qth_scroll_pause = 15;
        }
        remember_error(s, esp_gsp_component_set_position(
            s->ui, GSP_HAM_TOOLBOX_OBJ_KEY_FMO_QTH,
            FMO_QTH_PADDING_X - (int32_t)s->fmo_qth_scroll_x, 0));
    }

    if (!s->fmo_popup_visible || s->fmo_popup_address_scroll_limit == 0) return;
    if (s->fmo_popup_address_scroll_pause) {
        s->fmo_popup_address_scroll_pause--;
        return;
    }
    s->fmo_popup_address_x -= 2;
    if (s->fmo_popup_address_x <=
            -(int32_t)s->fmo_popup_address_scroll_limit) {
        s->fmo_popup_address_x = s->fmo_popup_address_center_x;
        s->fmo_popup_address_scroll_pause = 15;
    }
    remember_error(s, esp_gsp_component_set_position(
        s->ui, GSP_HAM_TOOLBOX_OBJ_KEY_FMO_POPUP_ADDRESS,
        s->fmo_popup_address_x, 0));
}

static void fmo_picker_rows(const app_media_fmo_t *fmo, unsigned tab,
                            const ham_fmo_station_t **rows, unsigned *count)
{
    *rows = NULL;
    *count = 0;
    if (!fmo) return;
    if (tab == FMO_PICKER_ACTIVE) {
        *rows = fmo->view.active_stations;
        *count = fmo->view.active_station_count;
        return;
    }
    *rows = fmo->view.stations;
    unsigned available = fmo->view.station_count;
    if (tab == FMO_PICKER_FAVORITES) {
        unsigned favorites = 0;
        while (favorites < available && fmo->view.stations[favorites].favorite) {
            favorites++;
        }
        available = favorites;
    }
    *count = available;
}

static void refresh_fmo_server_picker(struct app_ham *s, const app_media_fmo_t *fmo)
{
    static const ham_text_fn_t pick_fns[5] = {
        gsp_ham_toolbox_fmo_pick0_set_text, gsp_ham_toolbox_fmo_pick1_set_text,
        gsp_ham_toolbox_fmo_pick2_set_text, gsp_ham_toolbox_fmo_pick3_set_text,
        gsp_ham_toolbox_fmo_pick4_set_text,
    };
    static const ham_rgb_fn_t tab_fns[3] = {
        gsp_ham_toolbox_fmo_pick_tab0_set_color_rgb888,
        gsp_ham_toolbox_fmo_pick_tab1_set_color_rgb888,
        gsp_ham_toolbox_fmo_pick_tab2_set_color_rgb888,
    };
    char buffer[160];
    const ham_fmo_station_t *rows = NULL;
    unsigned count = 0;
    fmo_picker_rows(fmo, s->fmo_picker_tab, &rows, &count);
    for (unsigned tab = 0; tab < 3; ++tab) {
        set_color_cached(s, tab_fns[tab],
                         s->fmo_picker_tab == tab ? COLOR_AMBER : COLOR_CARD);
    }
    const unsigned pages = (count + 4U) / 5U;
    const unsigned page_count = pages ? pages : 1U;
    if (s->fmo_server_page >= page_count) s->fmo_server_page = page_count - 1U;
    const unsigned base = s->fmo_server_page * 5U;
    for (int i = 0; i < 5; ++i) {
        const unsigned index = base + (unsigned)i;
        buffer[0] = '\0';
        if (index < count) {
            const ham_fmo_station_t *station = &rows[index];
            const bool show_star = s->fmo_picker_tab == FMO_PICKER_FAVORITES ||
                                   (s->fmo_picker_tab == FMO_PICKER_ALL &&
                                    station->favorite);
            snprintf(buffer, sizeof(buffer), "%s%s %s",
                     station->uid == fmo->view.station_uid ? "●" : " ",
                     show_star ? "★" : " ", station->name);
        } else if (i == 0) {
            if (!fmo->station_connected) {
                copy_text(buffer, sizeof(buffer), "等待 FMO 连接…");
            } else if (s->fmo_picker_tab == FMO_PICKER_FAVORITES) {
                copy_text(buffer, sizeof(buffer), "暂无收藏");
            } else if (s->fmo_picker_tab == FMO_PICKER_ACTIVE) {
                copy_text(buffer, sizeof(buffer), "暂无活跃站点");
            } else {
                copy_text(buffer, sizeof(buffer), "正在读取服务器列表…");
            }
        }
        set_text_cached(s, pick_fns[i], buffer);
    }
    snprintf(buffer, sizeof(buffer), "%u / %u", s->fmo_server_page + 1U, page_count);
    set_text_cached(s, gsp_ham_toolbox_fmo_pick_page_set_text, buffer);
}

static void refresh_fmo(struct app_ham *s)
{
    app_media_fmo_t fmo;
    svc_fmo_get(s, &fmo);
    const bool request_active =
        fmo.view.speaking && fmo.view.current_callsign[0];
    char request_grid[12] = {0};
    copy_text(request_grid, sizeof(request_grid),
              request_active ? fmo.view.grid
                             : (fmo.view.last_callsign[0] ? fmo.view.last_grid
                                                          : fmo.view.grid));
    const bool request_gps = request_active
                                 ? fmo.view.current_gps
                                 : (fmo.view.last_callsign[0] ? fmo.view.last_gps
                                                              : fmo.view.current_gps);
    const double request_lat = request_active
                                   ? fmo.view.current_lat
                                   : (fmo.view.last_callsign[0] ? fmo.view.last_lat
                                                                : fmo.view.current_lat);
    const double request_lon = request_active
                                   ? fmo.view.current_lon
                                   : (fmo.view.last_callsign[0] ? fmo.view.last_lon
                                                                : fmo.view.current_lon);
#ifdef ESP_PLATFORM
    app_media_fmo_request_location(request_grid, request_gps, request_lat, request_lon);
    svc_fmo_get(s, &fmo);
#endif
    char buffer[190];
    if (fmo.audio_muted) {
        copy_text(buffer, sizeof(buffer), "当前呼号 · 静音");
    } else {
        snprintf(buffer, sizeof(buffer), "当前呼号 · 音量 %d%%", s->settings.volume);
    }
    set_text_cached(s, gsp_ham_toolbox_fmo_current_caption_set_text, buffer);
    if (fmo.host_count > 1) {
        snprintf(buffer, sizeof(buffer), "主%u/%u %s",
                 (unsigned)fmo.primary_index + 1U, (unsigned)fmo.host_count,
                 fmo.primary_host[0] ? fmo.primary_host : "—");
    } else {
        snprintf(buffer, sizeof(buffer), "主 %s",
                 fmo.primary_host[0] ? fmo.primary_host : "—");
    }
    set_text_cached(s, gsp_ham_toolbox_fmo_device_primary_set_text, buffer);
    const bool both = fmo.event_connected && fmo.station_connected;
    const bool active = fmo.view.speaking && fmo.view.current_callsign[0];
    const bool call_changed =
        strcmp(s->fmo_popup_call_text, fmo.view.current_callsign) != 0;
    const bool dismissed = active && s->fmo_popup_dismissed_call[0] &&
                           strcmp(s->fmo_popup_dismissed_call,
                                  fmo.view.current_callsign) == 0;
    if (!active && s->fmo_popup_dismissed_call[0]) {
        s->fmo_popup_dismissed_call[0] = '\0';
    }
    if (active && !dismissed && (call_changed || !s->fmo_popup_visible)) {
        s->fmo_popup_dismissed_call[0] = '\0';
        s->fmo_popup_visible = true;
        copy_text(s->fmo_popup_call_text, sizeof(s->fmo_popup_call_text),
                  fmo.view.current_callsign);
        fmo_reset_popup_address_scroll(s);
    } else if ((!active || dismissed) && s->fmo_popup_visible) {
        fmo_popup_hide(s);
    }
    if (s->fmo_popup_visible && s->fmo_server_popup_open) fmo_server_popup_hide(s);
    fmo_set_visible(s, GSP_HAM_TOOLBOX_OBJ_KEY_FMO_POPUP_BACKDROP, s->fmo_popup_visible);
    fmo_set_visible(s, GSP_HAM_TOOLBOX_OBJ_KEY_FMO_POPUP, s->fmo_popup_visible);
    const bool show_server_picker = s->fmo_server_popup_open && !s->fmo_popup_visible;
    fmo_set_visible(s, GSP_HAM_TOOLBOX_OBJ_KEY_FMO_SERVER_BACKDROP, show_server_picker);
    fmo_set_visible(s, GSP_HAM_TOOLBOX_OBJ_KEY_FMO_PICK_PANEL, show_server_picker);
    if (show_server_picker) refresh_fmo_server_picker(s, &fmo);

    const char *hero_call = "-";
    const char *hero_grid = "";
    bool hero_gps = false;
    double hero_lat = 0.0, hero_lon = 0.0;
    ham_fmo_source_t hero_source = HAM_FMO_SOURCE_UNKNOWN;
    uint32_t hero_qso_count = 0;
    bool hero_qso_count_known = false;
    bool hero_has_call = false;
    if (active) {
        hero_call = fmo.view.current_callsign;
        hero_grid = fmo.view.grid;
        hero_gps = fmo.view.current_gps;
        hero_lat = fmo.view.current_lat;
        hero_lon = fmo.view.current_lon;
        hero_source = fmo.view.current_source;
        hero_qso_count = fmo.view.current_qso_count;
        hero_qso_count_known = fmo.view.current_qso_count_known;
        hero_has_call = true;
    } else if (fmo.view.last_callsign[0]) {
        hero_call = fmo.view.last_callsign;
        hero_grid = fmo.view.last_grid;
        hero_gps = fmo.view.last_gps;
        hero_lat = fmo.view.last_lat;
        hero_lon = fmo.view.last_lon;
        hero_source = fmo.view.last_source;
        hero_qso_count = fmo.view.last_qso_count;
        hero_qso_count_known = fmo.view.last_qso_count_known;
        hero_has_call = true;
    } else if (fmo.view.current_callsign[0]) {
        hero_call = fmo.view.current_callsign;
        hero_grid = fmo.view.grid;
        hero_gps = fmo.view.current_gps;
        hero_lat = fmo.view.current_lat;
        hero_lon = fmo.view.current_lon;
        hero_source = fmo.view.current_source;
        hero_qso_count = fmo.view.current_qso_count;
        hero_qso_count_known = fmo.view.current_qso_count_known;
        hero_has_call = true;
    }
    const bool hero_ai = hero_source == HAM_FMO_SOURCE_AI_PASSPORT;
    const bool hero_fmo = hero_source == HAM_FMO_SOURCE_FMO;
    const bool hero_software = hero_source == HAM_FMO_SOURCE_SOFTWARE;
    set_text_cached(s, gsp_ham_toolbox_fmo_last_set_text, hero_call);
    set_color_cached(s, gsp_ham_toolbox_fmo_last_set_color_rgb888,
                     active ? (hero_fmo ? COLOR_AMBER :
                               (hero_ai ? COLOR_BLUE : COLOR_TEXT))
                            : COLOR_MUTED);
    fmo_set_visible(s, GSP_HAM_TOOLBOX_OBJ_KEY_FMO_MAIN_AI_BADGE, hero_ai);
    fmo_set_visible(s, GSP_HAM_TOOLBOX_OBJ_KEY_FMO_MAIN_SOURCE_TEXT,
                    hero_fmo || hero_software);
    if (hero_fmo || hero_software) {
        set_text_cached(s, gsp_ham_toolbox_fmo_main_source_text_set_text,
                        hero_fmo ? "FMO" : "软件");
    }

    const char *qth = "-";
    if (hero_gps) {
        if (fmo.remote_address.valid) {
            qth = fmo.remote_address.text;
        } else {
            snprintf(buffer, sizeof(buffer), "%.3f, %.3f", hero_lat, hero_lon);
            qth = buffer;
        }
    } else if (hero_grid[0]) {
        if (fmo.remote_address.valid &&
                fmo_grid_matches(fmo.remote_address_grid, hero_grid)) {
            qth = fmo.remote_address.text;
        } else {
            qth = hero_grid;
        }
    }
    fmo_update_qth(s, qth);

    fmo_render_tile_count(s, hero_has_call ? hero_call : NULL,
                          hero_qso_count, hero_qso_count_known);

    double local_lat = s->settings.lat, local_lon = s->settings.lon, local_alt;
    bool nmea;
    int satellites;
    effective_location(s, &local_lat, &local_lon, &local_alt, &nmea, &satellites);
    double distance = 0.0, bearing = 0.0;
    if (hero_has_call && hero_gps) {
        distance = geo_distance_km(local_lat, local_lon, hero_lat, hero_lon);
        bearing = geo_bearing_deg(local_lat, local_lon, hero_lat, hero_lon);
        snprintf(buffer, sizeof(buffer), "%.0f°  %.0f km", bearing, distance);
        set_text_cached(s, gsp_ham_toolbox_fmo_bearing_set_text, buffer);
        const int sector = ((int)floor((bearing + 22.5) / 45.0)) & 7;
        fmo_set_compass_sector(s, sector);
    } else if (hero_has_call && hero_grid[0] &&
            fmo_grid_relative(local_lat, local_lon, hero_grid, &distance, &bearing)) {
        snprintf(buffer, sizeof(buffer), "%.0f°  %.0f km", bearing, distance);
        set_text_cached(s, gsp_ham_toolbox_fmo_bearing_set_text, buffer);
        const int sector = ((int)floor((bearing + 22.5) / 45.0)) & 7;
        fmo_set_compass_sector(s, sector);
    } else {
        set_text_cached(s, gsp_ham_toolbox_fmo_bearing_set_text, "-");
        fmo_set_compass_sector(s, 8);
    }
    snprintf(buffer, sizeof(buffer), "服务器：%.60s",
             fmo.view.station[0] ? fmo.view.station
                                 : (fmo.primary_host[0] ? fmo.primary_host : "-"));
    set_text_cached(s, gsp_ham_toolbox_fmo_station_set_text, buffer);
    fmo_set_visible(s, GSP_HAM_TOOLBOX_OBJ_KEY_FMO_STATION, true);
    fmo_set_visible(s, GSP_HAM_TOOLBOX_OBJ_KEY_FMO_STATION_DOT, both);

    if (s->fmo_popup_visible) {
        const char *call = fmo.view.current_callsign;
        set_text_cached(s, gsp_ham_toolbox_fmo_popup_call_set_text,
                        call[0] ? call : "-");
        const ham_fmo_source_t source = fmo.view.current_source;
        const bool ai_passport = source == HAM_FMO_SOURCE_AI_PASSPORT;
        const bool fmo_device = source == HAM_FMO_SOURCE_FMO;
        const bool software = source == HAM_FMO_SOURCE_SOFTWARE;
        set_color_cached(s, gsp_ham_toolbox_fmo_popup_call_set_color_rgb888,
                         fmo_device ? COLOR_AMBER :
                         (ai_passport ? COLOR_BLUE : COLOR_TEXT));
        const char *popup_address = fmo.view.grid[0] ? fmo.view.grid : "-";
        if (fmo.view.current_gps && fmo.remote_address.valid) {
            popup_address = fmo.remote_address.text;
        } else if (fmo.remote_address.valid && fmo.view.grid[0] &&
                fmo_grid_matches(fmo.remote_address_grid, fmo.view.grid)) {
            popup_address = fmo.remote_address.text;
        }
        fmo_update_popup_address(s, popup_address);
        fmo_set_visible(s, GSP_HAM_TOOLBOX_OBJ_KEY_FMO_AI_BADGE, ai_passport);
        fmo_set_visible(s, GSP_HAM_TOOLBOX_OBJ_KEY_FMO_POPUP_SOURCE_TEXT,
                        fmo_device || software);
        if (fmo_device || software) {
            set_text_cached(s, gsp_ham_toolbox_fmo_popup_source_text_set_text,
                            fmo_device ? "FMO" : "软件");
        }
        const bool show_device = fmo.view.device[0] != '\0';
        fmo_set_visible(s, GSP_HAM_TOOLBOX_OBJ_KEY_FMO_POPUP_DEVICE,
                        show_device);
        if (show_device) {
            set_text_cached(s, gsp_ham_toolbox_fmo_popup_device_set_text,
                            fmo.view.device);
        }
        const bool show_antenna = fmo.view.antenna[0] != '\0';
        fmo_set_visible(s, GSP_HAM_TOOLBOX_OBJ_KEY_FMO_POPUP_ANTENNA,
                        show_antenna);
        if (show_antenna) {
            set_text_cached(s, gsp_ham_toolbox_fmo_popup_antenna_set_text,
                            fmo.view.antenna);
        }
        fmo_render_popup_count(s, fmo.view.current_callsign,
                               fmo.view.current_qso_count,
                               fmo.view.current_qso_count_known);

        double popup_peer_lat = 0.0, popup_peer_lon = 0.0;
        bool popup_has_peer = false;
        if (fmo.view.current_gps &&
                fmo.view.current_lat >= -90.0 && fmo.view.current_lat <= 90.0 &&
                fmo.view.current_lon >= -180.0 && fmo.view.current_lon <= 180.0) {
            popup_peer_lat = fmo.view.current_lat;
            popup_peer_lon = fmo.view.current_lon;
            popup_has_peer = true;
        } else if (fmo.view.grid[0] &&
                   ham_grid_to_latlon(fmo.view.grid,
                                      &popup_peer_lat, &popup_peer_lon)) {
            popup_has_peer = true;
        }
        const bool local_valid =
            local_lat >= -90.0 && local_lat <= 90.0 &&
            local_lon >= -180.0 && local_lon <= 180.0;
        const bool map_valid = local_valid && popup_has_peer;
        const bool map_changed =
            map_valid != s->fmo_map_valid ||
            !s->fmo_map_was_visible ||
            fabsf((float)local_lat - s->fmo_map_my_lat) > 0.00001f ||
            fabsf((float)local_lon - s->fmo_map_my_lon) > 0.00001f ||
            fabsf((float)popup_peer_lat - s->fmo_map_peer_lat) > 0.00001f ||
            fabsf((float)popup_peer_lon - s->fmo_map_peer_lon) > 0.00001f;
        s->fmo_map_valid = map_valid;
        if (map_valid) {
            s->fmo_map_my_lat = (float)local_lat;
            s->fmo_map_my_lon = (float)local_lon;
            s->fmo_map_peer_lat = (float)popup_peer_lat;
            s->fmo_map_peer_lon = (float)popup_peer_lon;
        }
        if (map_changed) {
            remember_error(s,
                gsp_ham_toolbox_fmo_popup_map_canvas_invalidate(s->ui));
        }
    } else {
        s->fmo_map_valid = false;
    }
    s->fmo_map_was_visible = s->fmo_popup_visible;
}

static void refresh_fmo_servers(struct app_ham *s)
{
    static const ham_text_fn_t srv_fns[5] = {
        gsp_ham_toolbox_fmo_srv0_set_text, gsp_ham_toolbox_fmo_srv1_set_text,
        gsp_ham_toolbox_fmo_srv2_set_text, gsp_ham_toolbox_fmo_srv3_set_text,
        gsp_ham_toolbox_fmo_srv4_set_text,
    };
    app_media_fmo_t fmo;
    svc_fmo_get(s, &fmo);
    char buffer[160];
    static const ham_rgb_fn_t tab_fns[3] = {
        gsp_ham_toolbox_fmo_srv_tab0_set_color_rgb888,
        gsp_ham_toolbox_fmo_srv_tab1_set_color_rgb888,
        gsp_ham_toolbox_fmo_srv_tab2_set_color_rgb888,
    };
    for (unsigned tab = 0; tab < 3; ++tab) {
        set_color_cached(s, tab_fns[tab],
                         s->fmo_picker_tab == tab ? COLOR_AMBER : COLOR_CARD);
    }
    const ham_fmo_station_t *rows = NULL;
    unsigned count = 0;
    fmo_picker_rows(&fmo, s->fmo_picker_tab, &rows, &count);
    snprintf(buffer, sizeof(buffer), "当前：%s",
             fmo.view.station[0] ? fmo.view.station : (fmo.station_connected ? "读取中…" : "—"));
    set_text_cached(s, gsp_ham_toolbox_fmo_srv_current_set_text, buffer);
    const unsigned pages = (count + 4U) / 5U;
    if (s->fmo_server_page >= pages) s->fmo_server_page = pages ? pages - 1 : 0;
    const unsigned base = s->fmo_server_page * 5U;
    for (int i = 0; i < 5; ++i) {
        const unsigned index = base + (unsigned)i;
        buffer[0] = '\0';
        if (index < count) {
            const ham_fmo_station_t *station = &rows[index];
            const bool show_star = s->fmo_picker_tab == FMO_PICKER_FAVORITES ||
                                   (s->fmo_picker_tab == FMO_PICKER_ALL &&
                                    station->favorite);
            snprintf(buffer, sizeof(buffer), "%s%s %s",
                     station->uid == fmo.view.station_uid ? "●" : " ",
                     show_star ? "★" : " ", station->name);
        } else if (i == 0) {
            if (!fmo.station_connected) {
                copy_text(buffer, sizeof(buffer), "等待 FMO 连接…");
            } else if (s->fmo_picker_tab == FMO_PICKER_FAVORITES) {
                copy_text(buffer, sizeof(buffer), "暂无收藏");
            } else if (s->fmo_picker_tab == FMO_PICKER_ACTIVE) {
                copy_text(buffer, sizeof(buffer), "暂无活跃站点");
            } else {
                copy_text(buffer, sizeof(buffer), "正在读取服务器列表…");
            }
        }
        set_text_cached(s, srv_fns[i], buffer);
    }
    snprintf(buffer, sizeof(buffer), "%u / %u", pages ? s->fmo_server_page + 1U : 0U, pages);
    set_text_cached(s, gsp_ham_toolbox_fmo_srv_page_label_set_text, buffer);
}

static void refresh_fmo_hosts(struct app_ham *s)
{
    static const ham_text_fn_t slot_fns[APP_MEDIA_FMO_MAX_HOSTS] = {
        gsp_ham_toolbox_fmo_host_slot0_set_text,
        gsp_ham_toolbox_fmo_host_slot1_set_text,
        gsp_ham_toolbox_fmo_host_slot2_set_text,
        gsp_ham_toolbox_fmo_host_slot3_set_text,
    };
    static const ham_text_fn_t primary_fns[APP_MEDIA_FMO_MAX_HOSTS] = {
        gsp_ham_toolbox_fmo_host_primary0_set_text,
        gsp_ham_toolbox_fmo_host_primary1_set_text,
        gsp_ham_toolbox_fmo_host_primary2_set_text,
        gsp_ham_toolbox_fmo_host_primary3_set_text,
    };
    app_media_fmo_t fmo;
    svc_fmo_get(s, &fmo);
    char buffer[192];
    for (int i = 0; i < APP_MEDIA_FMO_MAX_HOSTS; ++i) {
        if (i < fmo.host_count) {
            snprintf(buffer, sizeof(buffer), "设备 %d · %s",
                     i + 1, fmo.hosts[i]);
            set_text_cached(s, slot_fns[i], buffer);
            set_text_cached(s, primary_fns[i],
                            i == (int)fmo.primary_index ? "主设备" : "设为主");
        } else if (i == fmo.host_count) {
            snprintf(buffer, sizeof(buffer), "设备 %d · + 添加", i + 1);
            set_text_cached(s, slot_fns[i], buffer);
            set_text_cached(s, primary_fns[i], "—");
        } else {
            snprintf(buffer, sizeof(buffer), "设备 %d · —", i + 1);
            set_text_cached(s, slot_fns[i], buffer);
            set_text_cached(s, primary_fns[i], "—");
        }
    }
    if (fmo.host_count == 0) {
        copy_text(buffer, sizeof(buffer),
                  "尚未设置 FMO 设备。\n点“设备 1”输入如 fmo1 或 fmo2；保存后自动连接 .local。");
    } else if (fmo.host_count == 1) {
        snprintf(buffer, sizeof(buffer),
                 "当前主设备：%s\n可点“设备 2”添加备用 FMO 设备。",
                 fmo.primary_host[0] ? fmo.primary_host : fmo.hosts[0]);
    } else {
        snprintf(buffer, sizeof(buffer),
                 "当前主设备：%s（共 %d 台）\n点右侧“设为主”切换主备；留空保存可删除该设备。",
                 fmo.primary_host[0] ? fmo.primary_host : fmo.hosts[0],
                 (int)fmo.host_count);
    }
    set_text_cached(s, gsp_ham_toolbox_fmo_hosts_status_set_text, buffer);
}

static void refresh_fmo_logs(struct app_ham *s)
{
    static const ham_text_fn_t log_fns[5] = {
        gsp_ham_toolbox_fmo_log0_set_text, gsp_ham_toolbox_fmo_log1_set_text,
        gsp_ham_toolbox_fmo_log2_set_text, gsp_ham_toolbox_fmo_log3_set_text,
        gsp_ham_toolbox_fmo_log4_set_text,
    };
    app_media_fmo_t fmo;
    svc_fmo_get(s, &fmo);
    char buffer[180], when[32];
    unsigned pages = (fmo.qso_local_count + HAM_FMO_MAX_QSO_LOGS - 1U) /
                     HAM_FMO_MAX_QSO_LOGS;
    if (pages == 0) pages = 1;
    if (s->fmo_log_page >= pages) s->fmo_log_page = pages - 1U;
    snprintf(buffer, sizeof(buffer), "第 %u/%u 页",
             (unsigned)s->fmo_log_page + 1U, pages);
    set_text_cached(s, gsp_ham_toolbox_fmo_log_page_label_set_text, buffer);
    set_text_cached(s, gsp_ham_toolbox_fmo_log_page_bottom_set_text, buffer);
    if (fmo.qso_sync_status[0]) {
        copy_text(buffer, sizeof(buffer), fmo.qso_sync_status);
    } else {
        snprintf(buffer, sizeof(buffer), "本地日志 %u 条",
                 (unsigned)fmo.qso_local_count);
    }
    set_text_cached(s, gsp_ham_toolbox_fmo_log_sync_status_set_text, buffer);
    double local_lat = s->settings.lat, local_lon = s->settings.lon, local_alt;
    bool nmea;
    int satellites;
    effective_location(s, &local_lat, &local_lon, &local_alt, &nmea, &satellites);
    for (int i = 0; i < 5; ++i) {
        buffer[0] = '\0';
        if (i == 0 && fmo.qso_log_loading) {
            copy_text(buffer, sizeof(buffer), "正在同步通联日志…");
        } else if ((unsigned)i < fmo.view.qso_log_count) {
            const ham_fmo_qso_log_t *log = &fmo.view.qso_logs[i];
            format_local_time(s, log->timestamp, true, when, sizeof(when));
            char rel[48] = "";
            double distance = 0.0, bearing = 0.0;
            if (fmo_grid_relative(local_lat, local_lon, log->grid, &distance, &bearing)) {
                snprintf(rel, sizeof(rel), " · %.0fkm %.0f°", distance, bearing);
            }
            snprintf(buffer, sizeof(buffer), "%s  %s\n%s%s",
                     log->callsign, log->grid[0] ? log->grid : "—", when, rel);
        } else if (i == 0) {
            copy_text(buffer, sizeof(buffer),
                      fmo.view.qso_log_valid ? "本地暂无日志，点击“全量同步”" : "等待本地日志…");
        }
        set_text_cached(s, log_fns[i], buffer);
    }
}

static void open_keyboard(struct app_ham *s, int target, const char *initial);
static void show_page(struct app_ham *s, unsigned page);

static void refresh_keyboard(struct app_ham *s)
{
    static const char *const titles[] = {"编辑 URL", "编辑 CW 文本", "检索卫星", "编辑 FMO 主机"};
    static const ham_text_fn_t key_fns[30] = {
        gsp_ham_toolbox_kb_key0_set_text, gsp_ham_toolbox_kb_key1_set_text,
        gsp_ham_toolbox_kb_key2_set_text, gsp_ham_toolbox_kb_key3_set_text,
        gsp_ham_toolbox_kb_key4_set_text, gsp_ham_toolbox_kb_key5_set_text,
        gsp_ham_toolbox_kb_key6_set_text, gsp_ham_toolbox_kb_key7_set_text,
        gsp_ham_toolbox_kb_key8_set_text, gsp_ham_toolbox_kb_key9_set_text,
        gsp_ham_toolbox_kb_key10_set_text, gsp_ham_toolbox_kb_key11_set_text,
        gsp_ham_toolbox_kb_key12_set_text, gsp_ham_toolbox_kb_key13_set_text,
        gsp_ham_toolbox_kb_key14_set_text, gsp_ham_toolbox_kb_key15_set_text,
        gsp_ham_toolbox_kb_key16_set_text, gsp_ham_toolbox_kb_key17_set_text,
        gsp_ham_toolbox_kb_key18_set_text, gsp_ham_toolbox_kb_key19_set_text,
        gsp_ham_toolbox_kb_key20_set_text, gsp_ham_toolbox_kb_key21_set_text,
        gsp_ham_toolbox_kb_key22_set_text, gsp_ham_toolbox_kb_key23_set_text,
        gsp_ham_toolbox_kb_key24_set_text, gsp_ham_toolbox_kb_key25_set_text,
        gsp_ham_toolbox_kb_key26_set_text, gsp_ham_toolbox_kb_key27_set_text,
        gsp_ham_toolbox_kb_key28_set_text, gsp_ham_toolbox_kb_key29_set_text,
    };
    if (s->kb_target == KB_FMO_HOST) {
        char title[32];
        snprintf(title, sizeof(title), "编辑 FMO 设备 %d", s->fmo_host_slot + 1);
        set_text_cached(s, gsp_ham_toolbox_kb_title_set_text, title);
    } else {
        set_text_cached(s, gsp_ham_toolbox_kb_title_set_text,
                        titles[s->kb_target >= 0 && s->kb_target <= KB_FMO_HOST ? s->kb_target : 0]);
    }
    set_text_cached(s, gsp_ham_toolbox_kb_charset_set_text, s_charset_names[s->kb_charset]);
    set_text_cached(s, gsp_ham_toolbox_kb_text_set_text, s->kb_buf[0] ? s->kb_buf : " ");
    const char *charset = s_charsets[s->kb_charset];
    const size_t length = strlen(charset);
    for (int i = 0; i < 30; ++i) {
        const char value[2] = {i < (int)length ? charset[i] : ' ', '\0'};
        set_text_cached(s, key_fns[i], value[0] == ' ' ? "空格" : value);
    }
}

static void open_keyboard(struct app_ham *s, int target, const char *initial)
{
    s->kb_target = target;
    s->keyboard_origin = s->page;
    s->kb_charset = target == KB_CW ? 1 : (target == KB_SAT_SEARCH ? 2 : 0);
    copy_text(s->kb_buf, sizeof(s->kb_buf), initial);
    show_page(s, PG_KEYBOARD);
}

static void open_cw_keyboard(struct app_ham *s)
{
    s->kb_target = KB_CW;
    s->keyboard_origin = s->page;
    s->cw_digit_mode = false;
    s->cw_key_last = -1;
    s->cw_key_cycle = 0;
    s->cw_key_pos = -1;
    s->cw_key_tick = s->ticks;
    copy_text(s->kb_buf, sizeof(s->kb_buf), s->cw_text);
    show_page(s, PG_CW_KEYBOARD);
}

/* --------------------------------------------------------- Canvas draw */

static uint16_t rgb565(uint8_t r, uint8_t g, uint8_t b)
{
    return (uint16_t)(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
}

static void canvas_put(const esp_gsp_canvas_surface_t *surface, int x, int y, uint16_t color)
{
    if (!surface || !surface->pixels || x < 0 || y < 0 ||
            x >= surface->width || y >= surface->height) return;
    uint8_t *row = (uint8_t *)surface->pixels + (size_t)y * surface->stride_bytes;
    if (surface->pixel_format == ESP_GSP_CANVAS_PIXEL_RGB565) {
        row[x * 2] = (uint8_t)(color & 0xFF);
        row[x * 2 + 1] = (uint8_t)(color >> 8);
    } else {
        const uint8_t r = (uint8_t)(((color >> 11) & 0x1F) * 255 / 31);
        const uint8_t g = (uint8_t)(((color >> 5) & 0x3F) * 255 / 63);
        const uint8_t b = (uint8_t)((color & 0x1F) * 255 / 31);
        row[x * 3] = r; row[x * 3 + 1] = g; row[x * 3 + 2] = b;
    }
}

static void canvas_fill(const esp_gsp_canvas_surface_t *surface, uint16_t color)
{
    for (int y = 0; y < surface->height; ++y)
        for (int x = 0; x < surface->width; ++x)
            canvas_put(surface, x, y, color);
}

static void canvas_put_full(const esp_gsp_canvas_surface_t *surface,
                            int full_w, int full_h, int x, int y, uint16_t color)
{
    if (!surface || x < 0 || y < 0 || x >= full_w || y >= full_h ||
            x < (int)surface->x || y < (int)surface->y ||
            x >= (int)surface->x + (int)surface->width ||
            y >= (int)surface->y + (int)surface->height) return;
    canvas_put(surface, x - (int)surface->x, y - (int)surface->y, color);
}

static void canvas_line_full(const esp_gsp_canvas_surface_t *surface,
                             int full_w, int full_h, int x0, int y0, int x1, int y1,
                             uint16_t color)
{
    const int dx = abs(x1 - x0);
    const int sx = x0 < x1 ? 1 : -1;
    const int dy = -abs(y1 - y0);
    const int sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        canvas_put_full(surface, full_w, full_h, x0, y0, color);
        if (x0 == x1 && y0 == y1) break;
        const int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

static void draw_sat_sky(const esp_gsp_canvas_surface_t *surface, void *ctx)
{
    struct app_ham *s = ctx;
    if (!surface || !surface->pixels) return;
    const int full_w = 190, full_h = 190;
    const int cx = full_w / 2, cy = full_h / 2 + 3, earth_r = 55;
    canvas_fill(surface, rgb565(13, 28, 37));

    for (int k = 0; k < 34; ++k) {
        const int sx = (k * 53 + 17) % full_w;
        const int sy = (k * 97 + k * k) % full_h;
        const int dx = sx - cx, dy = sy - cy;
        if (dx * dx + dy * dy < (earth_r + 10) * (earth_r + 10)) continue;
        canvas_put_full(surface, full_w, full_h, sx, sy, rgb565(31, 53, 67));
    }

    const int gx0 = surface->x > (uint16_t)(cx - earth_r) ? surface->x : cx - earth_r;
    const int gx1 = (int)surface->x + (int)surface->width < cx + earth_r
                        ? (int)surface->x + (int)surface->width - 1 : cx + earth_r;
    const int gy0 = surface->y > (uint16_t)(cy - earth_r) ? surface->y : cy - earth_r;
    const int gy1 = (int)surface->y + (int)surface->height < cy + earth_r
                        ? (int)surface->y + (int)surface->height - 1 : cy + earth_r;
    for (int y = gy0; y <= gy1; ++y) {
        for (int x = gx0; x <= gx1; ++x) {
            const int dx = x - cx, dy = y - cy;
            const int d2 = dx * dx + dy * dy;
            if (d2 > earth_r * earth_r) continue;
            const double r = sqrt((double)d2) / (double)earth_r;
            const double z = sqrt(fmax(0.0, 1.0 - r * r));
            double light = 0.18 + 0.55 * z - 0.22 * ((double)dx + (double)dy) / (double)earth_r;
            if (light < 0.0) light = 0.0;
            if (light > 1.0) light = 1.0;
            canvas_put_full(surface, full_w, full_h, x, y,
                            rgb565((uint8_t)(8 + light * 18),
                                   (uint8_t)(27 + light * 52),
                                   (uint8_t)(40 + light * 68)));
        }
    }

    for (int deg = 0; deg < 360; ++deg) {
        const double a = deg * 3.14159265358979323846 / 180.0;
        canvas_put_full(surface, full_w, full_h,
                        cx + (int)llround(cos(a) * earth_r),
                        cy + (int)llround(sin(a) * earth_r), rgb565(58, 112, 136));
    }

    if (s) {
        const uint16_t grid = rgb565(34, 73, 92);
        for (int latd = -60; latd <= 60; latd += 30) {
            bool have = false;
            int px = 0, py = 0;
            for (int rel = -90; rel <= 90; rel += 10) {
                float ox = 0.0f, oy = 0.0f;
                bool front = false;
                sat_project((double)latd, s->sat_view_lon + rel, 1.0,
                            s->sat_view_lat, s->sat_view_lon, &ox, &oy, &front);
                const int x = cx + (int)llround(ox * earth_r);
                const int y = cy - (int)llround(oy * earth_r);
                if (front) {
                    if (have) canvas_line_full(surface, full_w, full_h, px, py, x, y, grid);
                    have = true;
                    px = x; py = y;
                } else {
                    have = false;
                }
            }
        }
        for (int rel = -60; rel <= 60; rel += 30) {
            bool have = false;
            int px = 0, py = 0;
            for (int latd = -80; latd <= 80; latd += 8) {
                float ox = 0.0f, oy = 0.0f;
                bool front = false;
                sat_project((double)latd, s->sat_view_lon + rel, 1.0,
                            s->sat_view_lat, s->sat_view_lon, &ox, &oy, &front);
                const int x = cx + (int)llround(ox * earth_r);
                const int y = cy - (int)llround(oy * earth_r);
                if (front) {
                    if (have) canvas_line_full(surface, full_w, full_h, px, py, x, y, grid);
                    have = true;
                    px = x; py = y;
                } else {
                    have = false;
                }
            }
        }

        float obs_x = 0.0f, obs_y = 0.0f;
        bool obs_front = false;
        sat_project(s->sat_view_lat, s->sat_view_lon, 1.0,
                    s->sat_view_lat, s->sat_view_lon, &obs_x, &obs_y, &obs_front);
        if (obs_front) {
            const int ox = cx + (int)llround(obs_x * earth_r);
            const int oy = cy - (int)llround(obs_y * earth_r);
            for (int dy = -2; dy <= 2; ++dy)
                for (int dx = -2; dx <= 2; ++dx)
                    if (dx * dx + dy * dy <= 4)
                        canvas_put_full(surface, full_w, full_h, ox + dx, oy + dy,
                                        rgb565(255, 180, 84));
        }

        for (unsigned t = 0; t < s->sat_orbit_trace_count; ++t) {
            const sat_orbit_trace_t *trace = &s->sat_orbits[t];
            if (!trace->valid) continue;
            const uint16_t color = trace->selected ? rgb565(255, 180, 84)
                                  : (trace->overhead ? rgb565(81, 214, 196)
                                                     : rgb565(70, 120, 148));
            int prev_x = 0, prev_y = 0;
            bool prev_front = false;
            for (unsigned i = 0; i < SAT_ORBIT_POINTS; ++i) {
                const int x = cx + (int)llround((double)trace->x[i] * earth_r);
                const int y = cy - (int)llround((double)trace->y[i] * earth_r);
                const bool front = trace->front[i] != 0;
                if (front && prev_front) {
                    canvas_line_full(surface, full_w, full_h, prev_x, prev_y, x, y, color);
                }
                prev_x = x; prev_y = y; prev_front = front;
            }
            if (trace->front[0] && trace->front[SAT_ORBIT_POINTS - 1]) {
                const int x = cx + (int)llround((double)trace->x[0] * earth_r);
                const int y = cy - (int)llround((double)trace->y[0] * earth_r);
                canvas_line_full(surface, full_w, full_h, prev_x, prev_y, x, y, color);
            }
            if (trace->cur_front) {
                const int x = cx + (int)llround((double)trace->cur_x * earth_r);
                const int y = cy - (int)llround((double)trace->cur_y * earth_r);
                const int radius = trace->selected ? 3 : 2;
                for (int dy = -radius; dy <= radius; ++dy)
                    for (int dx = -radius; dx <= radius; ++dx)
                        if (dx * dx + dy * dy <= radius * radius + 1)
                            canvas_put_full(surface, full_w, full_h, x + dx, y + dy, color);
            }
        }
    }
}

static void fmo_map_marker(const esp_gsp_canvas_surface_t *surface,
                           int full_w, int full_h, int x, int y, uint16_t color)
{
    for (int dy = -7; dy <= 7; ++dy) {
        for (int dx = -7; dx <= 7; ++dx) {
            if (dx * dx + dy * dy <= 49) {
                canvas_put_full(surface, full_w, full_h, x + dx, y + dy,
                                rgb565(8, 20, 28));
            }
        }
    }
    for (int dy = -5; dy <= 5; ++dy) {
        for (int dx = -5; dx <= 5; ++dx) {
            if (dx * dx + dy * dy <= 25) {
                canvas_put_full(surface, full_w, full_h, x + dx, y + dy, color);
            }
        }
    }
    for (int dy = -2; dy <= 2; ++dy) {
        for (int dx = -2; dx <= 2; ++dx) {
            if (dx * dx + dy * dy <= 4) {
                canvas_put_full(surface, full_w, full_h, x + dx, y + dy,
                                rgb565(242, 247, 248));
            }
        }
    }
}

static void draw_fmo_popup_map(const esp_gsp_canvas_surface_t *surface, void *ctx)
{
    struct app_ham *s = ctx;
    if (!surface || !surface->pixels) return;
    const int full_w = 480, full_h = 480;
    canvas_fill(surface, rgb565(13, 32, 45));
    if (!s || !s->fmo_map_valid) return;

    const float cx = full_w * 0.5f;
    const float cy = 255.0f;
    const float margin = 16.0f;
    const float lon_scale = 0.80f;
    const float my_lat = s->fmo_map_my_lat;
    const float my_lon = s->fmo_map_my_lon;
    const float peer_lat = s->fmo_map_peer_lat;
    const float peer_lon = s->fmo_map_peer_lon;
    const float mid_lat = (my_lat + peer_lat) * 0.5f;
    const float mid_lon = (my_lon + peer_lon) * 0.5f;
    const float dx = fabsf(peer_lon - my_lon) * lon_scale;
    const float dy = fabsf(peer_lat - my_lat);
    const float half_w = cx - margin;
    const float half_h = fminf(cy - margin, full_h - margin - cy);
    float pair_fit = 1e6f;
    if (dx > 0.05f) pair_fit = fminf(pair_fit, (2.0f * half_w) / dx);
    if (dy > 0.05f) pair_fit = fminf(pair_fit, (2.0f * half_h) / dy);
    const float scale = fmaxf(2.0f, fminf(pair_fit, 32.0f));

    const int16_t *points = fmo_china_map_points;
    const uint16_t province_color = rgb565(28, 67, 88);
    for (unsigned r = 0; r < fmo_china_map_ring_count; ++r) {
        const fmo_china_map_ring_t *ring = &fmo_china_map_rings[r];
        if (!ring->count) continue;
        int prev_x = 0, prev_y = 0, first_x = 0, first_y = 0;
        for (unsigned i = 0; i < ring->count; ++i) {
            const size_t index = ((size_t)ring->offset + i) * 2U;
            const float lon = points[index] / 100.0f;
            const float lat = points[index + 1] / 100.0f;
            const int x = (int)lroundf(cx + (lon - mid_lon) * lon_scale * scale);
            const int y = (int)lroundf(cy - (lat - mid_lat) * scale);
            if (i == 0) {
                first_x = x;
                first_y = y;
            } else {
                canvas_line_full(surface, full_w, full_h, prev_x, prev_y, x, y,
                                 province_color);
            }
            prev_x = x;
            prev_y = y;
        }
        canvas_line_full(surface, full_w, full_h, prev_x, prev_y, first_x, first_y,
                         province_color);
    }

    const int my_x = (int)lroundf(cx + (my_lon - mid_lon) * lon_scale * scale);
    const int my_y = (int)lroundf(cy - (my_lat - mid_lat) * scale);
    const int peer_x = (int)lroundf(cx + (peer_lon - mid_lon) * lon_scale * scale);
    const int peer_y = (int)lroundf(cy - (peer_lat - mid_lat) * scale);
    const uint16_t line_color = rgb565(170, 208, 224);
    canvas_line_full(surface, full_w, full_h, my_x, my_y, peer_x, peer_y, line_color);
    canvas_line_full(surface, full_w, full_h, my_x + 1, my_y, peer_x + 1, peer_y, line_color);
    canvas_line_full(surface, full_w, full_h, my_x, my_y + 1, peer_x, peer_y + 1, line_color);
    fmo_map_marker(surface, full_w, full_h, my_x, my_y, rgb565(81, 214, 196));
    fmo_map_marker(surface, full_w, full_h, peer_x, peer_y, rgb565(255, 180, 84));
}

static void draw_sstv_canvas(const esp_gsp_canvas_surface_t *surface, void *ctx)
{
    struct app_ham *s = ctx;
    if (!surface || !surface->pixels) return;
    app_media_sstv_t status;
    svc_sstv_get(s, &status);
    const uint8_t *pixels = svc_sstv_active_pixels(s);
    if (!pixels || !(status.has_image || status.camera_ready || status.receiving ||
                     status.transmitting)) {
        canvas_fill(surface, rgb565(13, 28, 37));
        for (int d = -70; d <= 70; d += 14) {
            for (int k = -1; k <= 1; ++k) {
                canvas_put(surface, surface->width / 2 + d, surface->height / 2 + k, rgb565(41, 68, 83));
                canvas_put(surface, surface->width / 2 + k, surface->height / 2 + d, rgb565(41, 68, 83));
            }
        }
        return;
    }
    for (int y = 0; y < surface->height; ++y) {
        const int sy = y * SSTV_HEIGHT / surface->height;
        for (int x = 0; x < surface->width; ++x) {
            const int sx = x * SSTV_WIDTH / surface->width;
            const size_t offset = ((size_t)sy * SSTV_WIDTH + (size_t)sx) * 2;
            const uint16_t color = (uint16_t)(pixels[offset] | (pixels[offset + 1] << 8));
            canvas_put(surface, x, y, color);
        }
    }
}

/* ------------------------------------------------------ Page dispatch */

static void refresh_page(struct app_ham *s, unsigned page)
{
    switch (page) {
    case PG_HOME: refresh_home(s); break;
    case PG_RADIO: refresh_radio(s); break;
    case PG_SETTINGS: refresh_settings(s); break;
    case PG_EXAM: refresh_exam(s); break;
    case PG_EXAM_QUIZ: refresh_quiz(s); break;
    case PG_SHORTWAVE: refresh_shortwave(s); break;
    case PG_SHORTWAVE_DETAIL: refresh_shortwave_detail(s); break;
    case PG_CW: refresh_cw(s); break;
    case PG_SAT: refresh_sat(s); break;
    case PG_SAT_LIST: refresh_sat_list(s); break;
    case PG_SAT_DETAIL: refresh_sat_detail(s); break;
    case PG_SAT_SEARCH: sat_search_refresh(s); break;
    case PG_SSTV: refresh_sstv(s); break;
    case PG_FMO: refresh_fmo(s); break;
    case PG_FMO_SERVERS: refresh_fmo_servers(s); break;
    case PG_FMO_HOSTS: refresh_fmo_hosts(s); break;
    case PG_FMO_LOGS: refresh_fmo_logs(s); break;
    case PG_WEATHER_DETAIL: refresh_weather_detail(s); break;
    case PG_KEYBOARD: refresh_keyboard(s); break;
    case PG_CW_KEYBOARD: refresh_cw_keyboard(s); break;
    default: break;
    }
}

static void settle_page_transition(struct app_ham *s)
{
    if (!s->transitioning) return;
    (void)esp_gsp_component_set_position(s->ui, s_page_keys[s->transition_from], 0, 0);
    (void)esp_gsp_component_set_position(s->ui, s_page_keys[s->transition_to], 0, 0);
    remember_error(s, s_page_vis[s->transition_from](s->ui, false));
    remember_error(s, s_page_vis[s->transition_to](s->ui, true));
    s->transitioning = false;
}

static void transition_done(esp_gsp_handle_t ui, void *ctx)
{
    struct app_ham *s = ctx;
    s->transition_step++;
    if (s->transition_step < TRANSITION_STEPS) {
        const float t = (float)s->transition_step / (float)TRANSITION_STEPS;
        const float eased = t < 0.5f ? 4.0f * t * t * t
                                     : 1.0f - powf(-2.0f * t + 2.0f, 3.0f) * 0.5f;
        const int32_t dx = (int32_t)llround((double)s->transition_dx * eased);
        const int32_t dy = (int32_t)llround((double)s->transition_dy * eased);
        (void)esp_gsp_component_set_position(ui, s_page_keys[s->transition_from], dx, dy);
        (void)esp_gsp_component_set_position(ui, s_page_keys[s->transition_to],
                                             -s->transition_dx + dx, -s->transition_dy + dy);
        return;
    }
    if (s->transition_timer) {
        remember_error(s, esp_gsp_timer_delete(ui, s->transition_timer));
        s->transition_timer = NULL;
    }
    settle_page_transition(s);
}

static void cancel_page_transition(struct app_ham *s)
{
    if (!s->transitioning) return;
    if (s->transition_timer) {
        remember_error(s, esp_gsp_timer_delete(s->ui, s->transition_timer));
        s->transition_timer = NULL;
    }
    settle_page_transition(s);
}

static void menu_scroll_to(struct app_ham *s, int offset)
{
    if (offset > 0) offset = 0;
    if (offset < MENU_SCROLL_BOTTOM) offset = MENU_SCROLL_BOTTOM;
    s->menu_scroll_offset = offset;
    remember_error(s, gsp_ham_toolbox_menu_scroll_set_y(s->ui, offset));
}

static void show_page(struct app_ham *s, unsigned page)
{
    if (page >= PG_COUNT) return;
    cancel_page_transition(s);
    if (page == s->page) {
        refresh_page(s, s->page);
        return;
    }
    fmo_leave_page(s, page);
    remember_error(s, s_page_vis[s->page](s->ui, false));
    remember_error(s, s_page_vis[page](s->ui, true));
    s->page = page;
    s->touch_down = false;
    s->touch_swipe_handled = false;
    if (page == PG_MENU) menu_scroll_to(s, 0);
    refresh_page(s, page);
}

static int ring_index(unsigned page)
{
    for (size_t i = 0; i < sizeof(s_page_ring) / sizeof(s_page_ring[0]); ++i)
        if (s_page_ring[i] == page) return (int)i;
    return -1;
}

static void start_gesture_transition(struct app_ham *s, int direction)
{
    if (s->transitioning) return;
    const int current = ring_index(s->page);
    if (current < 0) return;
    const int ring_count = (int)(sizeof(s_page_ring) / sizeof(s_page_ring[0]));
    const bool forward = direction == -1 || direction == -2;
    const unsigned target_page = s_page_ring[forward ? (current + 1) % ring_count
                                                    : (current + ring_count - 1) % ring_count];
    int32_t dx = 0, dy = 0;
    if (direction == -1) dx = -480;
    else if (direction == 1) dx = 480;
    else if (direction == -2) dy = -480;
    else if (direction == 2) dy = 480;
    else return;
    const unsigned from = s->page;
    fmo_leave_page(s, target_page);
    remember_error(s, s_page_vis[target_page](s->ui, true));
    remember_error(s, esp_gsp_component_set_position(s->ui, s_page_keys[from], 0, 0));
    remember_error(s, esp_gsp_component_set_position(s->ui, s_page_keys[target_page], -dx, -dy));
    s->transition_from = from;
    s->transition_to = target_page;
    s->transition_dx = dx;
    s->transition_dy = dy;
    s->transition_step = 0;
    s->transitioning = true;
    s->page = target_page;
    s->touch_down = false;
    s->touch_swipe_handled = false;
    if (target_page == PG_MENU) menu_scroll_to(s, 0);
    refresh_page(s, target_page);
    s->transition_timer = esp_gsp_timer_create(s->ui, TRANSITION_STEP_MS, transition_done, s);
    if (!s->transition_timer) settle_page_transition(s);
}

static void start_direct_transition(struct app_ham *s, unsigned target_page, int32_t dx)
{
    if (s->transitioning || target_page >= PG_COUNT || target_page == s->page) return;
    const unsigned from = s->page;
    fmo_leave_page(s, target_page);
    remember_error(s, s_page_vis[target_page](s->ui, true));
    remember_error(s, esp_gsp_component_set_position(s->ui, s_page_keys[from], 0, 0));
    remember_error(s, esp_gsp_component_set_position(s->ui, s_page_keys[target_page], -dx, 0));
    s->transition_from = from;
    s->transition_to = target_page;
    s->transition_dx = dx;
    s->transition_dy = 0;
    s->transition_step = 0;
    s->transitioning = true;
    s->page = target_page;
    s->touch_down = false;
    s->touch_swipe_handled = false;
    if (target_page == PG_MENU) menu_scroll_to(s, 0);
    refresh_page(s, target_page);
    s->transition_timer = esp_gsp_timer_create(s->ui, TRANSITION_STEP_MS, transition_done, s);
    if (!s->transition_timer) settle_page_transition(s);
}

bool app_ham_inject_gesture(app_ham_handle_t handle, int direction)
{
    if (!handle || direction < -2 || direction > 2 || direction == 0) return false;
    handle->pending_gesture = direction;
    return true;
}

static void on_pointer(esp_gsp_handle_t ui, int32_t x, int32_t y, bool pressed, void *ctx)
{
    (void)ui;
    struct app_ham *s = ctx;
    if (!s) return;
    if (!pressed) {
        s->touch_down = false;
        s->touch_swipe_handled = false;
        return;
    }
    if (!s->touch_down) {
        s->touch_down = true;
        s->touch_start_x = x;
        s->touch_start_y = y;
        s->touch_swipe_handled = false;
        return;
    }
    if (s->touch_swipe_handled) return;
    const int32_t dx = x - s->touch_start_x;
    const int32_t dy = y - s->touch_start_y;
    if (abs((int)dx) >= 52 && abs((int)dx) * 10 >= abs((int)dy) * 13) {
        s->pending_nav_swipe = dx < 0 ? 1 : -1;
        s->touch_swipe_handled = true;
        return;
    }
    if (abs((int)dy) < 46 || abs((int)dy) * 10 < abs((int)dx) * 13) return;
    if (s->page == PG_MENU) {
        s->pending_menu_scroll = dy < 0 ? 1 : -1;
        s->touch_swipe_handled = true;
        return;
    }
    const bool fmo_page = s->page == PG_FMO || s->page == PG_FMO_SERVERS || s->page == PG_FMO_LOGS;
    const bool sat_page = s->page == PG_SAT || s->page == PG_SAT_LIST;
    if (fmo_page && s->touch_start_x >= 140 && s->touch_start_x < 340) {
        s->pending_fmo_page_delta = dy < 0 ? 1 : -1;
    } else if (sat_page && s->touch_start_x >= 140 && s->touch_start_x < 340) {
        s->pending_sat_page_delta = dy < 0 ? 1 : -1;
    } else if (s->page == PG_FMO && s->touch_start_x < 140) {
        int percent = (int)(((444 - y) * 100) / 408);
        if (percent < 0) percent = 0;
        if (percent > 100) percent = 100;
        s->pending_fmo_volume_percent = percent;
    } else if ((fmo_page || sat_page) && s->touch_start_x < 140) {
        s->pending_volume_steps += dy < 0 ? 1 : -1;
    } else if (fmo_page || sat_page) {
        s->pending_brightness_steps += dy < 0 ? 1 : -1;
    } else if (s->touch_start_x < 240) {
        s->pending_volume_steps += dy < 0 ? 1 : -1;
    } else {
        s->pending_brightness_steps += dy < 0 ? 1 : -1;
    }
    s->touch_swipe_handled = true;
}

#ifdef ESP_PLATFORM
static void orientation_tick(esp_gsp_handle_t ui, void *ctx)
{
    (void)ui;
    struct app_ham *s = ctx;
    if (!s || s->transitioning) return;
    (void)app_media_brightness_apply();
    int rotation = 0;
    if (!app_media_orientation_get(&rotation)) return;
    if (rotation != 0 && rotation != 90 && rotation != 180 && rotation != 270) return;
    if (rotation == s->display_rotation) return;
    if (app_display_set_rotation(rotation) != ESP_OK) return;
    s->display_rotation = rotation;
    if (s->page < PG_COUNT) {
        (void)s_page_vis[s->page](s->ui, false);
        (void)s_page_vis[s->page](s->ui, true);
    }
    ESP_LOGI(TAG, "UI rotation applied: %d deg", rotation);
}
#endif

static void tick(esp_gsp_handle_t ui, void *ctx)
{
    (void)ui;
    struct app_ham *s = ctx;
    s->ticks++;
#ifdef ESP_PLATFORM
    const uint32_t settings_version = app_media_settings_version();
    if (settings_version != s->settings_version) {
        s->settings_version = settings_version;
        settings_load(s);
        tracked_load(s);
        if (s->tracked_count == 0 || s->sat_selected >= s->tracked_count)
            s->sat_selected = 0;
        app_media_set_weather_location(s->settings.lat, s->settings.lon, s->settings.alt_m);
        app_media_radio_set_volume(s->settings.volume);
        s->sat_dirty = true;
        s->sat_gp_valid = false;
    }
#endif
#ifndef ESP_PLATFORM
    host_sim_tick(s);
#else
    if (s->page == PG_CW || s->page == PG_CW_KEYBOARD) {
        uint8_t key_event = 0;
        while (app_media_cw_key_pop(&key_event)) {
            const char symbol = key_event == 1 ? '.' : (key_event == 2 ? '-' : '\0');
            if (!symbol) continue;
            if (s->page == PG_CW_KEYBOARD) {
                const size_t length = strlen(s->kb_buf);
                if (length + 1 < sizeof(s->kb_buf)) {
                    s->kb_buf[length] = symbol;
                    s->kb_buf[length + 1] = '\0';
                }
                s->cw_key_last = -1;
                s->cw_key_pos = -1;
            } else {
                const size_t length = strlen(s->cw_text);
                if (length + 1 < sizeof(s->cw_text)) {
                    s->cw_text[length] = symbol;
                    s->cw_text[length + 1] = '\0';
                }
                copy_text(s->cw_notice, sizeof(s->cw_notice),
                          "物理键输入：左键 点（·）/ 右键 划（—）");
            }
        }
    } else {
        app_media_cw_key_clear();
    }
    if (s->pending_volume_steps) {
        const int steps = s->pending_volume_steps;
        s->pending_volume_steps = 0;
        int volume = s->settings.volume + steps * 5;
        if (volume < 0) volume = 0;
        if (volume > 100) volume = 100;
        s->settings.volume = volume;
        svc_radio_volume(s, volume);
        svc_settings_changed(s);
    }
    if (s->pending_brightness_steps) {
        const int steps = s->pending_brightness_steps;
        s->pending_brightness_steps = 0;
        app_media_brightness_step(steps * 5);
    }
    if (s->pending_sat_page_delta) {
        const int delta = s->pending_sat_page_delta;
        s->pending_sat_page_delta = 0;
        if (s->page == PG_SAT && delta < 0) show_page(s, PG_SAT_LIST);
        else if (s->page == PG_SAT_LIST && delta > 0) show_page(s, PG_SAT);
    }
#endif
    if (s->pending_fmo_volume_percent >= 0) {
        int volume = s->pending_fmo_volume_percent;
        s->pending_fmo_volume_percent = -1;
        if (volume != s->settings.volume) {
            s->settings.volume = volume;
            svc_radio_volume(s, volume);
            svc_settings_changed(s);
        }
    }
    if (s->pending_fmo_page_delta) {
        const int delta = s->pending_fmo_page_delta;
        s->pending_fmo_page_delta = 0;
        static const unsigned fmo_pages[] = {PG_FMO_SERVERS, PG_FMO, PG_FMO_LOGS};
        int current = -1;
        for (int i = 0; i < 3; ++i) if (s->page == fmo_pages[i]) current = i;
        if (current >= 0) {
            int next = current + delta;
            if (next < 0) next = 0;
            if (next > 2) next = 2;
            if (next != current) show_page(s, fmo_pages[next]);
        }
    }
    if (s->pending_nav_swipe) {
        const int swipe = s->pending_nav_swipe;
        s->pending_nav_swipe = 0;
        if (swipe > 0) {
            if (s->page == PG_HOME) start_direct_transition(s, PG_MENU, -480);
            else if (s->page == PG_WEATHER_DETAIL)
                start_direct_transition(s, PG_HOME, -480);
        } else if (s->page == PG_MENU) {
            start_direct_transition(s, PG_HOME, 480);
        } else if (s->page != PG_HOME) {
            start_direct_transition(s, PG_MENU, 480);
        }
    }
    if (s->pending_menu_scroll) {
        const int direction = s->pending_menu_scroll;
        s->pending_menu_scroll = 0;
        if (s->page == PG_MENU) {
            menu_scroll_to(s, s->menu_scroll_offset - direction * MENU_SCROLL_STEP);
        }
    }
    if (s->pending_gesture && !s->transitioning) {
        const int direction = s->pending_gesture;
        s->pending_gesture = 0;
        start_gesture_transition(s, direction);
    }
    sync_service_location(s);
    refresh_page(s, s->page);
}

/* ------------------------------------------------------- Input handling */

static int clamp_int(int value, int low, int high)
{
    if (value < low) return low;
    if (value > high) return high;
    return value;
}

static void change_settings(struct app_ham *s)
{
    s->settings.lat = ham_clamp_lat(s->settings.lat);
    s->settings.lon = ham_clamp_lon(s->settings.lon);
    s->settings.alt_m = ham_clamp_alt(s->settings.alt_m);
    s->settings.timezone_hours = ham_clamp_timezone(s->settings.timezone_hours);
    svc_settings_changed(s);
}

static void cw_input_append(struct app_ham *s, int key)
{
    if (key < 0 || key > 9) return;
    const char *group = s->cw_digit_mode ? s_cw_key_digits[key] : s_cw_key_groups[key];
    const size_t group_length = strlen(group);
    size_t length = strlen(s->kb_buf);
    if (s->cw_digit_mode) {
        if (length + 1 < sizeof(s->kb_buf)) {
            s->kb_buf[length++] = group[0];
            s->kb_buf[length] = '\0';
        }
        s->cw_key_last = -1;
        s->cw_key_pos = -1;
        return;
    }
    const bool repeat = group_length > 1 && s->cw_key_last == key &&
                        s->cw_key_pos == (int)length - 1 && s->cw_key_pos >= 0 &&
                        s->ticks - s->cw_key_tick <= 3;
    if (repeat) {
        s->cw_key_cycle = (s->cw_key_cycle + 1) % (int)group_length;
        s->kb_buf[s->cw_key_pos] = group[s->cw_key_cycle];
    } else if (length + 1 < sizeof(s->kb_buf)) {
        s->cw_key_pos = (int)length;
        s->kb_buf[length] = group[0];
        s->kb_buf[length + 1] = '\0';
        s->cw_key_cycle = 0;
    }
    s->cw_key_last = key;
    s->cw_key_tick = s->ticks;
}

static void on_action(struct app_ham *s, const esp_gsp_event_t *event)
{
    const unsigned arg = event->arg;
    if (gsp_ham_toolbox_event_is_nav_home(event)) {
        show_page(s, PG_HOME);
    } else if (gsp_ham_toolbox_event_is_nav_menu(event)) {
        show_page(s, PG_MENU);
    } else if (gsp_ham_toolbox_event_is_gesture_next(event)) {
        start_gesture_transition(s, -1);
    } else if (gsp_ham_toolbox_event_is_gesture_prev(event)) {
        start_gesture_transition(s, 1);
    } else if (gsp_ham_toolbox_event_is_open_settings(event)) {
        show_page(s, PG_SETTINGS);
    } else if (gsp_ham_toolbox_event_is_open_exam(event)) {
        if (!s->exam_notice[0]) copy_text(s->exam_notice, sizeof(s->exam_notice), "选择 A / B / C 类开始练习");
        show_page(s, PG_EXAM);
    } else if (gsp_ham_toolbox_event_is_open_shortwave(event)) {
        s->sw_page = 0;
        show_page(s, PG_SHORTWAVE);
    } else if (gsp_ham_toolbox_event_is_open_emenv(event)) {
        s->sw_page = 0;
        show_page(s, PG_SHORTWAVE);
    } else if (gsp_ham_toolbox_event_is_open_cw(event)) {
        show_page(s, PG_CW);
    } else if (gsp_ham_toolbox_event_is_open_satellite(event)) {
        s->sat_dirty = true;
        show_page(s, PG_SAT);
    } else if (gsp_ham_toolbox_event_is_open_sstv(event)) {
        show_page(s, PG_SSTV);
    } else if (gsp_ham_toolbox_event_is_open_fmo(event)) {
        show_page(s, PG_FMO);
    } else if (gsp_ham_toolbox_event_is_open_about(event)) {
        show_page(s, PG_ABOUT);
    } else if (gsp_ham_toolbox_event_is_weather_open(event)) {
        show_page(s, PG_WEATHER_DETAIL);
    } else if (gsp_ham_toolbox_event_is_back(event)) {
        unsigned target = PG_MENU;
        if (s->page == PG_KEYBOARD || s->page == PG_CW_KEYBOARD) target = s->keyboard_origin;
        else if (s->page == PG_WEATHER_DETAIL) target = PG_HOME;
        else if (s->page == PG_EXAM_QUIZ) target = PG_EXAM;
        else if (s->page == PG_SAT_DETAIL) target = PG_SAT_LIST;
        else if (s->page == PG_SAT_LIST) target = PG_SAT;
        else if (s->page == PG_SAT_SEARCH) {
            target = s->sat_search_origin ? s->sat_search_origin : PG_SAT;
        }
        else if (s->page == PG_SHORTWAVE_DETAIL) target = PG_SHORTWAVE;
        else if (s->page == PG_FMO_HOSTS) target = PG_FMO_SERVERS;
        else if (s->page == PG_FMO_SERVERS || s->page == PG_FMO_LOGS) target = PG_FMO;
        show_page(s, target);
    } else if (gsp_ham_toolbox_event_is_vol_down(event) || gsp_ham_toolbox_event_is_vol_up(event)) {
        s->settings.volume = clamp_int(s->settings.volume +
            (gsp_ham_toolbox_event_is_vol_up(event) ? 5 : -5), 0, 100);
        svc_radio_volume(s, s->settings.volume);
        svc_settings_changed(s);
    } else if (gsp_ham_toolbox_event_is_tone_down(event) || gsp_ham_toolbox_event_is_tone_up(event)) {
        s->settings.tone_hz = clamp_int(s->settings.tone_hz +
            (gsp_ham_toolbox_event_is_tone_up(event) ? 50 : -50), 400, 1200);
        svc_settings_changed(s);
    } else if (gsp_ham_toolbox_event_is_wpm_down(event) || gsp_ham_toolbox_event_is_wpm_up(event)) {
        s->settings.wpm = clamp_int(s->settings.wpm +
            (gsp_ham_toolbox_event_is_wpm_up(event) ? 1 : -1), 8, 35);
        svc_settings_changed(s);
    } else if (gsp_ham_toolbox_event_is_radio_preset(event)) {
        const char *title = NULL, *url = NULL;
        if (radio_preset_at(s, arg, &title, &url)) svc_radio_play(s, url, title);
    } else if (gsp_ham_toolbox_event_is_radio_edit(event)) {
        open_keyboard(s, KB_URL, s->settings.custom_url[0] ? s->settings.custom_url : s->radio_current_url);
    } else if (gsp_ham_toolbox_event_is_radio_toggle(event)) {
        svc_radio_toggle(s);
    } else if (gsp_ham_toolbox_event_is_radio_stop(event)) {
        svc_radio_stop(s);
    } else if (gsp_ham_toolbox_event_is_set_city(event)) {
        const char *name;
        double lat, lon, alt;
        float tz;
        if (ham_city_preset(arg, &name, &lat, &lon, &alt, &tz)) {
            s->settings.lat = lat; s->settings.lon = lon; s->settings.alt_m = alt;
            s->settings.timezone_hours = tz;
            change_settings(s);
        }
    } else if (gsp_ham_toolbox_event_is_set_lat_down(event)) {
        s->settings.lat -= 0.5; change_settings(s);
    } else if (gsp_ham_toolbox_event_is_set_lat_up(event)) {
        s->settings.lat += 0.5; change_settings(s);
    } else if (gsp_ham_toolbox_event_is_set_lon_down(event)) {
        s->settings.lon -= 0.5; change_settings(s);
    } else if (gsp_ham_toolbox_event_is_set_lon_up(event)) {
        s->settings.lon += 0.5; change_settings(s);
    } else if (gsp_ham_toolbox_event_is_set_alt_down(event)) {
        s->settings.alt_m -= 50.0; change_settings(s);
    } else if (gsp_ham_toolbox_event_is_set_alt_up(event)) {
        s->settings.alt_m += 50.0; change_settings(s);
    } else if (gsp_ham_toolbox_event_is_set_tz_down(event)) {
        s->settings.timezone_hours -= 1.0f; change_settings(s);
    } else if (gsp_ham_toolbox_event_is_set_tz_up(event)) {
        s->settings.timezone_hours += 1.0f; change_settings(s);
    } else if (gsp_ham_toolbox_event_is_exam_class(event)) {
        if (arg < 3) {
            s->exam_bank = (int)arg;
            snprintf(s->exam_notice, sizeof(s->exam_notice), "已切换到 %c 类题库", 'A' + s->exam_bank);
            refresh_exam(s);
        }
    } else if (gsp_ham_toolbox_event_is_exam_start(event)) {
        s->exam_mode = arg ? 1 : 0;
        s->session_answered = 0;
        s->session_correct = 0;
        if (load_question(s)) {
            copy_text(s->exam_notice, sizeof(s->exam_notice), "");
            show_page(s, PG_EXAM_QUIZ);
        } else {
            refresh_exam(s);
        }
    } else if (gsp_ham_toolbox_event_is_exam_reset(event)) {
        s->exam_saved.index[s->exam_bank] = 0;
        s->exam_saved.total[s->exam_bank] = 0;
        s->exam_saved.correct[s->exam_bank] = 0;
        s->exam_saved.best[s->exam_bank] = 0;
        exam_save(s);
        copy_text(s->exam_notice, sizeof(s->exam_notice), "本类进度、正确率与最高分已重置");
    } else if (gsp_ham_toolbox_event_is_quiz_option(event)) {
        if (!s->answered && arg < 4) s->selected_mask ^= 1u << arg;
    } else if (gsp_ham_toolbox_event_is_quiz_action(event)) {
        if (!s->answered && s->question_valid) {
            char selected[6];
            size_t used = 0;
            for (int i = 0; i < 4; ++i)
                if (s->selected_mask & (1u << i)) selected[used++] = (char)('A' + i);
            selected[used] = '\0';
            s->answer_correct = used > 0 && strcmp(selected, s->question.answer) == 0;
            s->answered = true;
            s->session_answered++;
            s->exam_saved.total[s->exam_bank]++;
            if (s->answer_correct) {
                s->session_correct++;
                s->exam_saved.correct[s->exam_bank]++;
            }
            const size_t count = ham_exam_count((ham_exam_bank_t)s->exam_bank);
            if (count) {
                const uint32_t index = s->exam_saved.index[s->exam_bank] % (uint32_t)count;
                s->exam_saved.index[s->exam_bank] = (index + 1) % (uint32_t)count;
            }
            const uint32_t percent = s->session_answered
                ? (uint32_t)llround(100.0 * s->session_correct / s->session_answered) : 0;
            if (percent > s->exam_saved.best[s->exam_bank]) s->exam_saved.best[s->exam_bank] = percent;
            exam_save(s);
        } else if (s->answered) {
            if (load_question(s)) refresh_quiz(s);
            else show_page(s, PG_EXAM);
        }
    } else if (gsp_ham_toolbox_event_is_sw_page(event)) {
        const unsigned pages = 1U + (unsigned)((ham_hf_band_count() + 5) / 6);
        if (arg) s->sw_page = (s->sw_page + 1) % pages;
        else s->sw_page = (s->sw_page + pages - 1) % pages;
    } else if (gsp_ham_toolbox_event_is_sw_band_click(event)) {
        const unsigned band = s->sw_page > 0 ? (s->sw_page - 1U) * 6U + arg : 0U;
        if (s->sw_page > 0 && arg < 6 && band < ham_hf_band_count()) {
            s->sw_selected = band;
            show_page(s, PG_SHORTWAVE_DETAIL);
        }
    } else if (gsp_ham_toolbox_event_is_cw_edit(event)) {
        open_cw_keyboard(s);
    } else if (gsp_ham_toolbox_event_is_cw_play(event)) {
        svc_cw_play(s, s->cw_text);
    } else if (gsp_ham_toolbox_event_is_cw_stop(event)) {
        svc_cw_stop(s);
    } else if (gsp_ham_toolbox_event_is_cw_reset(event)) {
        s->cw_text[0] = '\0';
        s->cw_code[0] = '\0';
        copy_text(s->cw_notice, sizeof(s->cw_notice), "输入已重置清空");
        svc_cw_stop(s);
    } else if (gsp_ham_toolbox_event_is_cw_confirm(event)) {
        cw_normalize_text(s->cw_text);
        copy_text(s->cw_notice, sizeof(s->cw_notice),
                  s->cw_text[0] ? "已确认输入，可点击编码发报" : "输入为空，请点击输入框编辑");
    } else if (gsp_ham_toolbox_event_is_cw_quick(event)) {
        if (arg < 4) {
            char candidate[160];
            cw_candidate_text(s, (int)arg, candidate, sizeof(candidate));
            copy_text(s->cw_text, sizeof(s->cw_text), candidate);
            cw_normalize_text(s->cw_text);
            copy_text(s->cw_notice, sizeof(s->cw_notice), "已填入呼号常用 CW 编码");
        }
    } else if (gsp_ham_toolbox_event_is_cw_digit_mode(event)) {
        s->cw_digit_mode = !s->cw_digit_mode;
        s->cw_key_last = -1;
        s->cw_key_pos = -1;
    } else if (gsp_ham_toolbox_event_is_cw_key(event)) {
        cw_input_append(s, (int)arg);
    } else if (gsp_ham_toolbox_event_is_cw_backspace(event)) {
        size_t length = strlen(s->kb_buf);
        if (length > 0) s->kb_buf[length - 1] = '\0';
        s->cw_key_last = -1;
        s->cw_key_pos = -1;
    } else if (gsp_ham_toolbox_event_is_cw_kb_clear(event)) {
        s->kb_buf[0] = '\0';
        s->cw_key_last = -1;
        s->cw_key_pos = -1;
    } else if (gsp_ham_toolbox_event_is_cw_kb_done(event)) {
        cw_normalize_text(s->kb_buf);
        copy_text(s->cw_text, sizeof(s->cw_text), s->kb_buf);
        copy_text(s->cw_notice, sizeof(s->cw_notice),
                  s->cw_text[0] ? "已确认输入并生成 CW 编码" : "输入已清空，可重新点击输入框");
        s->cw_key_last = -1;
        s->cw_key_pos = -1;
        show_page(s, PG_CW);
    } else if (gsp_ham_toolbox_event_is_cw_listen_toggle(event)) {
        app_media_cw_t cw;
        svc_cw_get(s, &cw);
        svc_cw_listen(s, !cw.listening);
    } else if (gsp_ham_toolbox_event_is_cw_clear(event)) {
        svc_cw_clear(s);
    } else if (gsp_ham_toolbox_event_is_sat_select(event)) {
        if (s->tracked_count > 0) {
            if (arg) s->sat_selected = (s->sat_selected + 1) % s->tracked_count;
            else s->sat_selected = (s->sat_selected + s->tracked_count - 1) % s->tracked_count;
            s->sat_dirty = true;
            if (s->page == PG_SAT_DETAIL) refresh_sat_detail(s);
            else refresh_sat(s);
        }
    } else if (gsp_ham_toolbox_event_is_sat_refresh(event)) {
        svc_ephemeris_refresh(s);
        s->sat_dirty = true;
        if (s->page == PG_SAT_DETAIL) refresh_sat_detail(s);
        else if (s->page == PG_SAT_LIST) refresh_sat_list(s);
        else refresh_sat(s);
    } else if (gsp_ham_toolbox_event_is_sat_list_open(event)) {
        s->sat_dirty = true;
        show_page(s, PG_SAT_LIST);
    } else if (gsp_ham_toolbox_event_is_sat_orbit_open(event)) {
        s->sat_dirty = true;
        show_page(s, PG_SAT);
    } else if (gsp_ham_toolbox_event_is_sat_list_pick(event)) {
        const unsigned index = s->sat_list_page * SAT_LIST_PAGE_SIZE + arg;
        if (arg < SAT_LIST_PAGE_SIZE && index < s->sat_row_count) {
            s->sat_selected = s->sat_rows[index].tracked_index;
            s->sat_dirty = true;
            show_page(s, PG_SAT_DETAIL);
        }
    } else if (gsp_ham_toolbox_event_is_sat_list_page(event)) {
        const unsigned pages = (s->sat_row_count + SAT_LIST_PAGE_SIZE - 1) / SAT_LIST_PAGE_SIZE;
        if (arg) {
            if (s->sat_list_page + 1U < pages) s->sat_list_page++;
        } else if (s->sat_list_page > 0) {
            s->sat_list_page--;
        }
        refresh_sat_list(s);
    } else if (gsp_ham_toolbox_event_is_sat_search_open(event)) {
        if (s->page == PG_SAT || s->page == PG_SAT_LIST || s->page == PG_SAT_DETAIL) {
            s->sat_search_origin = s->page;
        }
        s->search_ran = false;
        show_page(s, PG_SAT_SEARCH);
    } else if (gsp_ham_toolbox_event_is_sat_search_edit(event)) {
        open_keyboard(s, KB_SAT_SEARCH, s->search_query);
    } else if (gsp_ham_toolbox_event_is_sat_search_page(event)) {
        s->search_offset += arg ? SEARCH_PAGE_SIZE : -SEARCH_PAGE_SIZE;
        if (s->search_offset < 0) s->search_offset = 0;
        sat_search_refresh(s);
    } else if (gsp_ham_toolbox_event_is_sat_search_pick(event)) {
        if (arg < SEARCH_PAGE_SIZE) {
            const ham_sat_gp_t *gp = &s->search_results[arg];
            if (gp->norad > 0) {
                int index = -1;
                for (unsigned i = 0; i < s->tracked_count; ++i)
                    if (s->tracked[i] == gp->norad) index = (int)i;
                if (index < 0 && s->tracked_count < TRACKED_MAX) {
                    index = (int)s->tracked_count;
                    s->tracked[s->tracked_count++] = gp->norad;
                    tracked_save(s);
                }
                if (index >= 0) s->sat_selected = (unsigned)index;
                s->sat_dirty = true;
                show_page(s, PG_SAT_DETAIL);
            }
        }
    } else if (gsp_ham_toolbox_event_is_sstv_rx_toggle(event)) {
        app_media_sstv_t st;
        svc_sstv_get(s, &st);
        svc_sstv_rx(s, !st.receiving);
    } else if (gsp_ham_toolbox_event_is_sstv_tx(event)) {
        svc_sstv_tx(s, true);
    } else if (gsp_ham_toolbox_event_is_sstv_stop(event)) {
        app_media_sstv_t st;
        svc_sstv_get(s, &st);
        if (st.transmitting) svc_sstv_tx(s, false);
        if (st.receiving) svc_sstv_rx(s, false);
    } else if (gsp_ham_toolbox_event_is_sstv_camera(event)) {
#ifdef ESP_PLATFORM
        (void)app_media_sstv_camera_capture();
#else
        s->sim_sstv.camera_available = true;
        s->sim_sstv.camera_ready = true;
        s->sim_sstv.camera_source = true;
        copy_text(s->sim_sstv.status, sizeof(s->sim_sstv.status),
                  "摄像头画面已就绪，可发射 SSTV");
#endif
    } else if (gsp_ham_toolbox_event_is_sstv_replay(event)) {
        (void)svc_sstv_replay(s);
    } else if (gsp_ham_toolbox_event_is_fmo_popup_dismiss(event)) {
        if (s->fmo_popup_visible) {
            copy_text(s->fmo_popup_dismissed_call,
                      sizeof(s->fmo_popup_dismissed_call),
                      s->fmo_popup_call_text);
            fmo_popup_hide(s);
        }
    } else if (gsp_ham_toolbox_event_is_fmo_server_popup(event)) {
        s->fmo_server_popup_open = true;
        refresh_fmo(s);
    } else if (gsp_ham_toolbox_event_is_fmo_server_popup_close(event)) {
        fmo_server_popup_hide(s);
    } else if (gsp_ham_toolbox_event_is_fmo_picker_tab(event)) {
        if (arg < 3) s->fmo_picker_tab = arg;
        s->fmo_server_page = 0;
        if (s->fmo_server_popup_open) refresh_fmo(s);
        else if (s->page == PG_FMO_SERVERS) refresh_fmo_servers(s);
    } else if (gsp_ham_toolbox_event_is_fmo_server_page(event)) {
        app_media_fmo_t fmo;
        svc_fmo_get(s, &fmo);
        const ham_fmo_station_t *rows = NULL;
        unsigned count = 0;
        fmo_picker_rows(&fmo, s->fmo_picker_tab, &rows, &count);
        (void)rows;
        unsigned pages = (count + 4U) / 5U;
        if (pages == 0) pages = 1;
        if (arg) {
            if (s->fmo_server_page + 1U < pages) s->fmo_server_page++;
        } else if (s->fmo_server_page > 0) {
            s->fmo_server_page--;
        }
        if (s->fmo_server_popup_open) refresh_fmo(s);
    } else if (gsp_ham_toolbox_event_is_fmo_server_select(event)) {
        app_media_fmo_t fmo;
        svc_fmo_get(s, &fmo);
        const ham_fmo_station_t *rows = NULL;
        unsigned count = 0;
        fmo_picker_rows(&fmo, s->fmo_picker_tab, &rows, &count);
        const unsigned index = s->fmo_server_page * 5U + arg;
        if (arg < 5 && index < count) {
#ifdef ESP_PLATFORM
            app_media_fmo_select_station(rows[index].uid);
#else
            copy_text(s->sim_fmo.view.station, sizeof(s->sim_fmo.view.station),
                      rows[index].name);
            s->sim_fmo.view.station_uid = rows[index].uid;
            s->sim_fmo.view.station_valid = true;
#endif
        }
        fmo_server_popup_hide(s);
    } else if (gsp_ham_toolbox_event_is_fmo_log_page(event)) {
        if (arg) s->fmo_log_page++;
        else if (s->fmo_log_page > 0) s->fmo_log_page--;
#ifdef ESP_PLATFORM
        app_media_fmo_log_page(s->fmo_log_page);
#else
        s->sim_fmo.log_page = s->fmo_log_page;
#endif
    } else if (gsp_ham_toolbox_event_is_fmo_log_sync(event)) {
#ifdef ESP_PLATFORM
        app_media_fmo_sync_all();
#else
        copy_text(s->sim_fmo.qso_sync_status, sizeof(s->sim_fmo.qso_sync_status),
                  "模拟全量同步完成 · 新增 0 条");
#endif
        refresh_fmo_logs(s);
    } else if (gsp_ham_toolbox_event_is_fmo_voice_toggle(event)) {
        uint32_t now_ms = 0;
#ifdef ESP_PLATFORM
        now_ms = (uint32_t)(esp_timer_get_time() / 1000);
#else
        now_ms = s->ticks * 500U;
#endif
        if (s->fmo_voice_last_tap_ms != 0 &&
                now_ms >= s->fmo_voice_last_tap_ms - 1U &&
                now_ms - (s->fmo_voice_last_tap_ms - 1U) <= 650U) {
            s->fmo_voice_last_tap_ms = 0;
            svc_fmo_toggle_mute(s);
        } else {
            s->fmo_voice_last_tap_ms = now_ms + 1U;
        }
        refresh_fmo(s);
    } else if (gsp_ham_toolbox_event_is_fmo_primary_next(event)) {
        svc_fmo_cycle_primary(s);
        refresh_fmo(s);
    } else if (gsp_ham_toolbox_event_is_fmo_hosts_open(event)) {
        show_page(s, PG_FMO_HOSTS);
    } else if (gsp_ham_toolbox_event_is_fmo_host_slot0(event) ||
               gsp_ham_toolbox_event_is_fmo_host_slot1(event) ||
               gsp_ham_toolbox_event_is_fmo_host_slot2(event) ||
               gsp_ham_toolbox_event_is_fmo_host_slot3(event)) {
        const int index =
            gsp_ham_toolbox_event_is_fmo_host_slot0(event) ? 0 :
            (gsp_ham_toolbox_event_is_fmo_host_slot1(event) ? 1 :
             (gsp_ham_toolbox_event_is_fmo_host_slot2(event) ? 2 : 3));
        app_media_fmo_t fmo;
        svc_fmo_get(s, &fmo);
        if (index <= fmo.host_count && index < APP_MEDIA_FMO_MAX_HOSTS) {
            s->fmo_host_slot = index;
            open_keyboard(s, KB_FMO_HOST,
                          index < fmo.host_count ? fmo.hosts[index] : "");
        }
    } else if (gsp_ham_toolbox_event_is_fmo_host_primary0(event) ||
               gsp_ham_toolbox_event_is_fmo_host_primary1(event) ||
               gsp_ham_toolbox_event_is_fmo_host_primary2(event) ||
               gsp_ham_toolbox_event_is_fmo_host_primary3(event)) {
        const int index =
            gsp_ham_toolbox_event_is_fmo_host_primary0(event) ? 0 :
            (gsp_ham_toolbox_event_is_fmo_host_primary1(event) ? 1 :
             (gsp_ham_toolbox_event_is_fmo_host_primary2(event) ? 2 : 3));
        svc_fmo_set_primary(s, index);
        refresh_fmo_hosts(s);
    } else if (gsp_ham_toolbox_event_is_fmo_station_refresh(event)) {
        svc_fmo_refresh(s);
    } else if (gsp_ham_toolbox_event_is_kb_char(event)) {
        const char *charset = s_charsets[s->kb_charset];
        const size_t length = strlen(charset);
        if (arg < length) {
            const size_t current = strlen(s->kb_buf);
            if (current + 2 < sizeof(s->kb_buf)) {
                s->kb_buf[current] = charset[arg];
                s->kb_buf[current + 1] = '\0';
            }
        }
    } else if (gsp_ham_toolbox_event_is_kb_set(event)) {
        if (arg < 4) s->kb_charset = (int)arg;
    } else if (gsp_ham_toolbox_event_is_kb_backspace(event)) {
        size_t length = strlen(s->kb_buf);
        if (length > 0) {
            length--;
            while (length > 0 && ((unsigned char)s->kb_buf[length] & 0xC0) == 0x80) length--;
            s->kb_buf[length] = '\0';
        }
    } else if (gsp_ham_toolbox_event_is_kb_clear(event)) {
        s->kb_buf[0] = '\0';
    } else if (gsp_ham_toolbox_event_is_kb_done(event)) {
        if (s->kb_target == KB_URL) {
            copy_text(s->settings.custom_url, sizeof(s->settings.custom_url), s->kb_buf);
            settings_save(s);
            show_page(s, PG_RADIO);
        } else if (s->kb_target == KB_CW) {
            copy_text(s->cw_text, sizeof(s->cw_text), s->kb_buf[0] ? s->kb_buf : "SOS");
            show_page(s, PG_CW);
        } else if (s->kb_target == KB_SAT_SEARCH) {
            copy_text(s->search_query, sizeof(s->search_query), s->kb_buf);
            s->search_offset = 0;
            show_page(s, PG_SAT_SEARCH);
        } else {
            svc_fmo_set_host_slot(s, s->fmo_host_slot, s->kb_buf);
            show_page(s, PG_FMO_HOSTS);
        }
    }
    refresh_page(s, s->page);
}

static void on_event(esp_gsp_handle_t ui, const esp_gsp_event_t *event, void *ctx)
{
    (void)ui;
    if (!event || event->type != ESP_GSP_EVENT_CALL) return;
    on_action(ctx, event);
}

/* ------------------------------------------------------- Lifecycle API */

#ifndef ESP_PLATFORM
static uint8_t *s_host_catalog_data;

static bool host_catalog_load(void)
{
    if (s_host_catalog_data) return true;
    FILE *file = fopen(HAM_SAT_DATA_FILE, "rb");
    if (!file) return false;
    fseek(file, 0, SEEK_END);
    const long length = ftell(file);
    fseek(file, 0, SEEK_SET);
    if (length <= 0) {
        fclose(file);
        return false;
    }
    uint8_t *buffer = malloc((size_t)length);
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
    s_host_catalog_data = buffer;
    return true;
}
#endif

esp_gsp_err_t app_ham_create(esp_gsp_handle_t ui, app_ham_handle_t *out_handle)
{
    if (!out_handle) return ESP_GSP_ERR_INVALID_ARG;
    *out_handle = NULL;
    if (!ui) return ESP_GSP_ERR_INVALID_ARG;
    struct app_ham *s = calloc(1, sizeof(*s));
    if (!s) return ESP_GSP_ERR_NO_MEM;
    s->ui = ui;
    s->page = PG_HOME;
    s->fmo_picker_tab = FMO_PICKER_ALL;
    s->fmo_compass_sector = 8;
    s->pending_fmo_volume_percent = -1;
    s->home_wifi_icon = -1;
    s->sw_selected = 5;
    s->sat_selected = 0;
    s->sat_search_origin = PG_SAT;
    s->sat_list_page = 0;
    s->sat_dirty = true;
    copy_text(s->cw_text, sizeof(s->cw_text), "CQ CQ DE BH1ABC");
    copy_text(s->exam_notice, sizeof(s->exam_notice),
              "HAM一点通题库 20250728 · 1375 题（A 683 / B 1143 / C 1282）");
    settings_load(s);
#ifdef ESP_PLATFORM
    s->settings_version = app_media_settings_version();
    app_media_set_weather_location(s->settings.lat, s->settings.lon, s->settings.alt_m);
    s->service_lat = s->settings.lat;
    s->service_lon = s->settings.lon;
    s->service_alt = s->settings.alt_m;
    s->service_nmea = false;
    s->service_location_valid = true;
    app_media_radio_set_volume(s->settings.volume);
#endif
    exam_load(s);
    tracked_load(s);
    if (!ham_exam_init()) {
        copy_text(s->exam_notice, sizeof(s->exam_notice), "题库初始化失败");
        remember_error(s, ESP_GSP_FAIL);
    }
#ifndef ESP_PLATFORM
    host_sim_init(s);
    (void)host_catalog_load();
#endif
    remember_error(s, gsp_ham_toolbox_sat_sky_canvas_set_draw_cb(ui, draw_sat_sky, s));
    remember_error(s, gsp_ham_toolbox_fmo_popup_map_canvas_set_draw_cb(
                           ui, draw_fmo_popup_map, s));
    remember_error(s, gsp_ham_toolbox_sstv_canvas_canvas_set_draw_cb(ui, draw_sstv_canvas, s));
    refresh_page(s, PG_HOME);
    s->timer = esp_gsp_timer_create(ui, TICK_MS, tick, s);
    if (!s->timer) {
        remember_error(s, ESP_GSP_ERR_NO_MEM);
        free(s);
        return ESP_GSP_ERR_NO_MEM;
    }
    s->fmo_scroll_timer = esp_gsp_timer_create(ui, 100, fmo_scroll_tick, s);
#ifdef ESP_PLATFORM
    s->orientation_timer = esp_gsp_timer_create(ui, 100, orientation_tick, s);
#endif
    const esp_gsp_err_t err = esp_gsp_on_event(ui, on_event, s);
    if (err != ESP_GSP_OK) {
        if (s->fmo_scroll_timer) (void)esp_gsp_timer_delete(ui, s->fmo_scroll_timer);
#ifdef ESP_PLATFORM
        if (s->orientation_timer) (void)esp_gsp_timer_delete(ui, s->orientation_timer);
#endif
        (void)esp_gsp_timer_delete(ui, s->timer);
        free(s);
        return err;
    }
    (void)esp_gsp_set_pointer_observer(ui, on_pointer, s);
#ifdef ESP_PLATFORM
    ESP_LOGI(TAG, "HAM Toolbox UI ready: sat catalog=%u, exam A=%u", 
             (unsigned)svc_sat_count(s), (unsigned)ham_exam_count(HAM_EXAM_A));
#endif
    *out_handle = s;
    return ESP_GSP_OK;
}

esp_gsp_err_t app_ham_read(app_ham_handle_t handle, app_ham_snapshot_t *out_snapshot)
{
    if (!handle || !out_snapshot) return ESP_GSP_ERR_INVALID_ARG;
    *out_snapshot = (app_ham_snapshot_t){
        .page = handle->page,
        .exam_answered = handle->exam_saved.total[handle->exam_bank],
        .exam_correct = handle->exam_saved.correct[handle->exam_bank],
        .exam_bank = (uint32_t)handle->exam_bank,
        .last_error = handle->last_error,
    };
    return ESP_GSP_OK;
}

esp_gsp_err_t app_ham_destroy(app_ham_handle_t *handle)
{
    if (!handle) return ESP_GSP_ERR_INVALID_ARG;
    struct app_ham *s = *handle;
    if (!s) return ESP_GSP_OK;
    esp_gsp_err_t err = esp_gsp_on_event(s->ui, NULL, NULL);
    if (err != ESP_GSP_OK) return err;
    if (s->timer) {
        err = esp_gsp_timer_delete(s->ui, s->timer);
        if (err != ESP_GSP_OK) return err;
    }
    if (s->fmo_scroll_timer) {
        err = esp_gsp_timer_delete(s->ui, s->fmo_scroll_timer);
        if (err != ESP_GSP_OK) return err;
    }
#ifdef ESP_PLATFORM
    if (s->orientation_timer) {
        err = esp_gsp_timer_delete(s->ui, s->orientation_timer);
        if (err != ESP_GSP_OK) return err;
    }
#endif
#ifndef ESP_PLATFORM
    free(s_host_catalog_data);
    s_host_catalog_data = NULL;
#endif
    free(s);
    *handle = NULL;
    return ESP_GSP_OK;
}

#ifdef ESP_PLATFORM
esp_err_t app_ham_attach_font(esp_gsp_config_t *config)
{
    if (!config) return ESP_ERR_INVALID_ARG;
    config->ttf = bundle_dynamic_font_start;
    config->ttf_size = (size_t)(bundle_dynamic_font_end - bundle_dynamic_font_start);
    return ESP_OK;
}
#endif
