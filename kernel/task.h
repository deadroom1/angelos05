#ifndef KERNEL_TASK_H
#define KERNEL_TASK_H

#include "../lib/types.h"

#ifdef __cplusplus
extern "C" {
#endif

#define TASK_MAX         8
#define TASK_NAME_LEN    16
#define TASK_STACK_BYTES 8192

typedef enum {
    TASK_UNUSED = 0,
    TASK_READY,
    TASK_RUNNING,
    TASK_SLEEPING,
    TASK_DEAD
} task_state_t;

typedef struct task {
    uint32_t esp;          /* saved stack pointer while the task is not running */
    uint32_t id;
    char name[TASK_NAME_LEN];
    task_state_t state;
    uint32_t ticks;        /* timer ticks spent running */
    uint32_t switches;     /* times the scheduler brought it in */
    uint32_t wake_tick;    /* deadline for TASK_SLEEPING */
    uint32_t directory;    /* page directory loaded while it runs */
    uint32_t kernel_stack_top; /* TSS esp0 while it runs in ring 3 */
    void (*entry)(void *);
    void *argument;
} task_t;

/* Registers the currently executing boot context as task 0. No task runs
   apart from it until task_start() is called. */
void task_init(void);

/* Lets the timer IRQ preempt. Call once the rest of the kernel is ready. */
void task_start(void);

/* Returns the slot index, or -1 when no slot is free. */
int task_create(const char *name, void (*entry)(void *), void *argument);

/* Gives a task its own page directory. Call before task_start(), otherwise the
   task could be scheduled with the kernel's directory still loaded. */
void task_set_directory(int slot, uint32_t directory);

/* Index of the running task in the task table, or -1 before task_init(). */
int task_slot(void);

/* Ends the calling task. Never returns. */
void task_exit(void);

/* Gives up the CPU voluntarily. */
void task_yield(void);

/* Suspends the caller for a number of timer ticks (100 per second). */
void task_sleep(uint32_t ticks);

/* Called from the timer interrupt. Round-robins over the ready tasks. */
void scheduler_tick(void);

task_t *task_current(void);
int task_slot_count(void);
int task_live_count(void);
const task_t *task_at(int index);
const char *task_state_name(task_state_t state);

#ifdef __cplusplus
}
#endif

#endif
