#ifndef SYSCALL_H
#define SYSCALL_H

#include "../lib/types.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    SYS_WRITE = 0,
    SYS_UPTIME = 1,
    SYS_FS_CHECK = 2,
    SYS_FS_SPACE = 3,
    SYS_FS_EXISTS = 4,
    SYS_FS_READ = 5,
    SYS_DEBUG = 6,
    SYS_EXIT = 7,
    SYS_OPEN = 8,
    SYS_CLOSE = 9,
    SYS_READ = 10,
    SYS_WRITE_FD = 11,
    SYS_CONSOLE_WRITE = 12,
    SYS_CONSOLE_FILL = 13,
    SYS_CONSOLE_CLEAR = 14,
    SYS_WINDOW = 15,
    SYS_KEY_PENDING = 16,
    SYS_KEY_READ = 17
} syscall_number_t;

/* Requests for the console calls travel as a pointer to one of these in the
   caller's memory, because a register-only ABI cannot carry this many fields. */

typedef struct {
    int32_t x;
    int32_t y;
    const char *text;
    uint32_t length;
    uint8_t foreground;
    uint8_t background;
} syscall_text_request_t;

typedef struct {
    int32_t x;
    int32_t y;
    int32_t width;
    int32_t height;
    uint8_t foreground;
    uint8_t background;
} syscall_fill_request_t;

typedef struct {
    int32_t x;
    int32_t y;
    int32_t width;
    int32_t height;
    const char *title;
} syscall_window_request_t;

typedef enum {
    SYSCALL_SUCCESS = 0,
    SYSCALL_INVALID = -1,
    SYSCALL_FAULT = -2
} syscall_result_t;

#define SYSCALL_MAX_WRITE 256u
#define SYSCALL_MAX_READ 4096u

int32_t syscall_dispatch(uint32_t number, uint32_t arg1, uint32_t arg2,
                         uint32_t arg3);

#ifdef __cplusplus
}
#endif

#endif
