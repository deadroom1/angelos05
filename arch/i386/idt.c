
#include "idt.h"
#include "../../errors/bsod.h"
#include "../../drivers/serial.h"
#include "../../kernel/task.h"
#include "../../interrupts/irq.h"

extern void syscall_entry(void);

extern void isr0(void);
extern void isr1(void);
extern void isr2(void);
extern void isr3(void);
extern void isr4(void);
extern void isr5(void);
extern void isr6(void);
extern void isr7(void);
extern void isr8(void);
extern void isr9(void);
extern void isr10(void);
extern void isr11(void);
extern void isr12(void);
extern void isr13(void);
extern void isr14(void);
extern void isr15(void);
extern void isr16(void);
extern void isr17(void);
extern void isr18(void);
extern void isr19(void);
extern void isr20(void);
extern void isr21(void);
extern void isr22(void);
extern void isr23(void);
extern void isr24(void);
extern void isr25(void);
extern void isr26(void);
extern void isr27(void);
extern void isr28(void);
extern void isr29(void);
extern void isr30(void);
extern void isr31(void);

static idt_entry_t idt[256];
static idt_ptr_t idt_ptr;

static void (*isr_handlers[32])(void) = {0};

static void default_isr_handler(void) {
    for (;;) {
        __asm__ volatile ("hlt");
    }
}

static const char *exception_name(uint32_t vector) {
    switch (vector) {
        case 0: return "Divide error";
        case 6: return "Invalid opcode";
        case 8: return "Double fault";
        case 13: return "General protection fault";
        case 14: return "Page fault";
        default: return "Unhandled CPU exception";
    }
}

void idt_dispatch_c(registers_t *regs) {
    uint32_t vector = regs->int_no;
    
    if (vector < 32) {
        if (isr_handlers[vector]) {
            isr_handlers[vector]();
            return;
        }

        /* اگر خطا از سمت برنامه کاربر (Ring 3) بود، تسک را بکش و سیستم را نکش */
        if ((regs->cs & 3u) == 3u) {
            uint32_t cr2 = 0;
            if (vector == 14) {
                __asm__ volatile ("mov %%cr2, %0" : "=r"(cr2));
            }
            serial_puts("[user] fault: ");
            serial_puts(exception_name(vector));
            serial_puts(" eip=");
            serial_puthex(regs->eip);
            serial_puts(" cr2=");
            serial_puthex(cr2);
            serial_puts(" -> task killed\n");
            task_exit();
            return;
        }

        uint32_t cr2 = 0;
        if (vector == 14) {
            __asm__ volatile ("mov %%cr2, %0" : "=r"(cr2));
        }
        bsod_fatal_context(BSOD_KERNEL, exception_name(vector),
                           regs->err_code, regs->eip, regs->cs, regs->eflags, cr2);
    } else if (vector >= 32 && vector < 48) {
        irq_dispatch((uint8_t)(vector - 32));
    } else {
        default_isr_handler();
    }
}

void idt_set_gate(uint8_t index, uint32_t base, uint16_t selector, uint8_t flags) {
    idt[index].offset_low = base & 0xFFFF;
    idt[index].selector = selector;
    idt[index].zero = 0;
    idt[index].type_attr = flags;
    idt[index].offset_high = (base >> 16) & 0xFFFF;
}

void idt_install_handler(uint8_t index, void (*handler)(void)) {
    if (index < 32) {
        isr_handlers[index] = handler;
    }
}

void idt_init(void) {
    idt_ptr.limit = sizeof(idt) - 1;
    idt_ptr.base = (uint32_t)&idt;

    for (int i = 0; i < 256; i++) {
        idt_set_gate((uint8_t)i, (uint32_t)default_isr_handler, 0x08, 0x8E);
    }

    idt_set_gate(0, (uint32_t)isr0, 0x08, 0x8E);
    idt_set_gate(1, (uint32_t)isr1, 0x08, 0x8E);
    idt_set_gate(2, (uint32_t)isr2, 0x08, 0x8E);
    idt_set_gate(3, (uint32_t)isr3, 0x08, 0x8E);
    idt_set_gate(4, (uint32_t)isr4, 0x08, 0x8E);
    idt_set_gate(5, (uint32_t)isr5, 0x08, 0x8E);
    idt_set_gate(6, (uint32_t)isr6, 0x08, 0x8E);
    idt_set_gate(7, (uint32_t)isr7, 0x08, 0x8E);
    idt_set_gate(8, (uint32_t)isr8, 0x08, 0x8E);
    idt_set_gate(9, (uint32_t)isr9, 0x08, 0x8E);
    idt_set_gate(10, (uint32_t)isr10, 0x08, 0x8E);
    idt_set_gate(11, (uint32_t)isr11, 0x08, 0x8E);
    idt_set_gate(12, (uint32_t)isr12, 0x08, 0x8E);
    idt_set_gate(13, (uint32_t)isr13, 0x08, 0x8E);
    idt_set_gate(14, (uint32_t)isr14, 0x08, 0x8E);
    idt_set_gate(15, (uint32_t)isr15, 0x08, 0x8E);
    idt_set_gate(16, (uint32_t)isr16, 0x08, 0x8E);
    idt_set_gate(17, (uint32_t)isr17, 0x08, 0x8E);
    idt_set_gate(18, (uint32_t)isr18, 0x08, 0x8E);
    idt_set_gate(19, (uint32_t)isr19, 0x08, 0x8E);
    idt_set_gate(20, (uint32_t)isr20, 0x08, 0x8E);
    idt_set_gate(21, (uint32_t)isr21, 0x08, 0x8E);
    idt_set_gate(22, (uint32_t)isr22, 0x08, 0x8E);
    idt_set_gate(23, (uint32_t)isr23, 0x08, 0x8E);
    idt_set_gate(24, (uint32_t)isr24, 0x08, 0x8E);
    idt_set_gate(25, (uint32_t)isr25, 0x08, 0x8E);
    idt_set_gate(26, (uint32_t)isr26, 0x08, 0x8E);
    idt_set_gate(27, (uint32_t)isr27, 0x08, 0x8E);
    idt_set_gate(28, (uint32_t)isr28, 0x08, 0x8E);
    idt_set_gate(29, (uint32_t)isr29, 0x08, 0x8E);
    idt_set_gate(30, (uint32_t)isr30, 0x08, 0x8E);
    idt_set_gate(31, (uint32_t)isr31, 0x08, 0x8E);
    idt_set_gate(0x80, (uint32_t)syscall_entry, 0x08, 0xEE);

    __asm__ volatile ("lidt (%0)" : : "r"(&idt_ptr));
}