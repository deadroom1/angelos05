#include "usermode.h"
#include "task.h"
#include "elf.h"
#include "../arch/i386/gdt.h"
#include "../arch/i386/paging.h"
#include "../drivers/serial.h"
#include "../fs/inode.h"
#include "../utils/string.h"

#define USER_PAGE_BYTES  4096u
#define EXEC_MAX_IMAGE   49152u   /* programs live on a 64 KiB volume */
#define EXEC_MAX_ARGS    4

/* What a freshly spawned task needs to know when it first runs. */
typedef struct {
    uint32_t directory;
    uint32_t entry;
    uint32_t stack_pointer;
} spawn_request_t;

static uint8_t exec_image[EXEC_MAX_IMAGE];
static spawn_request_t spawn_requests[TASK_MAX];
static int spawn_cursor = 0;
static int exit_codes[TASK_MAX];

/* Drops to ring 3. Never returns. */
static void enter_user_mode(uint32_t entry, uint32_t stack_top) {
    __asm__ volatile (
        "cli\n\t"
        "mov %0, %%ax\n\t"
        "mov %%ax, %%ds\n\t"
        "mov %%ax, %%es\n\t"
        "mov %%ax, %%fs\n\t"
        "mov %%ax, %%gs\n\t"
        "push %0\n\t"                 /* user ss */
        "push %1\n\t"                 /* user esp */
        "pushfl\n\t"
        "orl $0x200, (%%esp)\n\t"     /* let the timer preempt the user task */
        "push %2\n\t"                 /* user cs */
        "push %3\n\t"                 /* entry point */
        "iret\n\t"
        :
        : "i"(USER_DATA_SELECTOR), "r"(stack_top),
          "i"(USER_CODE_SELECTOR), "r"(entry)
        : "memory", "eax");
    __builtin_unreachable();
}

static void user_task_entry(void *argument) {
    spawn_request_t *request = (spawn_request_t *)argument;

    paging_switch_directory(request->directory);
    enter_user_mode(request->entry, request->stack_pointer);
}

static uint32_t build_user_stack(uint8_t *frame, int argc, char **argv) {
    const uint32_t base = PAGING_USER_STACK - USER_PAGE_BYTES;
    uint32_t cursor = USER_PAGE_BYTES;
    uint32_t offsets[EXEC_MAX_ARGS];

    for (int index = argc - 1; index >= 0; index--) {
        size_t length = strlen(argv[index]) + 1;
        cursor -= (uint32_t)length;
        memcpy(frame + cursor, argv[index], length);
        offsets[index] = cursor;
    }

    cursor &= ~3u;

    cursor -= 4;
    *(uint32_t *)(frame + cursor) = 0;
    for (int index = argc - 1; index >= 0; index--) {
        cursor -= 4;
        *(uint32_t *)(frame + cursor) = base + offsets[index];
    }
    cursor -= 4;
    *(uint32_t *)(frame + cursor) = (uint32_t)argc;

    return base + cursor;
}

int usermode_exec(const char *path, int argc, char **argv) {
    if (!path || !argv || argc <= 0) return -2;
    if (argc > EXEC_MAX_ARGS) argc = EXEC_MAX_ARGS;
    if (!fs_check()) return -3;

    size_t image_size = 0;
    if (!fs_read_file(path, (char *)exec_image, sizeof(exec_image), &image_size)) {
        return -2;
    }
    if (image_size == 0) return -2;

    uint32_t directory = paging_create_user_directory();
    if (!directory) return -1;

    uint32_t entry = elf_load(exec_image, image_size, directory);
    if (!entry) {
        paging_free_user_directory(directory);
        return -4;
    }

    void *stack_frame = paging_alloc_user_frame();
    if (!stack_frame) {
        paging_free_user_directory(directory);
        return -1;
    }
    
    if (!paging_map_user_page(directory, PAGING_USER_STACK - USER_PAGE_BYTES,
                              (uint32_t)stack_frame, 1)) {
        paging_free_user_frame(stack_frame);
        paging_free_user_directory(directory);
        return -1;
    }

    spawn_request_t *request = &spawn_requests[spawn_cursor];
    spawn_cursor = (spawn_cursor + 1) % TASK_MAX;
    request->directory = directory;
    request->entry = entry;
    request->stack_pointer = build_user_stack((uint8_t *)stack_frame, argc, argv);

    int slot = task_create("user", user_task_entry, request);
    if (slot < 0) {
        paging_free_user_frame(stack_frame);
        paging_free_user_directory(directory);
        return -1;
    }

    exit_codes[slot] = 0;
    task_set_directory(slot, directory);

    serial_puts("[exec] loaded ");
    serial_puts(path);
    serial_puts(" entry=");
    serial_puthex(entry);
    serial_puts(" slot=");
    serial_putdec((uint32_t)slot);
    serial_puts("\n");
    return slot;
}

void usermode_exit(int code) {
    int slot = task_slot();
    if (slot >= 0 && slot < TASK_MAX) exit_codes[slot] = code;

    serial_puts("[exec] task exited with code ");
    serial_putdec((uint32_t)code);
    serial_puts("\n");
    task_exit();
}

int usermode_wait(int slot) {
    if (slot < 0 || slot >= TASK_MAX) return -1;

    for (;;) {
        const task_t *task = task_at(slot);
        if (!task || task->state == TASK_DEAD) break;
        task_sleep(5);
    }
    return exit_codes[slot];
}