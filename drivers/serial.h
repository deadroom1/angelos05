#ifndef SERIAL_H
#define SERIAL_H

#include "types.h"

#ifdef __cplusplus
extern "C" {
#endif

void serial_init(void);
void serial_putchar(char c);
void serial_puts(const char *s);
void serial_puthex(uint32_t value);
void serial_putdec(uint32_t value);

#ifdef __cplusplus
}
#endif

#endif
