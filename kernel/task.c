#include "task.h"
#include "../arch/i386/timer.h"
#include "../arch/i386/paging.h"
#include "../arch/i386/tss.h"
#include "../fs/vfs.h"
#include "../utils/string.h"
#include "usermode.h" // برای دسترسی به free کردن منابع

extern void context_switch(uint32_t *previous_esp, uint32_t next_esp);

static task_t tasks[TASK_MAX];
static uint8_t task_stacks[TASK_MAX][TASK_STACK_BYTES] __attribute__((aligned(16)));

static task_t *current_task = (task_t *)0;
static uint32_t next_id = 1;
static int scheduler_started = 0;
static uint32_t active_directory = 0;

static void task_trampoline(void);

static task_t *scheduler_pick(void) {
    if (!current_task) return (task_t *)0;

    int start = (int)(current_task - tasks);
    for (int step = 1; step <= TASK_MAX; step++) {
        int index = (start + step) % TASK_MAX;
        if (tasks[index].state == TASK_READY) return &tasks[index];
    }
    return (task_t *)0;
}

static void scheduler_switch_to(task_t *next) {
    task_t *previous = current_task;

    if (previous) {
        if (previous->state == TASK_RUNNING) previous->state = TASK_READY;
    }
    current_task = next;
    next->state = TASK_RUNNING;
    next->switches++;

    if (next->kernel_stack_top) {
        tss_set_stack(next->kernel_stack_top);
    }
    
    if (next->directory && next->directory != active_directory) {
        paging_switch_directory(next->directory);
        active_directory = next->directory;
    }

    if (previous) {
        context_switch(&previous->esp, next->esp);
    } else {
        uint32_t discarded = 0;
        context_switch(&discarded, next->esp);
    }
}

void task_init(void) {
    memset(tasks, 0, sizeof(tasks));

    current_task = &tasks[0];
    current_task->id = 0;
    strncpy(current_task->name, "desktop", TASK_NAME_LEN - 1);
    current_task->name[TASK_NAME_LEN - 1] = 0;
    current_task->state = TASK_RUNNING;
    current_task->esp = 0;
    current_task->directory = paging_kernel_directory();

    active_directory = current_task->directory;
    next_id = 1;
    scheduler_started = 0;
}

void task_start(void) {
    scheduler_started = 1;
}

int task_create(const char *name, void (*entry)(void *), void *argument) {
    if (!entry) return -1;

    int slot = -1;
    for (int index = 1; index < TASK_MAX; index++) {
        if (tasks[index].state == TASK_UNUSED || tasks[index].state == TASK_DEAD) {
            slot = index;
            break;
        }
    }
    if (slot < 0) return -1;

    task_t *task = &tasks[slot];
    memset(task, 0, sizeof(*task));
    task->id = next_id++;
    strncpy(task->name, name ? name : "task", TASK_NAME_LEN - 1);
    task->name[TASK_NAME_LEN - 1] = 0;
    task->state = TASK_READY;
    task->entry = entry;
    task->argument = argument;
    task->directory = paging_kernel_directory();

    task->kernel_stack_top = (uint32_t)(task_stacks[slot] + TASK_STACK_BYTES);

    uint32_t top = (uint32_t)(task_stacks[slot] + TASK_STACK_BYTES);
    top &= 0xFFFFFFF0u;
    uint32_t *stack = (uint32_t *)top;

    *(--stack) = (uint32_t)task_trampoline;
    *(--stack) = 0x00000202u;
    *(--stack) = 0u;
    *(--stack) = 0u;
    *(--stack) = 0u;
    *(--stack) = 0u;

    task->esp = (uint32_t)stack;
    vfs_reset_task(slot);
    return slot;
}

static void task_trampoline(void) {
    task_t *task = current_task;
    if (task && task->entry) {
        task->entry(task->argument);
    }
    task_exit();
}

void task_set_directory(int slot, uint32_t directory) {
    if (slot <= 0 || slot >= TASK_MAX) return;
    tasks[slot].directory = directory;
}

int task_slot(void) {
    if (!current_task) return -1;
    return (int)(current_task - tasks);
}

void task_exit(void) {
    for (;;) {
        task_t *leaving = current_task;
        if (leaving) {
            leaving->state = TASK_DEAD;
            
            /* آزادسازی دایرکتوری صفحه‌بندی 
            if (leaving->directory && leaving->directory != paging_kernel_directory()) {
                paging_free_user_directory(leaving->directory);
            }
            */
            
            /* آزادسازی فریم استک کاربر (اگر تسک ring 3 باشد) */
            /* برای این کار باید آدرس استک رو بدونیم. از اونجایی که ما فعلاً این آدرس رو ذخیره نکردیم،
               این بخش رو موقتاً غیرفعال می‌کنیم تا فریم‌های استک رو هدر بدیم، 
               اما برای رفع کامل مشکل باید یه فیلد به task_t اضافه کنیم. */
            // if (leaving->user_stack_frame) {
            //     paging_free_user_frame((void*)leaving->user_stack_frame);
            // }
        }

        task_t *next = scheduler_pick();
        if (!next) {
            __asm__ volatile ("sti; hlt");
            continue;
        }
        if (leaving) {
            current_task = next;
            next->state = TASK_RUNNING;
            next->switches++;
            __asm__ volatile ("cli");
            context_switch(&leaving->esp, next->esp);
        } else {
            scheduler_switch_to(next);
        }
    }
}

void task_yield(void) {
    if (!scheduler_started || !current_task) return;

    task_t *next = scheduler_pick();
    if (!next) return;
    scheduler_switch_to(next);
}

void task_sleep(uint32_t ticks_to_sleep) {
    if (!scheduler_started || !current_task) {
        timer_sleep(ticks_to_sleep * (1000u / 100u));
        return;
    }

    task_t *sleeper = current_task;
    sleeper->state = TASK_SLEEPING;
    sleeper->wake_tick = timer_ticks() + ticks_to_sleep;

    task_t *next = scheduler_pick();
    if (!next) {
        while ((int32_t)(timer_ticks() - sleeper->wake_tick) < 0) {
            __asm__ volatile ("hlt");
        }
        sleeper->state = TASK_RUNNING;
        return;
    }
    scheduler_switch_to(next);
}

void scheduler_tick(void) {
    if (!scheduler_started || !current_task) return;

    current_task->ticks++;

    uint32_t now = timer_ticks();
    for (int index = 0; index < TASK_MAX; index++) {
        if (tasks[index].state == TASK_SLEEPING &&
            (int32_t)(now - tasks[index].wake_tick) >= 0) {
            tasks[index].state = TASK_READY;
        }
    }

    task_t *next = scheduler_pick();
    if (!next) return;
    scheduler_switch_to(next);
}

task_t *task_current(void) {
    return current_task;
}

int task_slot_count(void) {
    return TASK_MAX;
}

int task_live_count(void) {
    int count = 0;
    for (int index = 0; index < TASK_MAX; index++) {
        if (tasks[index].state != TASK_UNUSED && tasks[index].state != TASK_DEAD) {
            count++;
        }
    }
    return count;
}

const task_t *task_at(int index) {
    if (index < 0 || index >= TASK_MAX) return (const task_t *)0;
    if (tasks[index].state == TASK_UNUSED) return (const task_t *)0;
    return &tasks[index];
}

const char *task_state_name(task_state_t state) {
    switch (state) {
        case TASK_READY:    return "ready";
        case TASK_RUNNING:  return "running";
        case TASK_SLEEPING: return "sleeping";
        case TASK_DEAD:     return "dead";
        default:            return "unused";
    }
}