#include "gdt.h"
#include "tss.h"

static gdt_entry_t gdt[GDT_ENTRY_COUNT];
gdt_ptr_t gdt_ptr;

extern void gdt_flush(uint32_t);
extern tss_entry_t tss_entry;

void gdt_set_gate(int index, uint32_t base, uint32_t limit, uint8_t access, uint8_t gran) {
    gdt[index].base_low = base & 0xFFFF;
    gdt[index].base_middle = (base >> 16) & 0xFF;
    gdt[index].base_high = (base >> 24) & 0xFF;

    gdt[index].limit_low = limit & 0xFFFF;
    gdt[index].granularity = (limit >> 16) & 0x0F;
    gdt[index].granularity |= gran & 0xF0;
    gdt[index].access = access;
}

void gdt_init(void) {
    gdt_ptr.limit = (uint16_t)((sizeof(gdt_entry_t) * GDT_ENTRY_COUNT) - 1);
    gdt_ptr.base = (uint32_t)&gdt;

    gdt_set_gate(0, 0, 0, 0, 0);
    gdt_set_gate(1, 0, 0xFFFFFFFF, 0x9A, 0xCF);   /* kernel code, ring 0 */
    gdt_set_gate(2, 0, 0xFFFFFFFF, 0x92, 0xCF);   /* kernel data, ring 0 */
    gdt_set_gate(3, 0, 0xFFFFFFFF, 0xFA, 0xCF);   /* user code, ring 3 */
    gdt_set_gate(4, 0, 0xFFFFFFFF, 0xF2, 0xCF);   /* user data, ring 3 */
    gdt_set_gate(5, (uint32_t)&tss_entry,
                 (uint32_t)(sizeof(tss_entry_t) - 1), 0x89, 0x00);  /* 32-bit TSS */

    gdt_flush((uint32_t)&gdt_ptr);
}
