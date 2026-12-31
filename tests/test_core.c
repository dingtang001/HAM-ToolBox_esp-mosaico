#include <assert.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ham_fmo.h"
#include "ham_morse.h"
#include "ham_sat_catalog.h"
#include "ham_sat_event.h"
#include "ham_shortwave.h"
#include "ham_util.h"
#include "sstv_decoder.h"
#include "sstv_encoder.h"

#ifndef HAM_SAT_DATA_FILE
#define HAM_SAT_DATA_FILE "components/app_core/data/satellites.bin"
#endif

#define PI 3.14159265358979323846

static void test_morse_and_decoder(void)
{
    char encoded[256];
    const size_t n = ham_morse_encode("SOS 73", encoded, sizeof(encoded));
    assert(n == strlen("... --- ... / --... ...--"));
    assert(strcmp(encoded, "... --- ... / --... ...--") == 0);
    assert(ham_morse_decode_symbol("-.-.") == 'C');
    assert(ham_morse_decode_symbol("........") == '?');

    const uint32_t rate = 16000;
    const double tone = 700.0;
    const uint32_t unit = 960; /* 60 ms, 20 WPM. */
    const size_t capacity = rate * 12;
    int16_t *pcm = calloc(capacity, sizeof(*pcm));
    assert(pcm != NULL);
    size_t used = 0;
    double phase = 0.0;
    const char *message = "SOS SOS";
    for (const char *p = message; *p; ++p) {
        if (*p == ' ') {
            used += unit * 6;
            continue;
        }
        const char *code = ham_morse_code(*p);
        assert(code != NULL);
        for (const char *symbol = code; *symbol; ++symbol) {
            const size_t mark = *symbol == '-' ? unit * 3 : unit;
            for (size_t i = 0; i < mark; ++i) {
                pcm[used++] = (int16_t)lround(sin(phase) * 12000.0);
                phase += 2.0 * PI * tone / rate;
            }
            used += unit;
        }
        if (p[1] && p[1] != ' ') used += unit * 2;
    }
    assert(used < capacity);
    ham_cw_decoder_t decoder;
    ham_cw_decoder_init(&decoder, rate, (float)tone);
    for (size_t offset = 0; offset < used; offset += 512) {
        size_t count = used - offset < 512 ? used - offset : 512;
        ham_cw_decoder_feed(&decoder, pcm + offset, count);
    }
    int16_t silence[8000] = {0};
    ham_cw_decoder_feed(&decoder, silence, 8000);
    assert(strstr(decoder.output, "SOS") != NULL);
    assert(ham_cw_decoder_wpm(&decoder) >= 15);
    free(pcm);
}

static bool test_row_reader(void *ctx, unsigned row, uint8_t *out)
{
    (void)ctx;
    for (unsigned x = 0; x < SSTV_WIDTH; ++x) {
        uint16_t color = ((x / 40 + row / 40) & 1u) ? 0xF800 : 0x07E0;
        out[x * 2] = (uint8_t)(color & 0xFF);
        out[x * 2 + 1] = (uint8_t)(color >> 8);
    }
    return true;
}

static void test_sstv_roundtrip(void)
{
    sstv_encoder_t *encoder = calloc(1, sizeof(*encoder));
    sstv_decoder_t *decoder = calloc(1, sizeof(*decoder));
    int16_t *pcm = calloc(SSTV_TX_TOTAL_SAMPLES, sizeof(*pcm));
    assert(encoder && decoder && pcm);
    sstv_encoder_init(encoder, test_row_reader, NULL);
    size_t used = 0;
    for (;;) {
        size_t got = sstv_encoder_read(encoder, pcm + used, 320);
        if (got == 0) break;
        used += got;
        assert(used <= SSTV_TX_TOTAL_SAMPLES);
    }
    assert(used > 200000);
    sstv_decoder_init(decoder);
    for (size_t offset = 0; offset < used; offset += 512) {
        size_t count = used - offset < 512 ? used - offset : 512;
        sstv_decoder_feed(decoder, pcm + offset, count);
        if (decoder->status == SSTV_COMPLETE) break;
    }
    assert(decoder->status == SSTV_COMPLETE);
    size_t nonzero = 0;
    for (size_t i = 0; i < SSTV_BYTES; i += 97) nonzero += decoder->image[i] != 0;
    assert(nonzero > 100);
    free(encoder);
    free(decoder);
    free(pcm);
}

static void test_write_le16(uint8_t *out, uint16_t value)
{
    out[0] = (uint8_t)value;
    out[1] = (uint8_t)(value >> 8);
}

static void test_write_le32(uint8_t *out, uint32_t value)
{
    test_write_le16(out, (uint16_t)value);
    test_write_le16(out + 2, (uint16_t)(value >> 16));
}

static uint32_t test_crc32(const uint8_t *data, size_t length)
{
    uint32_t crc = 0xFFFFFFFFu;
    while (length--) {
        crc ^= *data++;
        for (int bit = 0; bit < 8; ++bit)
            crc = (crc >> 1) ^ ((0u - (crc & 1u)) & 0xEDB88320u);
    }
    return ~crc;
}

static void test_fmo(void)
{
    ham_fmo_view_t view;
    ham_fmo_view_reset(&view);
    ham_fmo_parse_event(&view,
        "{\"type\":\"qso\",\"subType\":\"callsign\",\"data\":"
        "{\"callsign\":\"BH1ABC\",\"grid\":\"PN26\",\"isSpeaking\":true}}");
    assert(view.speaking);
    assert(strcmp(view.current_callsign, "BH1ABC") == 0);
    assert(strcmp(view.grid, "PN26") == 0);
    assert(view.callsign_seq == 1);
    assert(!view.current_qso_count_known);
    ham_fmo_parse_event(&view,
        "{\"type\":\"qso\",\"subType\":\"callsign\",\"data\":"
        "{\"callsign\":\"BH1ABC\",\"grid\":\"PN26\",\"isSpeaking\":true}}");
    assert(view.callsign_seq == 1);
    ham_fmo_parse_event(&view,
        "{\"type\":\"qso\",\"subType\":\"callsign\",\"data\":"
        "{\"callsign\":\"BH1ABC\",\"isSpeaking\":false}}");
    assert(!view.speaking);
    assert(strcmp(view.last_callsign, "BH1ABC") == 0);
    assert(strcmp(view.last_grid, "PN26") == 0);
    ham_fmo_parse_event(&view,
        "{\"type\":\"qso\",\"subType\":\"callsign\",\"data\":"
        "{\"callsign\":\"BG2HFY\",\"grid\":\"OM89bv\",\"isSpeaking\":true}}");
    assert(strcmp(view.current_callsign, "BG2HFY") == 0);
    assert(strcmp(view.last_callsign, "BH1ABC") == 0);
    assert(view.callsign_seq == 2);
    assert(ham_fmo_parse_station(&view,
        "{\"type\":\"config\",\"subType\":\"getUserPhyDeviceNameResponse\",\"data\":"
        "{\"deviceName\":\"ANYTONE D890UV\"}}"));
    assert(ham_fmo_parse_station(&view,
        "{\"type\":\"config\",\"subType\":\"getUserPhyAntResponse\",\"data\":"
        "{\"ant\":\"J型天线\"}}"));
    assert(strcmp(view.host_device, "ANYTONE D890UV") == 0);
    assert(strcmp(view.host_antenna, "J型天线") == 0);
    assert(view.device[0] == '\0');
    assert(view.antenna[0] == '\0');
    ham_fmo_parse_event(&view,
        "{\"type\":\"qso\",\"subType\":\"callsign\",\"data\":"
        "{\"callsign\":\"BG2KIO\",\"grid\":\"PN25jc\",\"isSpeaking\":true,"
        "\"isHost\":true,\"crossServer\":false}}");
    assert(view.device[0] == '\0');
    assert(view.antenna[0] == '\0');
    assert(view.is_host);
    ham_fmo_parse_event(&view,
        "{\"type\":\"qso\",\"subType\":\"callsign\",\"data\":"
        "{\"callsign\":\"BG9EQY\",\"grid\":\"OM36tf\",\"isSpeaking\":true,"
        "\"isHost\":false,\"crossServer\":false}}");
    assert(view.device[0] == '\0');
    assert(view.antenna[0] == '\0');
    ham_fmo_parse_event(&view,
        "{\"type\":\"qso\",\"subType\":\"callsign\",\"data\":"
        "{\"callsign\":\"BG9EQY\",\"grid\":\"OM36tf\",\"isSpeaking\":true,"
        "\"isHost\":false,\"crossServer\":false,\"rig\":\"FT-5DR\","
        "\"antenna\":\"X510\"}}");
    assert(strcmp(view.device, "FT-5DR") == 0);
    assert(strcmp(view.antenna, "X510") == 0);
    assert(ham_fmo_count_qso_callsign(
        "{\"type\":\"qso\",\"subType\":\"getListResponse\",\"data\":{"
        "\"page\":0,\"pageSize\":20,\"count\":4,\"list\":["
        "{\"toCallsign\":\"BG2KIO\"},{\"toCallsign\":\"bg2kio\"},"
        "{\"toCallsign\":\"P-BG2KIO\"},"
        "{\"toCallsign\":\"BI1FRI\"}]}}", "BG2KIO") == 3);
    assert(ham_fmo_count_qso_callsign(
        "{\"type\":\"qso\",\"subType\":\"getListResponse\",\"data\":{"
        "\"page\":0,\"pageSize\":20,\"count\":3,\"list\":["
        "{\"toCallsign\":\"P-BI4XLD\"},{\"toCallsign\":\"BI4XLD\"},"
        "{\"toCallsign\":\"BI1FRI\"}]}}", "BI4XLD") == 2);
    ham_fmo_parse_event(&view,
        "{\"type\":\"qso\",\"subType\":\"getListResponse\",\"data\":{"
        "\"page\":0,\"pageSize\":5,\"count\":1,\"list\":["
        "{\"toCallsign\":\"P-BI4XLD\",\"grid\":\"OM89bv\"}]}}");
    assert(strcmp(view.qso_logs[0].callsign, "BI4XLD") == 0);
    ham_fmo_parse_event(&view,
        "{\"type\":\"qso\",\"subType\":\"callsign\",\"data\":"
        "{\"callsign\":\"P-BI4XLD\",\"grid\":\"OM89bv\",\"isSpeaking\":true}}");
    assert(strcmp(view.current_callsign, "BI4XLD") == 0);
    assert(view.current_source == HAM_FMO_SOURCE_AI_PASSPORT);
    ham_fmo_parse_event(&view,
        "{\"type\":\"qso\",\"subType\":\"callsign\",\"data\":"
        "{\"callsign\":\"P-BI4XLD\",\"isSpeaking\":false}}");
    assert(strcmp(view.last_callsign, "BI4XLD") == 0);
    assert(view.last_source == HAM_FMO_SOURCE_AI_PASSPORT);
    ham_fmo_parse_event(&view,
        "{\"type\":\"qso\",\"subType\":\"callsign\",\"data\":"
        "{\"callsign\":\"P.BG9EQY\",\"grid\":\"OM36tf\",\"isSpeaking\":true}}");
    assert(strcmp(view.current_callsign, "BG9EQY") == 0);
    assert(view.current_source == HAM_FMO_SOURCE_AI_PASSPORT);
    char normalized_call[24];
    ham_fmo_normalize_callsign("P.BI4RUX", normalized_call, sizeof(normalized_call));
    assert(strcmp(normalized_call, "BI4RUX") == 0);
    ham_fmo_parse_event(&view,
        "{\"type\":\"qso\",\"subType\":\"callsign\",\"data\":"
        "{\"callsign\":\"BA4VAB\",\"grid\":\"PM01eu\",\"isSpeaking\":true}}");
    assert(view.current_source == HAM_FMO_SOURCE_FMO);
    ham_fmo_parse_event(&view,
        "{\"type\":\"qso\",\"subType\":\"callsign\",\"data\":"
        "{\"callsign\":\"BG6DFN\",\"grid\":\"OM83GO\",\"isSpeaking\":true}}");
    assert(view.current_source == HAM_FMO_SOURCE_SOFTWARE);
    ham_fmo_parse_event(&view,
        "{\"type\":\"qso\",\"subType\":\"callsign\",\"data\":"
        "{\"callsign\":\"BG2KIO\",\"grid\":\"PN25JC\",\"isSpeaking\":true}}");
    assert(view.current_source == HAM_FMO_SOURCE_SOFTWARE);
    ham_fmo_parse_event(&view,
        "{\"type\":\"qso\",\"subType\":\"callsign\",\"data\":"
        "{\"callsign\":\"BG2KIO\",\"grid\":\"PN25jc\",\"isSpeaking\":true}}");
    assert(view.current_source == HAM_FMO_SOURCE_FMO);
    ham_fmo_parse_event(&view,
        "{\"type\":\"qso\",\"subType\":\"callsign\",\"data\":"
        "{\"callsign\":\"TESTCLIENT\",\"sourceType\":\"software\","
        "\"grid\":\"PN25jc\",\"isSpeaking\":true}}");
    assert(view.current_source == HAM_FMO_SOURCE_SOFTWARE);

    assert(ham_fmo_source_from_vendor(0x0000u) == HAM_FMO_SOURCE_FMO);
    assert(ham_fmo_source_from_vendor(0x0FFFu) == HAM_FMO_SOURCE_FMO);
    assert(ham_fmo_source_from_vendor(0x1000u) == HAM_FMO_SOURCE_SOFTWARE);
    assert(ham_fmo_source_from_vendor(0x1791u) == HAM_FMO_SOURCE_SOFTWARE);
    assert(ham_fmo_source_from_vendor(0x2FFFu) == HAM_FMO_SOURCE_SOFTWARE);
    assert(ham_fmo_source_from_vendor(0x3000u) == HAM_FMO_SOURCE_FMO);
    assert(ham_fmo_source_from_vendor(0xFFFFFFFFu) == HAM_FMO_SOURCE_FMO);

    ham_fmo_parse_event(&view,
        "{\"type\":\"qso\",\"subType\":\"callsign\",\"data\":{"
        "\"callsign\":\"VENDOR-SW\",\"grid\":\"PM01eu\","
        "\"vendor\":6033,\"isSpeaking\":true}}");
    assert(view.current_source == HAM_FMO_SOURCE_SOFTWARE);
    ham_fmo_parse_event(&view,
        "{\"type\":\"qso\",\"subType\":\"callsign\",\"data\":{"
        "\"callsign\":\"VENDOR-RF\",\"grid\":\"PM01EU\","
        "\"vendor\":12289,\"isSpeaking\":true}}");
    assert(view.current_source == HAM_FMO_SOURCE_FMO);
    ham_fmo_parse_event(&view,
        "{\"type\":\"qso\",\"subType\":\"callsign\",\"data\":{"
        "\"callsign\":\"P-AI\",\"grid\":\"PM01EU\","
        "\"vendor\":12289,\"isSpeaking\":true}}");
    assert(view.current_source == HAM_FMO_SOURCE_AI_PASSPORT);

    uint8_t packet[81] = {0};
    packet[0] = 1;
    test_write_le32(packet + 2, 0x1791u);
    test_write_le32(packet + 6, 2968u);
    memcpy(packet + 10, "BI4RUX", 6);
    test_write_le32(packet + 22, 1000u);
    test_write_le32(packet + 26, 1200u);
    test_write_le32(packet + 30, (uint32_t)sizeof(packet));
    test_write_le16(packet + 34, 1u);
    packet[40] = 0;
    test_write_le32(packet + 41, 721u);
    test_write_le16(packet + 64, 1u);
    test_write_le16(packet + 66, 17u);
    packet[72] = 1;
    test_write_le16(packet + 73, 9u);
    packet[80] = 0x5A;
    test_write_le32(packet + 36,
                    test_crc32(packet + 64, sizeof(packet) - 64));
    ham_fmo_voice_header_t voice;
    assert(ham_fmo_parse_voice_header(packet, sizeof(packet), &voice));
    assert(voice.version == 1 && voice.vendor == 0x1791u);
    assert(voice.uid == 2968u && voice.server_uid == 721u);
    assert(strcmp(voice.callsign, "BI4RUX") == 0);
    assert(voice.frame_num == 1 && voice.length == sizeof(packet));
    assert(voice.stream_begin_utc == 1000u && voice.timestamp == 1200u);
    assert(ham_fmo_source_from_vendor(voice.vendor) == HAM_FMO_SOURCE_SOFTWARE);
    ham_fmo_view_t vendor_view;
    ham_fmo_view_reset(&vendor_view);
    ham_fmo_parse_event(&vendor_view,
        "{\"type\":\"qso\",\"subType\":\"callsign\",\"data\":{"
        "\"callsign\":\"BI4RUX\",\"grid\":\"OM36tf\",\"isSpeaking\":true}}");
    assert(vendor_view.current_source == HAM_FMO_SOURCE_FMO);
    assert(ham_fmo_apply_voice_packet(&vendor_view, packet, sizeof(packet)));
    assert(vendor_view.current_source == HAM_FMO_SOURCE_SOFTWARE);
    packet[80] ^= 1;
    assert(!ham_fmo_parse_voice_header(packet, sizeof(packet), &voice));

    ham_fmo_view_t gps_view;
    ham_fmo_view_reset(&gps_view);
    ham_fmo_parse_event(&gps_view,
        "{\"type\":\"qso\",\"subType\":\"callsign\",\"data\":{"
        "\"callsign\":\"BG9EQY\",\"grid\":\"OM36tf\",\"latitude\":36.22917,"
        "\"longitude\":107.625,\"isSpeaking\":true}}");
    assert(gps_view.current_gps);
    assert(fabs(gps_view.current_lat - 36.22917) < 0.0001);
    assert(fabs(gps_view.current_lon - 107.625) < 0.0001);
    ham_fmo_parse_event(&gps_view,
        "{\"type\":\"qso\",\"subType\":\"callsign\",\"data\":{"
        "\"callsign\":\"\",\"isSpeaking\":false}}");
    assert(gps_view.last_gps && fabs(gps_view.last_lat - 36.22917) < 0.0001);
    ham_fmo_parse_event(&gps_view,
        "{\"type\":\"qso\",\"subType\":\"callsign\",\"data\":{"
        "\"callsign\":\"BI4RUX\",\"grid\":\"PM01ds\",\"isSpeaking\":true}}");
    assert(!gps_view.current_gps && strcmp(gps_view.grid, "PM01ds") == 0);

    assert(ham_fmo_parse_station(&view,
        "{\"type\":\"station\",\"subType\":\"getCurrentResponse\",\"data\":"
        "{\"uid\":441,\"name\":\"Harbin\"}}"));
    assert(view.station_valid && view.station_uid == 441);
    assert(strcmp(view.station, "Harbin") == 0);
    char request[160];
    assert(ham_fmo_build_qso_latest(request, sizeof(request)) > 0);
    assert(strstr(request, "\"subType\":\"getList\"") != NULL);
    assert(ham_fmo_build_pinned_station_list(request, sizeof(request), 0, 40) > 0);
    assert(strstr(request, "\"subType\":\"getPinnedList\"") != NULL);
    assert(ham_fmo_build_active_station_list(request, sizeof(request), 0, 20) > 0);
    assert(strstr(request, "\"subType\":\"getActiveList\"") != NULL);
    assert(ham_fmo_parse_station(&view,
        "{\"type\":\"station\",\"subType\":\"getActiveListResponse\",\"data\":{"
        "\"list\":[{\"uid\":220,\"name\":\"Active A\"},"
        "{\"uid\":3047,\"name\":\"Active B\"}]}}"));
    assert(view.active_station_count == 2);
    assert(view.active_stations[0].uid == 220);
    assert(strcmp(view.active_stations[1].name, "Active B") == 0);
    assert(ham_fmo_parse_station(&view,
        "{\"type\":\"station\",\"subType\":\"getListResponse\",\"data\":{"
        "\"list\":[{\"uid\":1,\"name\":\"A\"},{\"uid\":2,\"name\":\"B\"},"
        "{\"uid\":3,\"name\":\"C\"}]}}"));
    assert(view.station_count == 3);
    assert(view.stations[0].uid == 1 && !view.stations[0].favorite);
    assert(ham_fmo_parse_station(&view,
        "{\"type\":\"station\",\"subType\":\"getPinnedListResponse\",\"data\":{"
        "\"list\":[{\"uid\":2,\"name\":\"B\"},{\"uid\":4,\"name\":\"D\"}]}}"));
    assert(view.station_count == 4);
    assert(view.stations[0].uid == 2 && view.stations[0].favorite);
    assert(view.stations[1].uid == 4 && view.stations[1].favorite);
    assert(view.stations[2].uid == 1 && !view.stations[2].favorite);
    assert(view.stations[3].uid == 3 && !view.stations[3].favorite);
    assert(ham_fmo_parse_station(&view,
        "{\"type\":\"station\",\"subType\":\"getListResponse\",\"data\":{"
        "\"list\":[{\"uid\":3,\"name\":\"C\"},{\"uid\":4,\"name\":\"D\"},"
        "{\"uid\":5,\"name\":\"E\"}]}}"));
    assert(view.station_count == 4);
    assert(view.stations[0].uid == 2 && view.stations[0].favorite);
    assert(view.stations[1].uid == 4 && view.stations[1].favorite);
    assert(view.stations[2].uid == 3 && !view.stations[2].favorite);
    assert(view.stations[3].uid == 5 && !view.stations[3].favorite);

    ham_fmo_view_t own;
    ham_fmo_view_reset(&own);
    assert(ham_fmo_parse_station(&own,
        "{\"type\":\"user\",\"subType\":\"getInfoResponse\",\"data\":{"
        "\"callsign\":\"BG2HFY\",\"uid\":2968}}"));
    assert(strcmp(own.owner_callsign, "BG2HFY") == 0);
    ham_fmo_parse_event(&own,
        "{\"type\":\"qso\",\"subType\":\"callsign\",\"data\":{"
        "\"callsign\":\"BG9EQY\",\"grid\":\"OM36tf\",\"isSpeaking\":true}}");
    assert(own.speaking);
    assert(own.current_source == HAM_FMO_SOURCE_FMO);
    assert(strstr(own.raw_event, "\"callsign\":\"BG9EQY\"") != NULL);
    assert(strcmp(own.raw_event_callsign, "BG9EQY") == 0);
    ham_fmo_parse_event(&own,
        "{\"type\":\"qso\",\"subType\":\"callsign\",\"data\":{"
        "\"callsign\":\"\",\"grid\":\"\",\"isSpeaking\":false}}");
    assert(!own.speaking);
    assert(strcmp(own.last_callsign, "BG9EQY") == 0);
    assert(strcmp(own.last_grid, "OM36tf") == 0);
    assert(strstr(own.raw_event, "BG9EQY") != NULL);
    ham_fmo_parse_event(&own,
        "{\"type\":\"qso\",\"subType\":\"callsign\",\"data\":{"
        "\"callsign\":\"BG2HFY\",\"grid\":\"OM36tf\",\"isSpeaking\":true}}");
    assert(!own.speaking);
    assert(strcmp(own.current_callsign, "BG2HFY") != 0);
    assert(strstr(own.raw_event, "BG2HFY") == NULL);
    assert(strstr(own.raw_event, "BG9EQY") != NULL);
    ham_fmo_parse_event(&own,
        "{\"type\":\"qso\",\"subType\":\"callsign\",\"data\":{"
        "\"callsign\":\"BI4RUX\",\"grid\":\"\",\"isSpeaking\":true,"
        "\"isHost\":false,\"crossServer\":false}}");
    assert(own.current_source == HAM_FMO_SOURCE_SOFTWARE);
    assert(strstr(own.raw_event, "BI4RUX") != NULL);
    ham_fmo_parse_event(&own,
        "{\"type\":\"qso\",\"subType\":\"getListResponse\",\"data\":{"
        "\"page\":0,\"pageSize\":2,\"list\":["
        "{\"toCallsign\":\"BG2HFY\",\"grid\":\"OM36tf\"},"
        "{\"toCallsign\":\"BI4RUX\",\"grid\":\"\"}]}}");
    assert(own.qso_log_valid && own.qso_log_count == 1);
    assert(strcmp(own.qso_logs[0].callsign, "BI4RUX") == 0);

    ham_fmo_view_t late_owner;
    ham_fmo_view_reset(&late_owner);
    ham_fmo_parse_event(&late_owner,
        "{\"type\":\"qso\",\"subType\":\"callsign\",\"data\":{"
        "\"callsign\":\"BG2HFY\",\"grid\":\"OM36tf\",\"isSpeaking\":true}}");
    assert(late_owner.speaking);
    assert(ham_fmo_parse_station(&late_owner,
        "{\"type\":\"user\",\"subType\":\"getInfoResponse\",\"data\":{"
        "\"callsign\":\"P-BG2HFY\"}}"));
    assert(!late_owner.speaking);
    assert(late_owner.current_callsign[0] == '\0');
    assert(late_owner.last_callsign[0] == '\0');
    assert(late_owner.raw_event[0] == '\0');

    char user_request[128];
    assert(ham_fmo_build_user_info(user_request, sizeof(user_request)) > 0);
    assert(strstr(user_request, "\"type\":\"user\"") != NULL);
    assert(strstr(user_request, "\"subType\":\"getInfo\"") != NULL);

    char address[128];
    assert(ham_geo_address_parse(
        "{\"principalSubdivision\":\"北京市\",\"city\":\"北京市\","
        "\"locality\":\"东城区\",\"localityInfo\":{\"administrative\":["
        "{\"name\":\"中华人民共和国\",\"adminLevel\":2},"
        "{\"name\":\"北京市\",\"adminLevel\":4},"
        "{\"name\":\"北京市\",\"adminLevel\":4},"
        "{\"name\":\"东城区\",\"adminLevel\":6},"
        "{\"name\":\"东华门街道\",\"adminLevel\":8}]}}",
        address, sizeof(address)));
    assert(strcmp(address, "北京市东城区") == 0);
    assert(ham_geo_address_parse(
        "{\"principalSubdivision\":\"广东省\",\"city\":\"深圳市\","
        "\"locality\":\"福田区\"}", address, sizeof(address)));
    assert(strcmp(address, "广东省深圳市福田区") == 0);
}

static uint8_t *read_file(const char *path, size_t *size)
{
    FILE *file = fopen(path, "rb");
    assert(file != NULL);
    fseek(file, 0, SEEK_END);
    long length = ftell(file);
    fseek(file, 0, SEEK_SET);
    assert(length > 0);
    uint8_t *data = malloc((size_t)length);
    assert(data != NULL);
    assert(fread(data, 1, (size_t)length, file) == (size_t)length);
    fclose(file);
    *size = (size_t)length;
    return data;
}

static void test_satellite_catalog(void)
{
    size_t size = 0;
    uint8_t *catalog = read_file(HAM_SAT_DATA_FILE, &size);
    assert(ham_sat_catalog_bind(catalog, size));
    assert(ham_sat_catalog_count() == 53);
    ham_sat_gp_t sat, curated;
    assert(ham_sat_catalog_find_norad(25544, &sat));
    assert(ham_sat_catalog_find_norad(27607, &curated));
    assert(ham_sat_catalog_find_norad(43017, &curated));
    assert(ham_sat_catalog_find_norad(59112, &curated));
    assert(!ham_sat_catalog_find_norad(56030, &curated));
    assert(strcmp(sat.name, "ISS (ZARYA)") == 0);
    ham_sat_position_t position;
    assert(ham_sat_gp_position(&sat, 1796086000LL, 45.8038, 126.5349, 150.0, &position));
    assert(position.range_km > 300.0 && position.range_km < 20000.0);
    assert(position.azimuth_deg >= 0.0 && position.azimuth_deg < 360.0);
    assert(position.elevation_deg >= -90.0 && position.elevation_deg <= 90.0);
    ham_sat_pass_t passes[3];
    size_t pass_count = ham_sat_gp_predict_passes(
        &sat, 1796086000LL, 24, 45.8038, 126.5349, 150.0, passes, 3);
    assert(pass_count >= 1 && pass_count <= 3);
    assert(passes[0].los_unix > passes[0].aos_unix);

    ham_sat_gp_t results[5];
    size_t total = 0;
    size_t got = ham_sat_catalog_search("ISS", 0, results, 5, &total);
    assert(got == 1 && total == 1);
    assert(ham_sat_catalog_search("25544", 0, results, 5, &total) >= 1);
    assert(results[0].norad == 25544);
    free(catalog);
}

static void test_satellite_sstv_events(void)
{
    static const char feed[] =
        "<rss><channel>"
        "<item><title>ARISS Series 35 SSTV Event</title>"
        "<pubDate>Mon, 09 Nov 2026 19:23:00 +0000</pubDate>"
        "<description><![CDATA[The event begins on Monday, November 9 at 17:45 UTC "
        "and ends on Monday, November 16 at 08:15 UTC.]]></description></item>"
        "<item><title>ARISS Beyond the ISS</title>"
        "<pubDate>Thu, 05 Mar 2026 20:05:08 +0000</pubDate>"
        "<description><![CDATA[No image event here.]]></description></item>"
        "<item><title>Holiday SSTV Event</title>"
        "<pubDate>Fri, 25 Dec 2026 12:00:00 +0000</pubDate>"
        "<description><![CDATA[SSTV will end on Sunday, January 5 at 14:20 UTC.]]>"
        "</description></item>"
        "</channel></rss>";
    ham_sat_event_t events[HAM_SAT_EVENT_MAX];
    const size_t count = ham_sat_events_parse_ariss_rss(
        feed, sizeof(feed) - 1, events, HAM_SAT_EVENT_MAX);
    assert(count == 2);
    assert(events[0].norad == 25544);
    assert(events[0].announced_unix == 1794252180LL);
    assert(events[0].end_unix == 1794816900LL);
    assert(strcmp(events[0].satellite, "ISS") == 0);
    assert(!ham_sat_event_active(&events[0], events[0].announced_unix - 1));
    assert(ham_sat_event_active(&events[0], events[0].announced_unix));
    assert(ham_sat_event_active(&events[0], events[0].end_unix - 1));
    assert(!ham_sat_event_active(&events[0], events[0].end_unix));
    assert(events[1].announced_unix == 1798200000LL);
    assert(events[1].end_unix == 1799158800LL);
}

static void test_shortwave(void)
{
    assert(ham_hf_band_count() == 11);
    const ham_hf_band_t *band20 = ham_hf_band_at(5);
    assert(strcmp(band20->name, "20m") == 0);
    const double noon = ham_solar_elevation_deg(45.0, 126.0, 1796130000LL);
    assert(noon > -90.0 && noon < 90.0);
    assert(ham_hf_condition(band20, 50.0) == 2);
    assert(ham_hf_condition(band20, -30.0) == 1);
    assert(ham_hf_condition(ham_hf_band_at(7), -30.0) == 0);
    assert(ham_city_name(45.8, 126.5) != NULL);

    static const char solar_xml[] =
        "<solar><solardata><solarflux>111</solarflux><aindex>26</aindex>"
        "<kindex>3</kindex><xray>B8.5</xray><sunspots>95</sunspots>"
        "<solarwind>589.7</solarwind><magneticfield>-5.6</magneticfield>"
        "<geomagfield>UNSETTLD</geomagfield><calculatedconditions>"
        "<band name=\"80m-40m\" time=\"day\">Poor</band>"
        "<band name=\"30m-20m\" time=\"day\">Good</band>"
        "<band name=\"17m-15m\" time=\"day\">Fair</band>"
        "<band name=\"12m-10m\" time=\"day\">Poor</band>"
        "<band name=\"80m-40m\" time=\"night\">Fair</band>"
        "<band name=\"30m-20m\" time=\"night\">Good</band>"
        "<band name=\"17m-15m\" time=\"night\">Fair</band>"
        "<band name=\"12m-10m\" time=\"night\">Poor</band>"
        "</calculatedconditions></solardata></solar>";
    ham_space_weather_t space;
    assert(ham_space_weather_parse_xml(solar_xml, &space));
    assert(space.valid && space.sunspots == 95);
    assert(fabsf(space.solar_flux - 111.0f) < 0.1f);
    assert(space.a_index == 26 && space.k_index == 3);
    assert(strcmp(space.xray, "B8.5") == 0);
    assert(strcmp(space.geomag, "UNSETTLD") == 0);
    assert(space.hf_day[0] == 0 && space.hf_day[1] == 2);
    assert(space.hf_night[0] == 1 && space.hf_night[3] == 0);
    const ham_hf_band_t *band10 = ham_hf_band_at(9);
    space.sunspots = 20;
    space.solar_flux = 70.0f;
    space.k_index = 2;
    assert(ham_hf_condition_with_weather(band10, 50.0, &space) == 1);
    space.sunspots = 150;
    space.solar_flux = 160.0f;
    assert(ham_hf_condition_with_weather(band10, 50.0, &space) == 2);
    space.k_index = 8;
    assert(ham_hf_condition_with_weather(band10, 50.0, &space) == 0);
}

static void test_orientation(void)
{
    assert(ham_gravity_display_rotation(0.0f, 1.0f) == 0);
    assert(ham_gravity_display_rotation(0.0f, -1.0f) == 180);
    assert(ham_gravity_display_rotation(1.0f, 0.0f) == 90);
    assert(ham_gravity_display_rotation(-1.0f, 0.0f) == 270);
    assert(ham_gravity_display_rotation(0.0f, 0.0f) == -1);
    assert(ham_gravity_display_rotation(0.7f, 0.7f) == -1);
}

static void test_fmo_remote_grid(void)
{
    double lat = 0.0;
    double lon = 0.0;
    assert(ham_grid_to_latlon("PN25jc", &lat, &lon));
    assert(fabs(lat - 45.1041667) < 0.00001);
    assert(fabs(lon - 124.7916667) < 0.00001);
    assert(ham_grid_to_latlon(" pn25 jc ", &lat, &lon));
    assert(fabs(lat - 45.1041667) < 0.00001);
    assert(fabs(lon - 124.7916667) < 0.00001);
    assert(!ham_grid_to_latlon("PN2A", &lat, &lon));
    assert(!ham_grid_to_latlon("P", &lat, &lon));
    assert(!ham_grid_to_latlon(NULL, &lat, &lon));
}

static void test_fmo_aprs_beacon(void)
{
    char callsign[24] = {0};
    char rig[48] = {0};
    char antenna[48] = {0};
    bool has_position = false;
    double lat = 0.0, lon = 0.0;
    bool fmo_symbol = false;
    const char *own_beacon =
        "BG2HFY-15>APFMO4,TCPIP*,qAC,T2YANTAI:="
        "4544.51NF12637.22EiFMO-V4,BEACON,CERT:imNGTU8EaHVzZXJDZXJ0GQPpZkJHMkhGWRkLmFgg"
        "Rx3bUxfW8u3vh6dIWYtQba7IZTOHhLPB01_NhFfjZcUaamdNWhpsSIDaWEAzIPHVelnt4f-LIwVs757U2xg"
        "qrZXMH8mfsQKrsOXv9RxHMg9kkSlW6E45Ee0_UGD8h6n-OL5x5IgB1rf-JfMI,FREQ:438.5000,"
        "RIG:ANYTONE D890UV,ANT:哈尔滨,SIG:BByX2XZYUx4TGezvAsDM-iwRhbfGpr4JtD"
        "Q-P-OzkGqtN-FdJH7yFQQOiRnAxEvtLVxlzpKsGVSDHzluI6NpAg";
    assert(ham_fmo_parse_aprs_beacon(own_beacon, callsign, sizeof(callsign),
                                     rig, sizeof(rig), antenna, sizeof(antenna),
                                     &has_position, &lat, &lon, &fmo_symbol));
    assert(strcmp(callsign, "BG2HFY-15") == 0);
    assert(strcmp(rig, "ANYTONE D890UV") == 0);
    assert(strcmp(antenna, "哈尔滨") == 0);
    assert(has_position);
    assert(fabs(lat - 45.741833) < 0.00001);
    assert(fabs(lon - 126.620333) < 0.00001);
    assert(fmo_symbol);

    const char *remote_beacon =
        "BG5ESN-15>APFMO4,TCPIP*:=3037.98N/11932.20EI "
        "FMO-V4,BEACON,CERT:abc,FREQ:438.5000,HEIGHT:15,RIG:FT-5DR,ANT:J型天线,SIG:def";
    assert(ham_fmo_parse_aprs_beacon(remote_beacon, callsign, sizeof(callsign),
                                     rig, sizeof(rig), antenna, sizeof(antenna),
                                     &has_position, &lat, &lon, &fmo_symbol));
    assert(strcmp(callsign, "BG5ESN-15") == 0);
    assert(strcmp(rig, "FT-5DR") == 0);
    assert(strcmp(antenna, "J型天线") == 0);
    assert(has_position);
    assert(fabs(lat - 30.633) < 0.00001);
    assert(fabs(lon - 119.536667) < 0.00001);
    assert(!fmo_symbol);

    const char *bg6dfn_beacon =
        "BG6DFN-16>APFMO4,TCPIP*,qAC,T2YANTAI:FMO-V4,BEACON,"
        "CERT:imNGTU8EaHVzZXJDZXJ0GwAVKVCwTiPCZkJHNkRGThoACmUZWCAKkl9K0iTVMZCgupwA_D3KH6SV5YOvxU7lrkjB17vZRxpq9xl9GnCcBX1YQM0cumZIMRCNry--QG0rhbHc8DIacTsw944lP05SB2k7Orha6HzApFp3qM8L4Kc8Cz9KaZN5tQu1eQcMWlJiqgg,"
        "FREQ:434.0740,HEIGHT:666,RIG:泉盛K1,ANT:原装";
    assert(ham_fmo_parse_aprs_beacon(bg6dfn_beacon, callsign, sizeof(callsign),
                                     rig, sizeof(rig), antenna, sizeof(antenna),
                                     &has_position, &lat, &lon, &fmo_symbol));
    assert(strcmp(callsign, "BG6DFN-16") == 0);
    assert(strcmp(rig, "泉盛K1") == 0);
    assert(strcmp(antenna, "原装") == 0);
    assert(!has_position);
    assert(!fmo_symbol);

    assert(!ham_fmo_parse_aprs_beacon(
        "BG9PZK-12>APFMO4,TCPIP*,qAC,T2SYDNEY:=3731.25N/10542.50EI"
        "FMO-V4,STATION,CERT:abc,CN,测试台站,rflink.example,P45720,F5000KM,U0/20,SIG:def",
        callsign, sizeof(callsign), rig, sizeof(rig), antenna, sizeof(antenna),
        &has_position, &lat, &lon, &fmo_symbol));
}

int main(void)
{
    test_morse_and_decoder();
    test_sstv_roundtrip();
    test_fmo();
    test_satellite_catalog();
    test_satellite_sstv_events();
    test_shortwave();
    test_orientation();
    test_fmo_remote_grid();
    test_fmo_aprs_beacon();
    puts("core tests: PASS");
    return 0;
}
