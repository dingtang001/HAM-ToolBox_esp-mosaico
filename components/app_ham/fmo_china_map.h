#pragma once

#include <stdint.h>

typedef struct {
    uint16_t offset;
    uint16_t count;
} fmo_china_map_ring_t;

extern const int16_t fmo_china_map_points[];
extern const fmo_china_map_ring_t fmo_china_map_rings[];
extern const unsigned fmo_china_map_ring_count;
