#ifndef ARCH_I386_FPU_H
#define ARCH_I386_FPU_H

#include "../../lib/types.h"

/* ── x87 FPU set-up ───────────────────────────────────────────────
 * Every Pentium has an on-die x87 FPU.  fpu_init() clears CR0.EM/TS
 * so opcodes execute instead of raising #NM, sets CR0.NE for native
 * error handling and resets the unit with FNINIT.  On a CPU without
 * an FPU it does the opposite (EM/TS set) and fpu_present() returns 0. */
void fpu_init(void);
int fpu_present(void);

#endif
