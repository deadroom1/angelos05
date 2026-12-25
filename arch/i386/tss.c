#include "tss.h"
#include "gdt.h"
#include "../utils/string.h"

tss_entry_t tss_entry;

void tss_init(void) {
    memset(&tss_entry, 0, sizeof(tss_entry));
    tss_entry.ss0 = KERNEL_DATA_SELECTOR;
    tss_entry.esp0 = 0;
    /* Point the I/O bitmap past the limit so every port access from ring 3
       faults instead of silently succeeding. */
    tss_entry.iomap_base = (uint16_t)sizeof(tss_entry_t);
    tss_flush();
}

void tss_set_stack(uint32_t stack_top) {
    tss_entry.esp0 = stack_top;
}
