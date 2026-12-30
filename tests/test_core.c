#include <assert.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ham_exam.h"
#include "ham_fmo.h"
#include "ham_morse.h"
#include "ham_sat_catalog.h"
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

static void test_exam(void)
{
    assert(ham_exam_init());
    assert(ham_exam_count(HAM_EXAM_A) == 683);
    assert(ham_exam_count(HAM_EXAM_B) == 1143);
    assert(ham_exam_count(HAM_EXAM_C) == 1282);
    ham_exam_question_t q;
    assert(ham_exam_get(HAM_EXAM_A, 0, &q));
    assert(strcmp(q.answer, "AC") == 0);
    assert(strstr(q.prompt, "无线电管理") != NULL);
    assert(strlen(q.options[0]) > 4);
    ham_exam_shutdown();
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
    ham_fmo_parse_event(&view,
        "{\"type\":\"qso\",\"subType\":\"callsign\",\"data\":"
        "{\"callsign\":\"BH1ABC\",\"isSpeaking\":false}}");
    assert(!view.speaking);
    assert(view.last_callsign[0] == '\0');
    ham_fmo_parse_event(&view,
        "{\"type\":\"qso\",\"subType\":\"callsign\",\"data\":"
        "{\"callsign\":\"BG2HFY\",\"grid\":\"OM89bv\",\"isSpeaking\":true}}");
    assert(strcmp(view.current_callsign, "BG2HFY") == 0);
    assert(strcmp(view.last_callsign, "BH1ABC") == 0);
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
    assert(ham_sat_catalog_count() == 17015);
    ham_sat_gp_t sat;
    assert(ham_sat_catalog_find_norad(25544, &sat));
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
    assert(got == 5 && total == 14);
    assert(ham_sat_catalog_search("25544", 0, results, 5, &total) >= 1);
    assert(results[0].norad == 25544);
    free(catalog);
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
}

int main(void)
{
    test_morse_and_decoder();
    test_sstv_roundtrip();
    test_exam();
    test_fmo();
    test_satellite_catalog();
    test_shortwave();
    puts("core tests: PASS");
    return 0;
}
