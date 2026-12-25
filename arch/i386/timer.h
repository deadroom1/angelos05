#ifndef TIMER_H
#define TIMER_H

#include "../../lib/types.h"

#ifdef __cplusplus
extern "C" {
#endif

void timer_init(void);
uint32_t timer_ticks(void);
void timer_sleep(uint32_t milliseconds);

#ifdef __cplusplus
}
#endif

#endif