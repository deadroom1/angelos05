#include "../syscalls/syscall.h"
#include "../drivers/vga.h"
#include "../utils/string.h"

/* The console syscalls go to the real driver, which the dispatcher links
   against; none of the assertions below touch the screen. Provide minimal
   stubs for the host-side test. */

void vga_putchar(char c) { (void)c; }
void vga_puts_at(int x, int y, const char *s) { (void)x; (void)y; (void)s; }
void vga_set_color(vga_color_t fg, vga_color_t bg) { (void)fg; (void)bg; }
void vga_clear(void) { }
void serial_putchar(char character) { (void)character; }

uint32_t kernel_uptime_seconds(void) {
    return 0;
}

int fs_check(void) {
    return 1;
}

int fs_get_space(uint32_t *total_blocks, uint32_t *free_blocks) {
    if (total_blocks) *total_blocks = 1;
    if (free_blocks) *free_blocks = 1;
    return 1;
}

int fs_exists(const char *path) {
    return path && path[0] == '/';
}

int fs_read_file(const char *path, char *buffer, size_t buffer_size,
                 size_t *out_size) {
    const char *content = "hello";
    size_t size = 5;
    if (!path || !buffer || buffer_size < size + 1) return 0;
    memcpy(buffer, content, size);
    buffer[size] = 0;
    if (out_size) *out_size = size;
    return 1;
}

/* SYS_EXIT ends the calling task; on the host there is no scheduler to hand
   over to, so the stub just returns. */
void usermode_exit(int code) {
    (void)code;
}

/* The descriptor syscalls are covered by tests/vfs_test.c; here they only have
   to exist so the dispatcher links. */
int vfs_open(const char *path, int flags) {
    (void)path;
    (void)flags;
    return 3;
}

int vfs_close(int fd) {
    (void)fd;
    return 0;
}

int vfs_read(int fd, char *buffer, size_t count) {
    (void)fd;
    (void)buffer;
    (void)count;
    return 0;
}

int vfs_write(int fd, const char *buffer, size_t count) {
    (void)fd;
    (void)buffer;
    (void)count;
    return 0;
}

/* Console and keyboard syscalls are exercised by booting the real thing; the
   dispatcher only has to link against them here. */
void ui_draw_window(int x, int y, int width, int height, const char *title) {
    (void)x;
    (void)y;
    (void)width;
    (void)height;
    (void)title;
}

int keyboard_has_char(void) {
    return 0;
}

char keyboard_getchar(void) {
    return '\n';
}

int main(void) {
    char buffer[16];
    if (syscall_dispatch(0xFFFFFFFFu, 0, 0, 0) != SYSCALL_INVALID) return 1;
    if (syscall_dispatch(SYS_WRITE, 0, 0, 0) != SYSCALL_FAULT) return 2;
    if (syscall_dispatch(SYS_WRITE, 1, SYSCALL_MAX_WRITE + 1u, 0) != SYSCALL_FAULT) return 3;
    if (syscall_dispatch(SYS_FS_EXISTS, 0, 0, 0) != SYSCALL_FAULT) return 4;
    if (syscall_dispatch(SYS_FS_EXISTS, (uint32_t)(unsigned long)"/home/a", 0, 0) != 1) return 5;
    if (syscall_dispatch(SYS_FS_READ, (uint32_t)(unsigned long)"/home/a",
                         (uint32_t)(unsigned long)buffer, sizeof(buffer)) != 5) return 6;
    if (strcmp(buffer, "hello") != 0) return 7;
    if (syscall_dispatch(SYS_FS_READ, 1, (uint32_t)(unsigned long)buffer,
                         SYSCALL_MAX_READ + 1u) != SYSCALL_FAULT) return 8;
    if (syscall_dispatch(SYS_EXIT, 0, 0, 0) != SYSCALL_SUCCESS) return 9;
    return 0;
}
