#ifndef UTILS_LOG_H
#define UTILS_LOG_H

#include "../drivers/serial.h"

static inline void log_info(const char *msg) {
    serial_puts("[info] ");
    serial_puts(msg);
    serial_puts("\n");
}

static inline void log_error(const char *msg) {
    serial_puts("[error] ");
    serial_puts(msg);
    serial_puts("\n");
}

#endif
