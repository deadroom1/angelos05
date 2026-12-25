#ifndef VBE_H
#define VBE_H

#include "../lib/types.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Try to set a VBE mode using BIOS int 10h (real-mode thunk).
 * Returns 1 on success and fills out_phys/out_pitch. */
int vbe_hw_set_mode(uint16_t width, uint16_t height, uint16_t bpp,
                    uint32_t *out_phys, uint32_t *out_pitch);

#ifdef __cplusplus
}
#endif

#endif
