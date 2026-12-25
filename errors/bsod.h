#ifndef BSOD_H
#define BSOD_H

#include "../lib/types.h"

typedef enum {
    BSOD_BOOT = 1,
    BSOD_CPU = 2,
    BSOD_MEMORY = 3,
    BSOD_FILESYSTEM = 4,
    BSOD_KERNEL = 5
} bsod_error_type_t;

void bsod_fatal(bsod_error_type_t type, const char *message);
void bsod_fatal_code(bsod_error_type_t type, const char *message, uint32_t code);
void bsod_fatal_context(bsod_error_type_t type, const char *message,
                        uint32_t code, uint32_t eip, uint32_t cs,
                        uint32_t eflags, uint32_t cr2);

#endif
