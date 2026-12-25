#ifndef KERNELLOADER_H
#define KERNELLOADER_H

#include "../lib/types.h"

void kl_run(uint32_t magic, void *mboot);

#endif