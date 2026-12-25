#include "printf.h"
#include "string.h"
#include "stdlib.h"
#include "../drivers/vga.h"
#include "../lib/types.h"
#include "../lib/stdarg.h"

static void print_padded(const char *str, int width, char pad) {
    int len = (int)strlen(str);
    for (int i = len; i < width; i++) {
        vga_putchar(pad);
    }
    vga_puts(str);
}

void printf(const char *fmt, ...) {
    va_list args;
    va_start(args, fmt);

    while (*fmt) {
        if (*fmt != '%') {
            vga_putchar(*fmt);
            fmt++;
            continue;
        }

        fmt++; // رد کردن %
        
        int pad_zero = 0;
        int width = 0;
        
        // بررسی برای صفر پیشرو (مثلاً %02x)
        if (*fmt == '0') {
            pad_zero = 1;
            fmt++;
        }
        
        // خواندن عرض فیلد
        while (*fmt >= '0' && *fmt <= '9') {
            width = width * 10 + (*fmt - '0');
            fmt++;
        }

        char buffer[32];
        
        switch (*fmt) {
            case 's': {
                const char *s = va_arg(args, const char *);
                if (!s) s = "(null)";
                if (width > 0) print_padded(s, width, pad_zero ? '0' : ' ');
                else vga_puts(s);
                break;
            }
            case 'd': {
                int value = va_arg(args, int);
                itoa(value, buffer, 10);
                if (width > 0) print_padded(buffer, width, pad_zero ? '0' : ' ');
                else vga_puts(buffer);
                break;
            }
            case 'u': {
                unsigned int value = va_arg(args, unsigned int);
                utoa(value, buffer, 10);
                if (width > 0) print_padded(buffer, width, pad_zero ? '0' : ' ');
                else vga_puts(buffer);
                break;
            }
            case 'x': {
                unsigned int value = va_arg(args, unsigned int);
                utoa(value, buffer, 16);
                if (width > 0) print_padded(buffer, width, pad_zero ? '0' : ' ');
                else vga_puts(buffer);
                break;
            }
            case 'c': {
                char c = (char)va_arg(args, int);
                buffer[0] = c;
                buffer[1] = '\0';
                if (width > 0) print_padded(buffer, width, ' ');
                else vga_puts(buffer);
                break;
            }
            case '%':
                vga_putchar('%');
                break;
            default:
                vga_putchar('%');
                if (*fmt) vga_putchar(*fmt);
                break;
        }
        if (*fmt) fmt++;
    }

    va_end(args);
}