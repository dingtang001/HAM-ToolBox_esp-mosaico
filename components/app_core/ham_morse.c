// SPDX-License-Identifier: Apache-2.0
#include "ham_morse.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

typedef struct {
    char ch;
    const char *code;
} morse_entry_t;

static const morse_entry_t s_morse[] = {
    {'A', ".-"}, {'B', "-..."}, {'C', "-.-."}, {'D', "-.."},
    {'E', "."}, {'F', "..-."}, {'G', "--."}, {'H', "...."},
    {'I', ".."}, {'J', ".---"}, {'K', "-.-"}, {'L', ".-.."},
    {'M', "--"}, {'N', "-."}, {'O', "---"}, {'P', ".--."},
    {'Q', "--.-"}, {'R', ".-."}, {'S', "..."}, {'T', "-"},
    {'U', "..-"}, {'V', "...-"}, {'W', ".--"}, {'X', "-..-"},
    {'Y', "-.--"}, {'Z', "--.."},
    {'0', "-----"}, {'1', ".----"}, {'2', "..---"}, {'3', "...--"},
    {'4', "....-"}, {'5', "....."}, {'6', "-...."}, {'7', "--..."},
    {'8', "---.."}, {'9', "----."},
    {'.', ".-.-.-"}, {',', "--..--"}, {'?', "..--.."}, {'/', "-..-."},
    {'=', "-...-"}, {'+', ".-.-."}, {'-', "-....-"}, {':', "---..."},
    {'@', ".--.-."}, {'\'', ".----."},
};

static char upper_ascii(char c)
{
    return (c >= 'a' && c <= 'z') ? (char)(c - ('a' - 'A')) : c;
}

const char *ham_morse_code(char c)
{
    c = upper_ascii(c);
    for (size_t i = 0; i < sizeof(s_morse) / sizeof(s_morse[0]); ++i) {
        if (s_morse[i].ch == c) {
            return s_morse[i].code;
        }
    }
    return NULL;
}

char ham_morse_decode_symbol(const char *code)
{
    if (!code) {
        return '?';
    }
    for (size_t i = 0; i < sizeof(s_morse) / sizeof(s_morse[0]); ++i) {
        if (strcmp(s_morse[i].code, code) == 0) {
            return s_morse[i].ch;
        }
    }
    return '?';
}

size_t ham_morse_encode(const char *text, char *out, size_t capacity)
{
    if (!text || !out || capacity == 0) {
        return 0;
    }
    size_t used = 0;
    out[0] = '\0';
    bool have_group = false;
    bool pending_space = false;
    for (const unsigned char *p = (const unsigned char *)text; *p; ++p) {
        if (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r') {
            pending_space = have_group;
            continue;
        }
        const char *code = ham_morse_code((char)*p);
        if (!code) {
            continue;
        }
        const char *separator = pending_space ? " / " : (have_group ? " " : "");
        const size_t sep_len = strlen(separator);
        const size_t code_len = strlen(code);
        if (used + sep_len + code_len + 1 > capacity) {
            break;
        }
        memcpy(out + used, separator, sep_len);
        used += sep_len;
        memcpy(out + used, code, code_len);
        used += code_len;
        out[used] = '\0';
        have_group = true;
        pending_space = false;
    }
    return used;
}

static void append_char(ham_cw_decoder_t *d, char c)
{
    if (d->output_len + 1 < HAM_CW_OUTPUT_MAX) {
        d->output[d->output_len++] = c;
        d->output[d->output_len] = '\0';
    }
}

static void finish_code(ham_cw_decoder_t *d)
{
    if (d->code_len == 0) {
        return;
    }
    d->code[d->code_len] = '\0';
    append_char(d, ham_morse_decode_symbol(d->code));
    d->code_len = 0;
}

static void update_unit(ham_cw_decoder_t *d, bool dash, uint32_t mark_ms)
{
    float sample = dash ? (float)mark_ms / 3.0f : (float)mark_ms;
    if (sample < 28.0f) {
        sample = 28.0f;
    } else if (sample > 150.0f) {
        sample = 150.0f;
    }
    float unit = 0.82f * (float)d->unit_ms + 0.18f * sample;
    if (unit < 32.0f) {
        unit = 32.0f;
    } else if (unit > 150.0f) {
        unit = 150.0f;
    }
    d->unit_ms = (uint32_t)(unit + 0.5f);
}

void ham_cw_decoder_init(ham_cw_decoder_t *d, uint32_t sample_rate, float tone_hz)
{
    if (!d) {
        return;
    }
    memset(d, 0, sizeof(*d));
    if (sample_rate < 8000 || sample_rate > 48000) {
        sample_rate = 16000;
    }
    if (tone_hz < 350.0f || tone_hz > 1500.0f) {
        tone_hz = 700.0f;
    }
    d->sample_rate = sample_rate;
    d->tone_hz = tone_hz;
    d->coeff = 2.0 * cos(2.0 * 3.14159265358979323846 * tone_hz / (double)sample_rate);
    d->frame_size = sample_rate / 200; /* 5 ms decision frames. */
    if (d->frame_size < 32) {
        d->frame_size = 32;
    }
    d->env = 0.0;
    d->noise = 1e-7;
    d->peak = 1e-4;
    d->unit_ms = 60; /* 20 WPM starting estimate. */
}

static void process_frame(ham_cw_decoder_t *d, const int16_t *frame)
{
    double s1 = 0.0;
    double s2 = 0.0;
    for (uint32_t i = 0; i < d->frame_size; ++i) {
        const double x = (double)frame[i] / 32768.0;
        const double s = x + d->coeff * s1 - s2;
        s2 = s1;
        s1 = s;
    }
    double power = s1 * s1 + s2 * s2 - d->coeff * s1 * s2;
    power /= (double)d->frame_size * (double)d->frame_size;
    if (power < 0.0) {
        power = 0.0;
    }
    d->env = 0.50 * d->env + 0.50 * power;
    d->noise += (d->env < d->noise * 2.5 ? 0.035 : 0.0015) * (d->env - d->noise);
    if (d->noise < 1e-8) {
        d->noise = 1e-8;
    }
    d->peak += (d->env > d->peak ? 0.22 : -0.0025) * (d->env - d->peak);
    if (d->peak < d->noise * 4.0) {
        d->peak = d->noise * 4.0;
    }
    double threshold = d->noise * 7.0;
    const double peak_threshold = d->peak * 0.16;
    if (threshold < peak_threshold) {
        threshold = peak_threshold;
    }
    if (threshold < 2.5e-5) {
        threshold = 2.5e-5;
    }

    const uint32_t now_ms = (uint32_t)(d->processed_samples * 1000u / d->sample_rate);
    const bool should_be_down = d->env > threshold * (d->key_down ? 0.62 : 1.22);
    if (should_be_down && !d->key_down) {
        if (d->marks > 0) {
            const uint32_t gap = now_ms - d->state_since_ms;
            if (gap > d->unit_ms * 2u) {
                finish_code(d);
            }
        }
        d->key_down = true;
        d->state_since_ms = now_ms;
    } else if (!should_be_down && d->key_down) {
        const uint32_t mark_ms = now_ms - d->state_since_ms;
        d->key_down = false;
        d->state_since_ms = now_ms;
        if (mark_ms >= 16u) {
            const uint32_t dot_limit = d->unit_ms * 22u / 10u;
            const bool dash = mark_ms > dot_limit;
            if (d->code_len < 6) {
                d->code[d->code_len++] = dash ? '-' : '.';
            }
            d->marks++;
            update_unit(d, dash, mark_ms);
        }
    }

    if (!d->key_down && d->marks > 0) {
        const uint32_t gap = now_ms - d->state_since_ms;
        if (d->code_len > 0 && gap > d->unit_ms * 21u / 10u) {
            finish_code(d);
        }
        if (d->code_len == 0 && d->output_len > 0 &&
                d->output[d->output_len - 1] != ' ' && gap > d->unit_ms * 6u) {
            append_char(d, ' ');
        }
    }
}

void ham_cw_decoder_feed(ham_cw_decoder_t *d, const int16_t *samples, size_t count)
{
    if (!d || !samples || count == 0 || d->frame_size == 0) {
        return;
    }
    while (count > 0) {
        const size_t room = d->frame_size - d->frame_pos;
        uint32_t take = (uint32_t)(count < room ? count : room);
        /* Holding a scratch frame in the decoder is unnecessary: each caller
         * block is consumed directly after accumulating through a work copy. */
        for (uint32_t i = 0; i < take; ++i) {
            d->frame_buf[d->frame_pos + i] = samples[i];
        }
        d->frame_pos += take;
        d->processed_samples += take;
        samples += take;
        count -= take;
        if (d->frame_pos == d->frame_size) {
            process_frame(d, d->frame_buf);
            d->frame_pos = 0;
        }
    }
}

uint32_t ham_cw_decoder_wpm(const ham_cw_decoder_t *d)
{
    if (!d || d->unit_ms == 0) {
        return 20;
    }
    return (uint32_t)(1200.0f / (float)d->unit_ms + 0.5f);
}
