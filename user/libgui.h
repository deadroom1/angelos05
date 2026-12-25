#ifndef USER_LIBGUI_H
#define USER_LIBGUI_H

/* Minimal toolkit shared by ring 3 applications.
 *
 * Everything is static inline, so a program only needs this header: no runtime
 * library is linked into a user image.
 */

#include "../syscalls/syscall.h"

/* ── VGA palette (matches drivers/vga.h) ─────────────── */
#define GUI_BLACK   0
#define GUI_BLUE    1
#define GUI_CYAN    3
#define GUI_RED     4
#define GUI_LGRAY   7
#define GUI_DGRAY   8
#define GUI_LGREEN  10
#define GUI_LCYAN   11
#define GUI_LRED    12
#define GUI_YELLOW  14
#define GUI_WHITE   15

/* ── keys reported by the keyboard driver ────────────── */
#define KEY_ESC      27
#define KEY_ENTER    10
#define KEY_TAB      9
#define KEY_BACKSPACE 8
#define KEY_UP       0x11
#define KEY_DOWN     0x12
#define KEY_LEFT     0x13
#define KEY_RIGHT    0x14

#define GUI_SCREEN_WIDTH  80
#define GUI_SCREEN_HEIGHT 25

static inline int gui_call3(int number, unsigned int first, unsigned int second,
                            unsigned int third) {
    int result;
    __asm__ volatile ("int $0x80"
                      : "=a"(result)
                      : "a"((unsigned int)number), "b"(first), "c"(second),
                        "d"(third)
                      : "memory");
    return result;
}

static inline unsigned int gui_strlen(const char *text) {
    unsigned int length = 0;
    while (text[length]) length++;
    return length;
}

static inline int gui_streq(const char *left, const char *right) {
    while (*left && *left == *right) {
        left++;
        right++;
    }
    return *left == *right;
}

/* ── console ─────────────────────────────────────────── */
static inline void gui_write(int x, int y, const char *text, int length,
                             int foreground, int background) {
    syscall_text_request_t request;
    if (length <= 0) return;

    request.x = x;
    request.y = y;
    request.text = text;
    request.length = (uint32_t)length;
    request.foreground = (uint8_t)foreground;
    request.background = (uint8_t)background;
    gui_call3(SYS_CONSOLE_WRITE, (unsigned int)&request, 0, 0);
}

static inline void gui_text(int x, int y, const char *text, int foreground,
                            int background) {
    gui_write(x, y, text, (int)gui_strlen(text), foreground, background);
}

static inline void gui_fill(int x, int y, int width, int height, int foreground,
                            int background) {
    syscall_fill_request_t request;
    request.x = x;
    request.y = y;
    request.width = width;
    request.height = height;
    request.foreground = (uint8_t)foreground;
    request.background = (uint8_t)background;
    gui_call3(SYS_CONSOLE_FILL, (unsigned int)&request, 0, 0);
}

static inline void gui_clear(int foreground, int background) {
    gui_call3(SYS_CONSOLE_CLEAR,
              (unsigned int)((foreground & 0xFF) | ((background & 0xFF) << 8)), 0, 0);
}

static inline void gui_window(int x, int y, int width, int height,
                              const char *title) {
    syscall_window_request_t request;
    request.x = x;
    request.y = y;
    request.width = width;
    request.height = height;
    request.title = title;
    gui_call3(SYS_WINDOW, (unsigned int)&request, 0, 0);
}

/* ── keyboard ────────────────────────────────────────── */
static inline int gui_key_pending(void) {
    return gui_call3(SYS_KEY_PENDING, 0, 0, 0);
}

static inline int gui_key_read(void) {
    return gui_call3(SYS_KEY_READ, 0, 0, 0);
}

/* ── files ───────────────────────────────────────────── */
static inline int gui_open(const char *path, int flags) {
    return gui_call3(SYS_OPEN, (unsigned int)path, (unsigned int)flags, 0);
}

static inline int gui_close(int fd) {
    return gui_call3(SYS_CLOSE, (unsigned int)fd, 0, 0);
}

static inline int gui_read(int fd, char *buffer, unsigned int count) {
    return gui_call3(SYS_READ, (unsigned int)fd, (unsigned int)buffer, count);
}

static inline int gui_write_file(int fd, const char *buffer, unsigned int count) {
    return gui_call3(SYS_WRITE_FD, (unsigned int)fd, (unsigned int)buffer, count);
}

static inline void gui_exit(int code) {
    gui_call3(SYS_EXIT, (unsigned int)code, 0, 0);
    for (;;) {
    }
}

#endif
