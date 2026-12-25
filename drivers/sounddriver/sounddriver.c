#include "sounddriver.h"
#include "../../config/config.h"
#include "../../arch/i386/ports.h"
#include "../../arch/i386/timer.h"

#ifndef METRO_SPEAKER_ENABLED
#define METRO_SPEAKER_ENABLED 1
#endif

static int sound_ready = 0;

static void sound_delay_ms(uint32_t ms) {
#if METRO_SPEAKER_ENABLED
    if (ms == 0) return;
    /* Prefer PIT ticks when timer is running; fallback to busy loop. */
    uint32_t start = timer_ticks();
    if (start != 0 || ms == 0) {
        /* wait for at least 1 tick worth if ms small */
        uint32_t target_ticks = (ms + 9u) / 10u; /* 100Hz PIT -> 10ms per tick */
        if (target_ticks == 0) target_ticks = 1;
        uint32_t end = start + target_ticks;
        while ((int32_t)(timer_ticks() - end) < 0) {
            __asm__ volatile("sti; hlt");
        }
        return;
    }
    /* fallback busy delay */
    volatile uint32_t count = ms * 5000u;
    while (count--) {
        __asm__ volatile ("nop");
    }
#else
    (void)ms;
#endif
}

void sound_init(void) {
    sound_ready = 1;
#if METRO_SPEAKER_ENABLED
    sound_off();
#endif
}

int sound_is_ready(void) {
    return sound_ready;
}

void sound_on(uint32_t frequency) {
#if METRO_SPEAKER_ENABLED
    uint32_t divisor;

    if (!sound_ready || frequency < 20) return;
    if (frequency > 20000) frequency = 20000;

    divisor = 1193180u / frequency;
    if (divisor == 0) divisor = 1;

    outb(0x43, 0xB6);
    outb(0x42, (uint8_t)(divisor & 0xFF));
    outb(0x42, (uint8_t)((divisor >> 8) & 0xFF));

    uint8_t tmp = inb(0x61);
    if ((tmp & 0x03) != 0x03) {
        outb(0x61, (uint8_t)(tmp | 0x03));
    }
#else
    (void)frequency;
#endif
}

void sound_off(void) {
#if METRO_SPEAKER_ENABLED
    uint8_t tmp = inb(0x61) & 0xFC;
    outb(0x61, tmp);
#endif
}

void sound_beep(uint32_t frequency, uint32_t duration_ms) {
#if METRO_SPEAKER_ENABLED
    if (!sound_ready) sound_init();
    if (frequency < 20 || duration_ms == 0) return;
    sound_on(frequency);
    sound_delay_ms(duration_ms);
    sound_off();
#else
    (void)frequency;
    (void)duration_ms;
#endif
}

void sound_beep_short(void) {
#if METRO_SPEAKER_ENABLED
    sound_beep(1200, 80);
#endif
}

void sound_beep_long(void) {
#if METRO_SPEAKER_ENABLED
    sound_beep(500, 350);
#endif
}

void sound_boot_tune(void) {
#if METRO_SPEAKER_ENABLED
    if (!sound_ready) sound_init();
    sound_beep(880, 70);
    sound_delay_ms(30);
    sound_beep(1200, 90);
#endif
}

void sound_error_tune(void) {
#if METRO_SPEAKER_ENABLED
    if (!sound_ready) sound_init();
    sound_beep(300, 180);
    sound_delay_ms(40);
    sound_beep(200, 260);
#endif
}
