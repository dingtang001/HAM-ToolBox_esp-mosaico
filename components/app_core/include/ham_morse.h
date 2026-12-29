// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define HAM_CW_OUTPUT_MAX 192

/** Return the International Morse code for one ASCII character, or NULL. */
const char *ham_morse_code(char c);

/** Encode ASCII text as dot/dash groups separated by spaces and " / " words.
 * Returns the number of bytes written, excluding the terminator; zero on error. */
size_t ham_morse_encode(const char *text, char *out, size_t capacity);

/** Decode one valid dot/dash group to its character; returns '?' otherwise. */
char ham_morse_decode_symbol(const char *code);

/** Streaming Goertzel CW decoder for 16-bit mono PCM. */
typedef struct {
    uint32_t sample_rate;
    double tone_hz;
    double coeff;
    double env;
    double noise;
    double peak;
    uint32_t frame_size;
    uint32_t frame_pos;
    int16_t frame_buf[256];
    uint64_t processed_samples;
    uint32_t state_since_ms;
    uint32_t unit_ms;
    uint32_t marks;
    bool key_down;
    char code[8];
    uint8_t code_len;
    char output[HAM_CW_OUTPUT_MAX];
    uint8_t output_len;
} ham_cw_decoder_t;

/** Reset a decoder for samples_per_second (8000..48000) and tone_hz (350..1500). */
void ham_cw_decoder_init(ham_cw_decoder_t *decoder, uint32_t sample_rate, float tone_hz);

/** Feed mono signed 16-bit PCM; decoded text accumulates in decoder->output. */
void ham_cw_decoder_feed(ham_cw_decoder_t *decoder, const int16_t *samples, size_t count);

/** Current estimated sending speed in words per minute (PARIS convention). */
uint32_t ham_cw_decoder_wpm(const ham_cw_decoder_t *decoder);

#ifdef __cplusplus
}
#endif
