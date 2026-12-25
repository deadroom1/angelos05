#ifndef SOUNDDRIVER_H
#define SOUNDDRIVER_H

#include "../../lib/types.h"

void sound_init(void);
int  sound_is_ready(void);
void sound_on(uint32_t frequency);
void sound_off(void);
void sound_beep(uint32_t frequency, uint32_t duration_ms);
void sound_beep_short(void);
void sound_beep_long(void);
void sound_boot_tune(void);
void sound_error_tune(void);

#endif
