#ifndef IRQ_H
#define IRQ_H

#include "../lib/types.h"

void irq_init(void);
void irq_install_handler(uint8_t irq, void (*handler)(void));
void irq_unmask(uint8_t irq);
void irq_ack(uint8_t irq);
void irq_enable(void);
void irq_dispatch(uint8_t irq);

#endif