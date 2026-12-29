#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#define SSTV_WIDTH 320
#define SSTV_HEIGHT 240
#define SSTV_BPP 2
#define SSTV_PIXELS (SSTV_WIDTH*SSTV_HEIGHT)
#define SSTV_BYTES (SSTV_PIXELS*SSTV_BPP)
typedef enum { SSTV_WAITING, SSTV_RECEIVING, SSTV_COMPLETE, SSTV_INTERRUPTED } sstv_status_t;
/* Portable 8 kHz Robot36 receiver. RGB332 preview, no runtime allocations. */
typedef struct {
    uint8_t image[SSTV_BYTES];
    uint8_t even_y[SSTV_WIDTH], even_cr[SSTV_WIDTH];
    float fir[31], taps[31], prev_i, prev_q, smooth;
    float line[1140];
    unsigned leader_max,vis_starts,leader_gap;
    unsigned pos, clock, leader, sync_run, vis_start, vis_bit, vis_code;
    unsigned line_start, lines, generation, header_deadline;
    float vis_sum; unsigned vis_count;
    bool armed, vis, scanning, pair;
    sstv_status_t status;
} sstv_decoder_t;
void sstv_decoder_init(sstv_decoder_t *d);
/* Preserve the last preview; require a fresh valid VIS after any discontinuity. */
void sstv_decoder_break(sstv_decoder_t *d);
void sstv_decoder_feed(sstv_decoder_t *d, const int16_t *pcm, size_t count);
