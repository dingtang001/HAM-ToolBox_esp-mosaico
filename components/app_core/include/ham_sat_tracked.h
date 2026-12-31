// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <stddef.h>
#include <stdint.h>

#define HAM_SAT_TRACKED_MAX 32
#define HAM_SAT_TRACKED_MAGIC 0x48545231u

typedef struct {
    uint32_t magic;
    uint32_t count;
    uint32_t ids[HAM_SAT_TRACKED_MAX];
} ham_sat_tracked_storage_t;

static inline unsigned ham_sat_tracked_defaults(
    uint32_t out[HAM_SAT_TRACKED_MAX])
{
    static const uint32_t defaults[] = {
        25544, 27607, 43017, 39444, 44909, 50466, 53109, 61781,
    };
    const unsigned count = (unsigned)(sizeof(defaults) / sizeof(defaults[0]));
    if (out) {
        for (unsigned i = 0; i < count; ++i) out[i] = defaults[i];
    }
    return count;
}
