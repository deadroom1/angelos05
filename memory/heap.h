#ifndef HEAP_H
#define HEAP_H

#include "../lib/types.h"

void heap_init(void);
void *heap_alloc(size_t size);
void heap_free(void *ptr);
size_t heap_available(void);

#endif
