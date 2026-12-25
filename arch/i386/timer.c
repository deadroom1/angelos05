#include "timer.h"
#include "ports.h"
#include "../../interrupts/irq.h"
#include "../../kernel/task.h"

#define PIT_CHANNEL_0 0x40
#define PIT_COMMAND 0x43
#define PIT_FREQUENCY 1193182u
#define TIMER_HZ 100u

static volatile uint32_t ticks = 0;

static void timer_irq_handler(void) {
    ticks++;
    /* Preemption point: may switch stacks, returning here only when this task
       is scheduled again. */
    scheduler_tick();
}

void timer_init(void) {
    uint16_t divisor = (uint16_t)(PIT_FREQUENCY / TIMER_HZ);
    outb(PIT_COMMAND, 0x36);
    outb(PIT_CHANNEL_0, (uint8_t)(divisor & 0xFF));
    outb(PIT_CHANNEL_0, (uint8_t)(divisor >> 8));
    irq_install_handler(0, timer_irq_handler);
}

uint32_t timer_ticks(void) {
    return ticks;
}

void timer_sleep(uint32_t milliseconds) {
    uint32_t wait_ticks = (milliseconds * TIMER_HZ + 999u) / 1000u;
    uint32_t deadline = ticks + wait_ticks;
    while ((int32_t)(ticks - deadline) < 0) {
        __asm__ volatile("hlt");
    }
}