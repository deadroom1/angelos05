#include "process.h"
#include "scheduler.h"

static process_t process_table[PROCESS_MAX_COUNT];
static uint32_t process_count = 0;
static uint32_t next_pid = 1;

static process_t idle_process = {
    .pid = 0,
    .state = PROCESS_RUNNING,
    .priority = 0,
    .ticks = 0,
    .wakeup_tick = 0
};

static process_t *current_process = &idle_process;

void process_init(void) {
    process_count = 0;
    next_pid = 1;
    current_process = &idle_process;
    idle_process.state = PROCESS_RUNNING;
    idle_process.ticks = 0;
    scheduler_init();
    /* create sample processes for scheduler demonstration */
    process_create(0, 1);
    process_create(0, 2);
}

process_t *process_current(void) {
    return current_process;
}

process_t *process_create(uint32_t pid, uint32_t priority) {
    if (process_count >= PROCESS_MAX_COUNT) {
        return NULL;
    }

    uint32_t assigned_pid = pid == 0 ? next_pid++ : pid;
    process_t *slot = &process_table[process_count++];
    slot->pid = assigned_pid;
    slot->state = PROCESS_WAITING;
    slot->priority = priority;
    slot->ticks = 0;
    slot->wakeup_tick = 0;
    scheduler_add_process(slot);
    return slot;
}

int process_set_state(process_t *process, process_state_t state) {
    if (process == NULL) {
        return 0;
    }

    process->state = state;
    return 1;
}

int process_yield(void) {
    if (current_process == NULL) {
        current_process = &idle_process;
    }

    current_process->ticks++;
    if (current_process != &idle_process) {
        current_process->state = PROCESS_RUNNING;
    }
    return 1;
}

int process_wait(process_t *process, uint32_t ticks) {
    if (process == NULL) {
        return 0;
    }

    process->state = PROCESS_WAITING;
    process->wakeup_tick = ticks;
    return 1;
}

int process_terminate(process_t *process) {
    if (process == NULL) {
        return 0;
    }

    process->state = PROCESS_TERMINATED;
    return 1;
}

int process_is_running(const process_t *process) {
    return process != NULL && process->state == PROCESS_RUNNING;
}

void process_set_current(process_t *process) {
    if (process == NULL) {
        current_process = &idle_process;
        idle_process.state = PROCESS_RUNNING;
        return;
    }

    if (current_process && current_process != &idle_process) {
        if (current_process->state == PROCESS_RUNNING) {
            current_process->state = PROCESS_WAITING;
        }
    }

    current_process = process;
    current_process->state = PROCESS_RUNNING;
}
