#include "heap.h"
#include "mm.h"

void heap_init(void) {
    mm_init();
}

void *heap_alloc(size_t size) {
    return mm_alloc(size);
}

void heap_free(void *ptr) {
    mm_free(ptr);
}

size_t heap_available(void) {
    return mm_available();
}
