#ifndef SCHEDULER_H
#define SCHEDULER_H

#include "process.h"

void scheduler_init(void);
process_t *scheduler_next(void);
int scheduler_tick(void);
int scheduler_add_process(process_t *process);

#endif
