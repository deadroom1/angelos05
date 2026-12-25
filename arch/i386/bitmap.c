#include "../../lib/bitmap.h"

void bitmap_clear(uint8_t *bitmap, uint32_t bit_count) {
    uint32_t byte_count = (bit_count + 7u) / 8u;
    for (uint32_t index = 0; index < byte_count; index++) bitmap[index] = 0;
}

void bitmap_set(uint8_t *bitmap, uint32_t bit) {
    bitmap[bit / 8u] |= (uint8_t)(1u << (bit % 8u));
}

void bitmap_reset(uint8_t *bitmap, uint32_t bit) {
    bitmap[bit / 8u] &= (uint8_t)~(1u << (bit % 8u));
}

int bitmap_test(const uint8_t *bitmap, uint32_t bit) {
    return (bitmap[bit / 8u] & (uint8_t)(1u << (bit % 8u))) != 0;
}

int bitmap_find_free_range(const uint8_t *bitmap, uint32_t bit_count,
                           uint32_t range_length, uint32_t *first_bit) {
    if (!first_bit || range_length == 0 || range_length > bit_count) return 0;
    for (uint32_t start = 0; start + range_length <= bit_count; start++) {
        int free_range = 1;
        for (uint32_t offset = 0; offset < range_length; offset++) {
            if (bitmap_test(bitmap, start + offset)) {
                free_range = 0;
                break;
            }
        }
        if (free_range) {
            *first_bit = start;
            return 1;
        }
    }
    return 0;
}
