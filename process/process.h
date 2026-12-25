#ifndef PROCESS_H
#define PROCESS_H

#include "../lib/types.h"

typedef enum {
    PROCESS_NONE = 0,
    PROCESS_RUNNING,
    PROCESS_WAITING,
    PROCESS_TERMINATED
} process_state_t;

typedef struct {
    uint32_t pid;
    process_state_t state;
    uint32_t priority;
    uint32_t ticks;
    uint32_t wakeup_tick;
} process_t;

#define PROCESS_MAX_COUNT 16u

void process_init(void);
process_t *process_current(void);
process_t *process_create(uint32_t pid, uint32_t priority);
void process_set_current(process_t *process);
int process_set_state(process_t *process, process_state_t state);
int process_yield(void);
int process_wait(process_t *process, uint32_t ticks);
int process_terminate(process_t *process);
int process_is_running(const process_t *process);

#endif
