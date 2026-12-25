#include "../drivers/vga.h"
#include "../drivers/serial.h"
#include "../errors/bsod.h"
#include "../UI/includes/render.hpp"

static const char *bsod_type_name(bsod_error_type_t type) {
    switch (type) {
        case BSOD_BOOT: return "BOOT";
        case BSOD_CPU: return "CPU";
        case BSOD_MEMORY: return "MEMORY";
        case BSOD_FILESYSTEM: return "FILESYSTEM";
        case BSOD_KERNEL: return "KERNEL";
        default: return "UNKNOWN";
    }
}

/* یک تابع امن برای تبدیل عدد به رشته هگز */
static void bsod_append_hex(char *dst, uint32_t max_len, uint32_t value) {
    const char hex[] = "0123456789ABCDEF";
    if (max_len < 11) return; // فضای کافی برای "0x" + 8 رقم + NULL وجود ندارد
    
    dst[0] = '0';
    dst[1] = 'x';
    for (int index = 9; index >= 2; index--) {
        dst[index] = hex[value & 0xF];
        value >>= 4;
    }
    dst[10] = 0;
}

static void bsod_build_line(char *dst, uint32_t max_len, bsod_error_type_t type,
                            const char *message, uint32_t code, int has_code) {
    const char *prefix = "STOP: ";
    int position = 0;
    
    // کپی کردن پیشوند
    while (prefix[position] && position < (int)max_len - 1) {
        dst[position] = prefix[position];
        position++;
    }
    
    // کپی کردن نام خطا
    const char *name = bsod_type_name(type);
    for (int index = 0; name[index] && position < (int)max_len - 1; index++) {
        dst[position++] = name[index];
    }
    
    // کپی کردن پیام
    if (position < (int)max_len - 1) dst[position++] = ' ';
    for (int index = 0; message && message[index] && position < (int)max_len - 1; index++) {
        dst[position++] = message[index];
    }
    
    // اضافه کردن کد (در صورت وجود)
    if (has_code && position < (int)max_len - 15) {
        dst[position++] = ' ';
        dst[position++] = '(';
        bsod_append_hex(dst + position, max_len - position, code);
        position += 10;
        dst[position++] = ')';
    }
    dst[position] = 0;
}

static void bsod_show_screen(bsod_error_type_t type, const char *message,
                             uint32_t code, int has_code) {
    char error_line[96];
    bsod_build_line(error_line, sizeof(error_line), type, message, code, has_code);
    
    // در صورت نیاز، می‌توانید اینجا از serial_init صرف نظر کنید
    // و فرض کنید که سریال قبلاً راه‌اندازی شده است
    serial_init();
    serial_puts("BSOD: ");
    serial_puts(error_line);
    serial_puts("\n");

    vga_init();
    vga_set_color(COLOR_WHITE, COLOR_BLUE);
    vga_clear();
    vga_print_centered(8, "AngelOS SYSTEM ERROR");
    vga_print_centered(10, error_line);
    vga_print_centered(12, "The system has been halted to prevent damage.");
    vga_print_centered(14, "Check the serial log and restart the machine.");
    render_present();
}

void bsod_fatal_context(bsod_error_type_t type, const char *message,
                        uint32_t code, uint32_t eip, uint32_t cs,
                        uint32_t eflags, uint32_t cr2) {
    char error_line[96];
    char eip_line[32] = "EIP: ";
    char cs_line[32] = "CS: ";
    char flags_line[32] = "EFLAGS: ";
    char cr2_line[32] = "CR2: ";
    
    bsod_build_line(error_line, sizeof(error_line), type, message, code, 1);
    bsod_append_hex(eip_line + 5, sizeof(eip_line) - 5, eip);
    bsod_append_hex(cs_line + 4, sizeof(cs_line) - 4, cs);
    bsod_append_hex(flags_line + 8, sizeof(flags_line) - 8, eflags);
    bsod_append_hex(cr2_line + 5, sizeof(cr2_line) - 5, cr2);

    serial_init();
    serial_puts("BSOD: ");
    serial_puts(error_line);
    serial_puts(" ");
    serial_puts(eip_line);
    serial_puts(" ");
    serial_puts(cs_line);
    serial_puts(" ");
    serial_puts(flags_line);
    serial_puts(" ");
    serial_puts(cr2_line);
    serial_puts("\n");

    vga_init();
    vga_set_color(COLOR_WHITE, COLOR_BLUE);
    vga_clear();
    vga_print_centered(5, "AngelOS SYSTEM ERROR");
    vga_print_centered(7, error_line);
    vga_print_centered(10, eip_line);
    vga_print_centered(11, cs_line);
    vga_print_centered(12, flags_line);
    vga_print_centered(13, cr2_line);
    vga_print_centered(16, "The system has been halted to prevent damage.");
    vga_print_centered(18, "Check the serial log and restart the machine.");
    render_present();
    for (;;) __asm__ volatile ("cli; hlt");
}

void bsod_fatal(bsod_error_type_t type, const char *message) {
    bsod_show_screen(type, message, 0, 0);
    for (;;) __asm__ volatile ("cli; hlt");
}

void bsod_fatal_code(bsod_error_type_t type, const char *message, uint32_t code) {
    bsod_show_screen(type, message, code, 1);
    for (;;) __asm__ volatile ("cli; hlt");
}