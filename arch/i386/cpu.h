#ifndef ARCH_I386_CPU_H
#define ARCH_I386_CPU_H

#include "../../lib/types.h"

void cpu_init(void);
void cpu_halt(void);

/* ── CPUID detection layer ───────────────────────────────────────
 * The Pentium (P5) was the first Intel CPU with the CPUID instruction,
 * so everything below works on Pentium and newer and reports "nothing
 * present" on a 486 or older.  Call cpu_detect() once, early in boot,
 * before any of the accessors. */
void cpu_detect(void);

int cpu_has_cpuid(void);           /* CPUID instruction exists           */
int cpu_vendor_supported(void);    /* GenuineIntel or AuthenticAMD       */
int cpu_has_fpu(void);             /* CPUID.1:EDX bit 0 - on-die x87     */
int cpu_has_tsc(void);             /* CPUID.1:EDX bit 4 - RDTSC          */

uint8_t cpu_family(void);          /* display family (15+ extended)      */
uint8_t cpu_model(void);
uint32_t cpu_feature_edx(void);    /* raw CPUID.1:EDX feature word       */

const char *cpu_vendor(void);      /* 12-char vendor string, "" if none  */
const char *cpu_brand(void);       /* brand string, "" if not provided   */

#endif
