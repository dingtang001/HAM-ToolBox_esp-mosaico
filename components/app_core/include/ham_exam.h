// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    HAM_EXAM_A = 0,
    HAM_EXAM_B,
    HAM_EXAM_C,
    HAM_EXAM_BANK_COUNT,
} ham_exam_bank_t;

typedef struct {
    char id[16];
    char section[20];
    char code[24];
    char prompt[640];
    char answer[8];
    char options[4][320];
} ham_exam_question_t;

/** Load indices for all embedded banks; call once before ham_exam_get. */
bool ham_exam_init(void);
void ham_exam_shutdown(void);

/** Number of questions in bank, or 0 for an invalid bank. */
size_t ham_exam_count(ham_exam_bank_t bank);

/** Copy one question into caller-owned storage; false if bank/index is invalid. */
bool ham_exam_get(ham_exam_bank_t bank, size_t index, ham_exam_question_t *out);

#ifdef __cplusplus
}
#endif
