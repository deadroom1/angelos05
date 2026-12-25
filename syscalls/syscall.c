#include "syscall.h"
#include "../drivers/vga.h"
#include "../drivers/keyboard.h"
#include "../drivers/serial.h"
#include "../fs/inode.h"
#include "../fs/vfs.h"
#include "../kernel/usermode.h"
#include "../UI/includes/window.hpp"

extern uint32_t kernel_uptime_seconds(void);

static int32_t syscall_write(uint32_t address, uint32_t length) {
    const char *message = (const char *)(unsigned long)address;
    if (!message || length == 0 || length > SYSCALL_MAX_WRITE) return SYSCALL_FAULT;
    for (uint32_t index = 0; index < length; index++) {
        vga_putchar(message[index]);
    }
    return (int32_t)length;
}

/* Writes to the debug serial port instead of the screen, so a ring 3 program
   can report progress without scribbling over the desktop. */
static int32_t syscall_debug(uint32_t address, uint32_t length) {
    const char *message = (const char *)(unsigned long)address;
    if (!message || length == 0 || length > SYSCALL_MAX_WRITE) return SYSCALL_FAULT;
    for (uint32_t index = 0; index < length; index++) {
        serial_putchar(message[index]);
    }
    return (int32_t)length;
}

static int32_t syscall_fs_space(uint32_t total_address, uint32_t free_address) {
    uint32_t total_blocks = 0;
    uint32_t free_blocks = 0;
    if (!total_address || !free_address ||
        !fs_get_space(&total_blocks, &free_blocks)) return SYSCALL_FAULT;
    *(uint32_t *)(unsigned long)total_address = total_blocks;
    *(uint32_t *)(unsigned long)free_address = free_blocks;
    return SYSCALL_SUCCESS;
}

static int32_t syscall_fs_read(uint32_t path_address, uint32_t buffer_address,
                               uint32_t buffer_size) {
    const char *path = (const char *)(unsigned long)path_address;
    char *buffer = (char *)(unsigned long)buffer_address;
    size_t bytes_read = 0;
    if (!path || !buffer || buffer_size == 0 || buffer_size > SYSCALL_MAX_READ) {
        return SYSCALL_FAULT;
    }
    if (!fs_read_file(path, buffer, buffer_size, &bytes_read)) return SYSCALL_FAULT;
    return (int32_t)bytes_read;
}

static int32_t syscall_open(uint32_t path_address, uint32_t flags) {
    const char *path = (const char *)(unsigned long)path_address;
    if (!path) return SYSCALL_FAULT;
    return (int32_t)vfs_open(path, (int)flags);
}

static int32_t syscall_read(uint32_t fd, uint32_t buffer_address, uint32_t count) {
    char *buffer = (char *)(unsigned long)buffer_address;
    if (!buffer || count == 0 || count > SYSCALL_MAX_READ) return SYSCALL_FAULT;
    return (int32_t)vfs_read((int)fd, buffer, (size_t)count);
}

static int32_t syscall_write_fd(uint32_t fd, uint32_t buffer_address, uint32_t count) {
    const char *buffer = (const char *)(unsigned long)buffer_address;
    if (!buffer || count == 0 || count > SYSCALL_MAX_WRITE) return SYSCALL_FAULT;
    return (int32_t)vfs_write((int)fd, buffer, (size_t)count);
}

/* ── console and keyboard, for ring 3 applications ───── */

static int32_t syscall_console_write(uint32_t request_address) {
    const syscall_text_request_t *request =
        (const syscall_text_request_t *)(unsigned long)request_address;

    if (!request || !request->text || request->length == 0 ||
        request->length > SYSCALL_MAX_WRITE) return SYSCALL_FAULT;
    if (request->y < 0 || request->y >= VGA_HEIGHT) return SYSCALL_FAULT;

    vga_set_color((vga_color_t)request->foreground, (vga_color_t)request->background);
    for (uint32_t index = 0; index < request->length; index++) {
        int x = request->x + (int)index;
        if (x < 0) continue;
        if (x >= VGA_WIDTH) break;
        char one[2];
        one[0] = request->text[index];
        one[1] = 0;
        vga_puts_at(x, request->y, one);
    }
    return (int32_t)request->length;
}

static int32_t syscall_console_fill(uint32_t request_address) {
    const syscall_fill_request_t *request =
        (const syscall_fill_request_t *)(unsigned long)request_address;

    if (!request || request->width <= 0 || request->height <= 0) return SYSCALL_FAULT;

    vga_set_color((vga_color_t)request->foreground, (vga_color_t)request->background);
    for (int row = request->y; row < request->y + request->height; row++) {
        if (row < 0 || row >= VGA_HEIGHT) continue;
        for (int column = request->x; column < request->x + request->width; column++) {
            if (column < 0 || column >= VGA_WIDTH) continue;
            vga_puts_at(column, row, " ");
        }
    }
    return SYSCALL_SUCCESS;
}

static int32_t syscall_console_clear(uint32_t colors_address) {
    /* arg is foreground | background << 8, matching the text request packing */
    uint32_t colors = colors_address;
    vga_set_color((vga_color_t)(colors & 0xFF), (vga_color_t)((colors >> 8) & 0xFF));
    vga_clear();
    return SYSCALL_SUCCESS;
}

static int32_t syscall_window(uint32_t request_address) {
    const syscall_window_request_t *request =
        (const syscall_window_request_t *)(unsigned long)request_address;

    if (!request || request->width <= 0 || request->height <= 0) return SYSCALL_FAULT;
    ui_draw_window(request->x, request->y, request->width, request->height, request->title);
    return SYSCALL_SUCCESS;
}

static int32_t syscall_key_read(void) {
    /* int 0x80 arrives with interrupts disabled. Halt with them enabled, or the
       keyboard IRQ could never deliver the key we are waiting for. */
    while (!keyboard_has_char()) {
        __asm__ volatile ("sti; hlt; cli");
    }
    return (int32_t)(unsigned char)keyboard_getchar();
}

int32_t syscall_dispatch(uint32_t number, uint32_t arg1, uint32_t arg2,
                         uint32_t arg3) {
    (void)arg3;
    switch (number) {
        case SYS_WRITE:
            return syscall_write(arg1, arg2);
        case SYS_UPTIME:
            return (int32_t)kernel_uptime_seconds();
        case SYS_FS_CHECK:
            return fs_check() ? SYSCALL_SUCCESS : SYSCALL_FAULT;
        case SYS_FS_SPACE:
            return syscall_fs_space(arg1, arg2);
        case SYS_FS_EXISTS:
            if (!arg1) return SYSCALL_FAULT;
            return fs_exists((const char *)(unsigned long)arg1) ? 1 : 0;
        case SYS_FS_READ:
            return syscall_fs_read(arg1, arg2, arg3);
        case SYS_DEBUG:
            return syscall_debug(arg1, arg2);
        case SYS_EXIT:
            usermode_exit((int)arg1);
            return SYSCALL_SUCCESS;   /* not reached */
        case SYS_OPEN:
            return syscall_open(arg1, arg2);
        case SYS_CLOSE:
            return (int32_t)vfs_close((int)arg1);
        case SYS_READ:
            return syscall_read(arg1, arg2, arg3);
        case SYS_WRITE_FD:
            return syscall_write_fd(arg1, arg2, arg3);
        case SYS_CONSOLE_WRITE:
            return syscall_console_write(arg1);
        case SYS_CONSOLE_FILL:
            return syscall_console_fill(arg1);
        case SYS_CONSOLE_CLEAR:
            return syscall_console_clear(arg1);
        case SYS_WINDOW:
            return syscall_window(arg1);
        case SYS_KEY_PENDING:
            return keyboard_has_char() ? 1 : 0;
        case SYS_KEY_READ:
            return syscall_key_read();
        default:
            return SYSCALL_INVALID;
    }
}
