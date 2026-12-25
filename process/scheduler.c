#include "scheduler.h"
#include "../utils/string.h"
#include "process.h"

#define SCHEDULER_MAX_QUEUE 16u
#define SCHEDULER_QUANTUM 4u

typedef struct {
    process_t *queue[SCHEDULER_MAX_QUEUE];
    uint32_t size;
    uint32_t current_index;
    uint32_t quantum;
} scheduler_state_t;

static scheduler_state_t g_scheduler;

void scheduler_init(void) {
    memset(&g_scheduler, 0, sizeof(g_scheduler));
    g_scheduler.quantum = SCHEDULER_QUANTUM;
}

process_t *scheduler_next(void) {
    uint32_t start_index;

    if (g_scheduler.size == 0) {
        return NULL;
    }

    start_index = g_scheduler.current_index;
    for (uint32_t i = 0; i < g_scheduler.size; i++) {
        uint32_t index = (start_index + i) % g_scheduler.size;
        process_t *candidate = g_scheduler.queue[index];
        if (candidate != NULL && candidate->state != PROCESS_TERMINATED) {
            g_scheduler.current_index = (index + 1) % g_scheduler.size;
            return candidate;
        }
    }

    return NULL;
}

int scheduler_tick(void) {
    process_t *next = scheduler_next();
    if (next == NULL) {
        return 0;
    }

    next->ticks += 1;
    if (next->state == PROCESS_WAITING) {
        next->state = PROCESS_RUNNING;
    }

    /* make this the current running process */
    process_set_current(next);

    if (next->ticks >= g_scheduler.quantum) {
        next->ticks = 0;
    }

    return 1;
}

int scheduler_add_process(process_t *process) {
    if (!process || g_scheduler.size >= SCHEDULER_MAX_QUEUE) {
        return 0;
    }

    g_scheduler.queue[g_scheduler.size++] = process;
    return 1;
}
