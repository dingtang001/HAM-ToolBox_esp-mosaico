#pragma once

#include <stdint.h>

typedef struct {
    uint16_t offset;
    uint16_t count;
} fmo_china_map_ring_t;

extern const int16_t fmo_china_map_points[];
extern const fmo_china_map_ring_t fmo_china_map_rings[];
extern const unsigned fmo_china_map_ring_count;
extern const int16_t fmo_china_map_min_lon;
extern const int16_t fmo_china_map_max_lon;
extern const int16_t fmo_china_map_min_lat;
extern const int16_t fmo_china_map_max_lat;
