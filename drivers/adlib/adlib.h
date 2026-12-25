#ifndef ADLIB_H
#define ADLIB_H

#include "../../lib/types.h"

/* AdLib / OPL2 (YM3812) driver */
void adlib_init(void);
int  adlib_is_ready(void);
int  adlib_detect(void);

void adlib_reset(void);
void adlib_write(uint8_t reg, uint8_t value);
void adlib_tone_on(uint16_t freq_hz);
void adlib_tone_off(void);
void adlib_beep(uint16_t freq_hz, uint32_t duration_ms);
void adlib_boot_tune(void);
void adlib_error_tune(void);

#endif
