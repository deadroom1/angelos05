#ifndef BITMAP_H
#define BITMAP_H

#include "types.h"

void bitmap_clear(uint8_t *bitmap, uint32_t bit_count);
void bitmap_set(uint8_t *bitmap, uint32_t bit);
void bitmap_reset(uint8_t *bitmap, uint32_t bit);
int bitmap_test(const uint8_t *bitmap, uint32_t bit);
int bitmap_find_free_range(const uint8_t *bitmap, uint32_t bit_count,
                           uint32_t range_length, uint32_t *first_bit);

#endif
