#include "irq.h"
#include "idt.h"

static void (*irq_handlers[16])(void) = {0};

static void irq_io_wait(void) {
    __asm__ volatile("outb %%al, $0x80" : : "a"(0));
}

static void irq_remap(void) {
    __asm__ volatile("outb %%al, $0x20" : : "a"(0x11));
    irq_io_wait();
    __asm__ volatile("outb %%al, $0xA0" : : "a"(0x11));
    irq_io_wait();
    __asm__ volatile("outb %%al, $0x21" : : "a"(0x20));
    irq_io_wait();
    __asm__ volatile("outb %%al, $0xA1" : : "a"(0x28));
    irq_io_wait();
    __asm__ volatile("outb %%al, $0x21" : : "a"(0x04));
    irq_io_wait();
    __asm__ volatile("outb %%al, $0xA1" : : "a"(0x02));
    irq_io_wait();
    __asm__ volatile("outb %%al, $0x21" : : "a"(0x01));
    irq_io_wait();
    __asm__ volatile("outb %%al, $0xA1" : : "a"(0x01));
    irq_io_wait();
    
    /* ماسک اولیه: فقط تایمر و کیبورد فعال باشند */
    __asm__ volatile("outb %%al, $0x21" : : "a"(0xFC));
    __asm__ volatile("outb %%al, $0xA1" : : "a"(0xFF));
}

/* این تابع را بعداً برای فعال کردن وقفه‌های دیگر (مثل ماوس) صدا بزن */
void irq_unmask(uint8_t irq) {
    uint16_t port;
    uint8_t value;

    if (irq < 8) {
        port = 0x21;
    } else {
        port = 0xA1;
        irq -= 8;
    }
    
    // خواندن مقدار فعلی ماسک و تغییر بیت مربوطه
    __asm__ volatile("inb %1, %0" : "=a"(value) : "Nd"(port));
    value &= ~(1 << irq);
    __asm__ volatile("outb %0, %1" : : "a"(value), "Nd"(port));
}

void irq_dispatch(uint8_t irq) {
    irq_ack(irq);
    if (irq < 16 && irq_handlers[irq]) {
        irq_handlers[irq]();
    }
}

void irq_install_handler(uint8_t irq, void (*handler)(void)) {
    if (irq < 16) {
        irq_handlers[irq] = handler;
    }
}

void irq_ack(uint8_t irq) {
    if (irq >= 8) {
        __asm__ volatile("outb %%al, $0xA0" : : "a"(0x20));
    }
    __asm__ volatile("outb %%al, $0x20" : : "a"(0x20));
}

void irq_enable(void) {
    __asm__ volatile("sti");
}

void irq_init(void) {
    irq_remap();

    extern void irq0(void), irq1(void), irq2(void), irq3(void);
    extern void irq4(void), irq5(void), irq6(void), irq7(void);
    extern void irq8(void), irq9(void), irq10(void), irq11(void);
    extern void irq12(void), irq13(void), irq14(void), irq15(void);

    idt_set_gate(32, (uint32_t)irq0, 0x08, 0x8E);
    idt_set_gate(33, (uint32_t)irq1, 0x08, 0x8E);
    idt_set_gate(34, (uint32_t)irq2, 0x08, 0x8E);
    idt_set_gate(35, (uint32_t)irq3, 0x08, 0x8E);
    idt_set_gate(36, (uint32_t)irq4, 0x08, 0x8E);
    idt_set_gate(37, (uint32_t)irq5, 0x08, 0x8E);
    idt_set_gate(38, (uint32_t)irq6, 0x08, 0x8E);
    idt_set_gate(39, (uint32_t)irq7, 0x08, 0x8E);
    idt_set_gate(40, (uint32_t)irq8, 0x08, 0x8E);
    idt_set_gate(41, (uint32_t)irq9, 0x08, 0x8E);
    idt_set_gate(42, (uint32_t)irq10, 0x08, 0x8E);
    idt_set_gate(43, (uint32_t)irq11, 0x08, 0x8E);
    idt_set_gate(44, (uint32_t)irq12, 0x08, 0x8E);
    idt_set_gate(45, (uint32_t)irq13, 0x08, 0x8E);
    idt_set_gate(46, (uint32_t)irq14, 0x08, 0x8E);
    idt_set_gate(47, (uint32_t)irq15, 0x08, 0x8E);
}