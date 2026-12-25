 #include "../lib/bitmap.h"

int main(void) {
    unsigned char bitmap[2] = {0};
    unsigned int first = 0;

    bitmap_clear(bitmap, 16);
    if (!bitmap_find_free_range(bitmap, 16, 4, &first) || first != 0) return 1;

    bitmap_set(bitmap, 0);
    bitmap_set(bitmap, 1);
    if (!bitmap_test(bitmap, 0) || !bitmap_test(bitmap, 1)) return 1;
    bitmap_reset(bitmap, 1);
    if (bitmap_test(bitmap, 1)) return 1;

    if (!bitmap_find_free_range(bitmap, 16, 3, &first) || first != 1) return 1;
    bitmap_set(bitmap, 1);
    bitmap_set(bitmap, 2);
    bitmap_set(bitmap, 3);
    if (!bitmap_find_free_range(bitmap, 16, 3, &first) || first != 4) return 1;

    return 0;
}
