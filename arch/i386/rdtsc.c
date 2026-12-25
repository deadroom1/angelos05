#include "rdtsc.h"
#include "cpu.h"
#include "ports.h"

#define PIT_CHANNEL_2 0x42
#define PIT_COMMAND   0x43
#define PIT_FREQUENCY 1193182u

/* One-shot window used for calibration: 11931 PIT counts ~= 10 ms. */
#define RDTSC_CAL_DIVISOR 11931u

static int tsc_present = 0;
static uint64_t tsc_hz = 0;

static uint64_t read_counter(void) {
    uint32_t low, high;
    __asm__ volatile ("rdtsc" : "=a"(low), "=d"(high));
    return ((uint64_t)high << 32) | low;
}

void rdtsc_init(void) {
    tsc_present = cpu_has_tsc();
    tsc_hz = 0;
    if (!tsc_present) return;

    /* Channel 2 only counts while the speaker gate (port 0x61 bit 0) is
       open; keep whatever the BIOS left there and restore it afterwards. */
    uint8_t gate = inb(0x61);
    outb(0x61, (uint8_t)(gate | 0x01));

    /* Program PIT channel 2 as a true one-shot (command 0xB0 = channel 2,
       lo/hi access, mode 0).  Mode 0 counts down to zero and STOPS there,
       so the zero is stable and can be polled.  Mode 2 (0xB4) would reload
       and keep counting, making the zero window one PIT tick wide - the
       poll would miss it and boot would hang.  No interrupt is needed and
       channel 0 (the system tick) is left untouched. */
    outb(PIT_COMMAND, 0xB0);
    outb(PIT_CHANNEL_2, (uint8_t)(RDTSC_CAL_DIVISOR & 0xFF));
    outb(PIT_CHANNEL_2, (uint8_t)(RDTSC_CAL_DIVISOR >> 8));

    uint64_t start = read_counter();
    int done = 0;
    uint32_t spins = 0;
    for (;;) {
        /* Latch command for channel 2 goes to the COMMAND port (0x43),
           never to the data port: writing 0x00 to 0x42 would load a new
           count instead and the loop would exit immediately. */
        outb(PIT_COMMAND, 0x80);
        uint16_t count = (uint16_t)(inb(PIT_CHANNEL_2) |
                                    (inb(PIT_CHANNEL_2) << 8));
        if (count == 0) { done = 1; break; }   /* terminal count reached */
        /* Never let a broken PIT wedge the boot: give up after ~400k polls
           (well over the few thousand a 75 MHz Pentium needs for 10 ms). */
        if (++spins > 400000u) break;
    }
    uint64_t elapsed = read_counter() - start;

    outb(0x61, gate);

    /* elapsed cycles span divisor / PIT_FREQUENCY seconds. */
    tsc_hz = done ? elapsed * (uint64_t)PIT_FREQUENCY / RDTSC_CAL_DIVISOR : 0;
}

uint64_t rdtsc_read(void) {
    return tsc_present ? read_counter() : 0;
}

uint64_t rdtsc_hz(void) {
    return tsc_hz;
}

int rdtsc_available(void) {
    return tsc_present && tsc_hz != 0;
}
