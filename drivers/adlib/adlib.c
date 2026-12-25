#include "adlib.h"
#include "../../config/config.h"
#include "../../arch/i386/ports.h"
#include "../../arch/i386/timer.h"

#ifndef METRO_ADLIB_ENABLED
#define METRO_ADLIB_ENABLED 1
#endif

#define ADLIB_INDEX  0x388
#define ADLIB_DATA   0x389

static int adlib_ready = 0;

static void adlib_delay_short(void) {
    /* OPL2 needs ~3.3us after index write, ~23us after data write.
     * Port reads provide a simple delay; use status port reads. */
    for (volatile int i = 0; i < 6; i++) (void)inb(ADLIB_INDEX);
}

static void adlib_delay_long(void) {
    for (volatile int i = 0; i < 35; i++) (void)inb(ADLIB_INDEX);
}

void adlib_write(uint8_t reg, uint8_t value) {
#if METRO_ADLIB_ENABLED
    outb(ADLIB_INDEX, reg);
    adlib_delay_short();
    outb(ADLIB_DATA, value);
    adlib_delay_long();
#else
    (void)reg; (void)value;
#endif
}

static uint8_t adlib_status(void) {
    return inb(ADLIB_INDEX);
}

int adlib_detect(void) {
#if METRO_ADLIB_ENABLED
    /* Standard OPL2 detect sequence */
    adlib_write(0x04, 0x60); /* reset both timers, enable IRQs */
    adlib_write(0x04, 0x80); /* reset timer flags */
    uint8_t s1 = adlib_status();
    adlib_write(0x02, 0xFF); /* timer 1 */
    adlib_write(0x04, 0x21); /* mask t2, start t1 */
    /* small delay */
    for (volatile int i = 0; i < 200; i++) (void)inb(ADLIB_INDEX);
    uint8_t s2 = adlib_status();
    adlib_write(0x04, 0x60);
    adlib_write(0x04, 0x80);
    /* expect: before start no timer flags set from our reset, after start timer0 flag (0xC0/0xE0 patterns vary) */
    return ((s1 & 0xE0) == 0x00) && ((s2 & 0xE0) != 0x00);
#else
    return 0;
#endif
}

void adlib_reset(void) {
#if METRO_ADLIB_ENABLED
    /* Clear all registers */
    for (uint16_t r = 0x01; r <= 0xF5; r++) {
        adlib_write((uint8_t)r, 0x00);
    }
#endif
}

static void adlib_delay_ms(uint32_t ms) {
    if (ms == 0) return;
    uint32_t start = timer_ticks();
    if (start != 0) {
        uint32_t target_ticks = (ms + 9u) / 10u;
        if (target_ticks == 0) target_ticks = 1;
        uint32_t end = start + target_ticks;
        while ((int32_t)(timer_ticks() - end) < 0) {
            __asm__ volatile("sti; hlt");
        }
        return;
    }
    volatile uint32_t count = ms * 5000u;
    while (count--) __asm__ volatile("nop");
}

/* Set up a simple piano-like instrument on channel 0 (modulator+carrier). */
static void adlib_setup_voice(void) {
    /* Modulator: slot 0, Carrier: slot 3 (channel 0) */
    adlib_write(0x20, 0x01); /* mod: mult=1 */
    adlib_write(0x40, 0x10); /* mod: level */
    adlib_write(0x60, 0xF0); /* mod: attack/decay */
    adlib_write(0x80, 0x77); /* mod: sustain/release */
    adlib_write(0xA0, 0x98); /* freq low (placeholder) */

    adlib_write(0x23, 0x01); /* car: mult=1 */
    adlib_write(0x43, 0x00); /* car: volume (0 = loudest) */
    adlib_write(0x63, 0xF0); /* car: attack/decay */
    adlib_write(0x83, 0x77); /* car: sustain/release */
    adlib_write(0xB0, 0x00); /* key off / block */

    /* feedback/connection: both sine, no feedback, additive off */
    adlib_write(0xC0, 0x00);
}

static void adlib_set_freq(uint16_t freq_hz) {
    /* Compute OPL2 f-number/block for a frequency.
     * fnum = freq * 2^(20-block) / 49716 (approx). */
    static const uint16_t note_base[1] = {0};
    (void)note_base;
    uint32_t f = freq_hz;
    if (f < 20) f = 20;
    if (f > 5000) f = 5000;

    uint8_t block = 1;
    uint32_t fnum = 0;
    /* find block */
    while (block < 7 && (f > (uint32_t)(31 << block))) block++;
    /* fnum = f * 288 / 49716 * 2^(20-block-? ) simplified */
    /* Use common formula: fnum = (f << (20 - block)) / 49716 */
    uint32_t shift = 20u - block;
    fnum = (f << shift) / 49716u;
    if (fnum > 1023) fnum = 1023;

    adlib_write(0xA0, (uint8_t)(fnum & 0xFF));
    adlib_write(0xB0, (uint8_t)(((block & 0x07) << 2) | ((fnum >> 8) & 0x03) | 0x20)); /* key on */
}

void adlib_tone_on(uint16_t freq_hz) {
#if METRO_ADLIB_ENABLED
    if (!adlib_ready) return;
    adlib_setup_voice();
    adlib_set_freq(freq_hz);
#endif
}

void adlib_tone_off(void) {
#if METRO_ADLIB_ENABLED
    if (!adlib_ready) return;
    /* key off channel 0, keep block/fnum high bits */
    uint8_t v = 0x00;
    adlib_write(0xB0, v);
#endif
}

void adlib_beep(uint16_t freq_hz, uint32_t duration_ms) {
#if METRO_ADLIB_ENABLED
    if (!adlib_ready) return;
    if (freq_hz < 20 || duration_ms == 0) return;
    adlib_tone_on(freq_hz);
    adlib_delay_ms(duration_ms);
    adlib_tone_off();
#else
    (void)freq_hz; (void)duration_ms;
#endif
}

void adlib_boot_tune(void) {
#if METRO_ADLIB_ENABLED
    if (!adlib_ready) return;
    adlib_beep(440, 80);
    adlib_delay_ms(30);
    adlib_beep(660, 90);
#endif
}

void adlib_error_tune(void) {
#if METRO_ADLIB_ENABLED
    if (!adlib_ready) return;
    adlib_beep(220, 180);
    adlib_delay_ms(40);
    adlib_beep(165, 260);
#endif
}

void adlib_init(void) {
#if METRO_ADLIB_ENABLED
    adlib_ready = adlib_detect();
    if (adlib_ready) {
        adlib_reset();
        adlib_setup_voice();
    }
#else
    adlib_ready = 0;
#endif
}

int adlib_is_ready(void) {
    return adlib_ready;
}
