#ifndef ARCH_I386_PORTS_H
#define ARCH_I386_PORTS_H

#include "../../lib/types.h"

#ifdef __cplusplus
extern "C" {
#endif

void outb(uint16_t port, uint8_t value);
void outw(uint16_t port, uint16_t value);
void outl(uint16_t port, uint32_t value);
uint8_t inb(uint16_t port);
uint16_t inw(uint16_t port);
uint32_t inl(uint16_t port);

#ifdef __cplusplus
}
#endif

#endif
