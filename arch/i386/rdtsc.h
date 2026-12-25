#ifndef ARCH_I386_RDTSC_H
#define ARCH_I386_RDTSC_H

#include "../../lib/types.h"

/* ── Time stamp counter (RDTSC) ────────────────────────────────────
 * RDTSC appeared on the Pentium, so this is available everywhere the
 * kernel boots.  rdtsc_init() calibrates the counter against the PIT
 * (about 10 ms of busy polling, no interrupts needed) and must run
 * before rdtsc_hz() returns a usable frequency. */
void rdtsc_init(void);

uint64_t rdtsc_read(void);   /* raw cycle counter, 0 if unsupported */
uint64_t rdtsc_hz(void);     /* calibrated frequency, 0 if unknown  */
int rdtsc_available(void);   /* 1 after a successful calibration    */

#endif
