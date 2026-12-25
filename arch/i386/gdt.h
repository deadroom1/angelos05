#ifndef ARCH_I386_GDT_H
#define ARCH_I386_GDT_H

#include "../../lib/types.h"

#define GDT_ENTRY_COUNT 6

/* Selectors, low three bits carry the requested privilege level. */
#define KERNEL_CODE_SELECTOR 0x08
#define KERNEL_DATA_SELECTOR 0x10
#define USER_CODE_SELECTOR   0x1B
#define USER_DATA_SELECTOR   0x23
#define TSS_SELECTOR         0x28

typedef struct {
    uint16_t limit_low;
    uint16_t base_low;
    uint8_t base_middle;
    uint8_t access;
    uint8_t granularity;
    uint8_t base_high;
} __attribute__((packed)) gdt_entry_t;

typedef struct {
    uint16_t limit;
    uint32_t base;
} __attribute__((packed)) gdt_ptr_t;

void gdt_init(void);
void gdt_set_gate(int index, uint32_t base, uint32_t limit, uint8_t access, uint8_t gran);

/* Loads the task register from the TSS selector in the GDT. */
void tss_flush(void);

#endif
