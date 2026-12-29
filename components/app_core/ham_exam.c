// SPDX-License-Identifier: Apache-2.0
#include "ham_exam.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    const uint8_t *data;
    size_t size;
    uint32_t *offsets;
    size_t count;
    uint8_t *owned_data;
} exam_bank_state_t;

static exam_bank_state_t s_banks[HAM_EXAM_BANK_COUNT];
static bool s_initialized;

#ifdef ESP_PLATFORM
extern const uint8_t exam_a_dat_start[] asm("_binary_exam_a_dat_start");
extern const uint8_t exam_a_dat_end[] asm("_binary_exam_a_dat_end");
extern const uint8_t exam_b_dat_start[] asm("_binary_exam_b_dat_start");
extern const uint8_t exam_b_dat_end[] asm("_binary_exam_b_dat_end");
extern const uint8_t exam_c_dat_start[] asm("_binary_exam_c_dat_start");
extern const uint8_t exam_c_dat_end[] asm("_binary_exam_c_dat_end");
#endif

static void free_banks(void)
{
    for (size_t i = 0; i < HAM_EXAM_BANK_COUNT; ++i) {
        free(s_banks[i].offsets);
        free(s_banks[i].owned_data);
        memset(&s_banks[i], 0, sizeof(s_banks[i]));
    }
    s_initialized = false;
}

static bool load_bank_data(size_t bank, const uint8_t **data, size_t *size, uint8_t **owned)
{
    *owned = NULL;
#ifdef ESP_PLATFORM
    static const uint8_t *const starts[] = {exam_a_dat_start, exam_b_dat_start, exam_c_dat_start};
    static const uint8_t *const ends[] = {exam_a_dat_end, exam_b_dat_end, exam_c_dat_end};
    *data = starts[bank];
    *size = (size_t)(ends[bank] - starts[bank]);
    return true;
#else
    static const char *const names[] = {"exam_a.dat", "exam_b.dat", "exam_c.dat"};
    char path[512];
#ifdef HAM_EXAM_DATA_DIR
    snprintf(path, sizeof(path), "%s/%s", HAM_EXAM_DATA_DIR, names[bank]);
#else
    snprintf(path, sizeof(path), "components/app_core/data/%s", names[bank]);
#endif
    FILE *file = fopen(path, "rb");
    if (!file) {
        return false;
    }
    if (fseek(file, 0, SEEK_END) != 0) {
        fclose(file);
        return false;
    }
    const long length = ftell(file);
    if (length <= 0 || fseek(file, 0, SEEK_SET) != 0) {
        fclose(file);
        return false;
    }
    uint8_t *buffer = malloc((size_t)length);
    if (!buffer) {
        fclose(file);
        return false;
    }
    const size_t got = fread(buffer, 1, (size_t)length, file);
    fclose(file);
    if (got != (size_t)length) {
        free(buffer);
        return false;
    }
    *data = buffer;
    *size = got;
    *owned = buffer;
    return true;
#endif
}

bool ham_exam_init(void)
{
    if (s_initialized) {
        return true;
    }
    free_banks();
    for (size_t bank = 0; bank < HAM_EXAM_BANK_COUNT; ++bank) {
        const uint8_t *data = NULL;
        size_t size = 0;
        uint8_t *owned = NULL;
        if (!load_bank_data(bank, &data, &size, &owned) || !data || size == 0) {
            free_banks();
            return false;
        }
        size_t line_count = 0;
        for (size_t i = 0; i < size; ++i) {
            if (data[i] == '\n' && (i + 1 < size || (i > 0 && data[i - 1] != '\n'))) {
                line_count++;
            }
        }
        if (size > 0 && data[size - 1] != '\n') {
            line_count++;
        }
        uint32_t *offsets = line_count ? calloc(line_count, sizeof(*offsets)) : NULL;
        if (line_count && !offsets) {
            free(owned);
            free_banks();
            return false;
        }
        size_t pos = 0;
        for (size_t line = 0; line < line_count; ++line) {
            offsets[line] = (uint32_t)pos;
            while (pos < size && data[pos] != '\n') {
                pos++;
            }
            if (pos < size) {
                pos++;
            }
        }
        s_banks[bank] = (exam_bank_state_t) {
            .data = data,
            .size = size,
            .offsets = offsets,
            .count = line_count,
            .owned_data = owned,
        };
    }
    s_initialized = true;
    return true;
}

void ham_exam_shutdown(void)
{
    free_banks();
}

size_t ham_exam_count(ham_exam_bank_t bank)
{
    if (!s_initialized || bank < 0 || bank >= HAM_EXAM_BANK_COUNT) {
        return 0;
    }
    return s_banks[bank].count;
}

static void copy_field(char *dst, size_t capacity, const uint8_t *start, size_t length)
{
    if (capacity == 0) {
        return;
    }
    if (length >= capacity) {
        length = capacity - 1;
        /* Avoid ending in the middle of a UTF-8 sequence. */
        while (length > 0 && (start[length] & 0xC0) == 0x80) {
            length--;
        }
    }
    memcpy(dst, start, length);
    dst[length] = '\0';
}

bool ham_exam_get(ham_exam_bank_t bank, size_t index, ham_exam_question_t *out)
{
    if (!out || !s_initialized || bank < 0 || bank >= HAM_EXAM_BANK_COUNT ||
            index >= s_banks[bank].count) {
        return false;
    }
    memset(out, 0, sizeof(*out));
    const exam_bank_state_t *state = &s_banks[bank];
    size_t pos = state->offsets[index];
    const size_t end = index + 1 < state->count ? state->offsets[index + 1] : state->size;
    char *destinations[9] = {
        NULL, NULL, out->code, out->prompt, out->answer,
        out->options[0], out->options[1], out->options[2], out->options[3],
    };
    size_t capacities[9] = {
        0, 0, sizeof(out->code), sizeof(out->prompt), sizeof(out->answer),
        sizeof(out->options[0]), sizeof(out->options[1]), sizeof(out->options[2]),
        sizeof(out->options[3]),
    };
    int field = 0;
    while (pos < end && field < 9) {
        const size_t field_start = pos;
        while (pos < end && state->data[pos] != '\t' && state->data[pos] != '\n' && state->data[pos] != '\r') {
            pos++;
        }
        if (field == 0) {
            copy_field(out->id, sizeof(out->id), state->data + field_start, pos - field_start);
        } else if (field == 1) {
            copy_field(out->section, sizeof(out->section), state->data + field_start, pos - field_start);
        } else if (destinations[field]) {
            copy_field(destinations[field], capacities[field], state->data + field_start, pos - field_start);
        }
        while (pos < end && state->data[pos] != '\t') {
            pos++;
        }
        if (pos < end && state->data[pos] == '\t') {
            pos++;
            field++;
        } else {
            break;
        }
    }
    return field >= 4 && out->prompt[0] != '\0' && out->answer[0] != '\0';
}
