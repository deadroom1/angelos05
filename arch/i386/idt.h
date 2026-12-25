#ifndef ARCH_I386_IDT_H
#define ARCH_I386_IDT_H

#include "../../lib/types.h"

typedef struct {
    uint16_t offset_low;
    uint16_t selector;
    uint8_t zero;
    uint8_t type_attr;
    uint16_t offset_high;
} __attribute__((packed)) idt_entry_t;

typedef struct {
    uint16_t limit;
    uint32_t base;
} __attribute__((packed)) idt_ptr_t;

/* ساختار استک برای خواندن مقادیر پوش‌شده در اسمبلی */
typedef struct {
    uint32_t edi, esi, ebp, esp_dummy, ebx, edx, ecx, eax; // pusha
    uint32_t ds;                                           // push eax (data segment)
    uint32_t int_no;                                       // push byte %1 (vector)
    uint32_t err_code;                                     // push byte 0 (error code)
    uint32_t eip, cs, eflags;                              // pushed by CPU
} registers_t;

void idt_init(void);
void idt_set_gate(uint8_t index, uint32_t base, uint16_t selector, uint8_t flags);
void idt_install_handler(uint8_t index, void (*handler)(void));
void idt_dispatch_c(registers_t *regs);

#endif