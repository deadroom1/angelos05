#ifndef KERNEL_ELF_H
#define KERNEL_ELF_H

#include "../lib/types.h"

/* Maps an ELF32 executable's PT_LOAD segments into a user page directory.
   Returns the entry point, or 0 when the image is not a loadable i386
   executable that fits the user window. */
uint32_t elf_load(const uint8_t *image, size_t image_size, uint32_t directory);

#endif
