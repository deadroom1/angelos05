#include "sys_cmd.h"
#include "../drivers/vga.h"
#include "../fs/inode.h"
#include "../arch/i386/timer.h"
#include "../utils/string.h"
#include "../drivers/adlib/adlib.h"
#include "../fs/ft32/initrd.h"
#include "../fs/ft32/fat32.h"
#include "../drivers/ata.h"

extern uint32_t kernel_uptime_seconds(void);

static char current_dir[64] = "/";

static int build_path(const char *name, char *out_path, size_t out_size) {
    if (!name || !out_path || out_size == 0) {
        return 0;
    }

    if (name[0] == '/') {
        size_t len = strlen(name);
        if (len >= out_size) {
            return 0;
        }
        memcpy(out_path, name, len + 1);
        return 1;
    }

    if (current_dir[0] == '/' && current_dir[1] == 0) {
        size_t len = strlen(name) + 2;
        if (len > out_size) {
            return 0;
        }
        out_path[0] = '/';
        memcpy(out_path + 1, name, strlen(name));
        out_path[1 + strlen(name)] = 0;
        return 1;
    }

    size_t base_len = strlen(current_dir);
    size_t name_len = strlen(name);
    if (base_len + 1 + name_len + 1 > out_size) {
        return 0;
    }
    memcpy(out_path, current_dir, base_len);
    out_path[base_len] = '/';
    memcpy(out_path + base_len + 1, name, name_len);
    out_path[base_len + 1 + name_len] = 0;
    return 1;
}

static inline void outb(uint16_t port, uint8_t value) {
    __asm__ volatile ("outb %0, %1" :: "a"(value), "Nd"(port));
}

static inline void outw(uint16_t port, uint16_t value) {
    __asm__ volatile ("outw %0, %1" :: "a"(value), "Nd"(port));
}

void cmd_cpuinfo(void) {
    char vendor[13] = {0};
    uint32_t ebx, ecx, edx;
    __asm__ volatile (
        "cpuid"
        : "=b"(ebx), "=c"(ecx), "=d"(edx)
        : "a"(0)
    );
    /* vendor string: EBX EDX ECX */
    for (int i = 0; i < 4; i++) vendor[i]     = (ebx >> (i*8)) & 0xFF;
    for (int i = 0; i < 4; i++) vendor[i+4]   = (edx >> (i*8)) & 0xFF;
    for (int i = 0; i < 4; i++) vendor[i+8]   = (ecx >> (i*8)) & 0xFF;

    vga_set_color(COLOR_LMAGENTA, COLOR_BLACK);
    vga_puts("CPU Vendor: ");
    vga_puts(vendor);
    vga_putchar('\n');
    vga_set_color(COLOR_WHITE, COLOR_BLACK);
}

void cmd_shutdown(void) {
    vga_set_color(COLOR_LRED, COLOR_BLACK);
    vga_puts("Shutting down...\n");
    vga_set_color(COLOR_WHITE, COLOR_BLACK);

    /* Try common QEMU/Bochs power-off ports */
    outw(0x604, 0x2000);
    outw(0xB004, 0x2000);

    __asm__ volatile ("cli");
    for (;;) {
        __asm__ volatile ("hlt");
    }
}

void cmd_dir(void) {
    char listing[512] = {0};
    vga_set_color(COLOR_LCYAN, COLOR_BLACK);
    vga_puts("Directory of ");
    vga_puts(current_dir);
    vga_putchar('\n');

    int n = fs_list_dir(current_dir, listing, sizeof(listing));
    if (n > 0) {
        vga_puts(listing);
        vga_putchar('\n');
    } else {
        vga_puts("(empty)\n");
    }

    vga_set_color(COLOR_WHITE, COLOR_BLACK);
}

void cmd_cd(const char *args) {
    char path[64];
    if (!args || args[0] == 0) {
        strcpy(current_dir, "/");
        return;
    }
    if (strcmp(args, "/") == 0) {
        strcpy(current_dir, "/");
        return;
    }
    if (strcmp(args, ".") == 0) {
        return;
    }
    if (strcmp(args, "..") == 0) {
        if (strcmp(current_dir, "/") == 0) return;
        size_t len = strlen(current_dir);
        while (len > 1 && current_dir[len - 1] == '/') len--;
        while (len > 1 && current_dir[len - 1] != '/') len--;
        if (len == 0) len = 1;
        current_dir[len] = 0;
        if (current_dir[0] == 0) strcpy(current_dir, "/");
        return;
    }

    if (!build_path(args, path, sizeof(path))) {
        vga_set_color(COLOR_LRED, COLOR_BLACK);
        vga_puts("Invalid path\n");
        vga_set_color(COLOR_WHITE, COLOR_BLACK);
        return;
    }

    size_t plen = strlen(path);
    while (plen > 1 && path[plen - 1] == '/') { path[plen - 1] = 0; plen--; }

    if (fs_is_dir(path)) {
        strcpy(current_dir, path);
        return;
    }

    vga_set_color(COLOR_LRED, COLOR_BLACK);
    vga_puts("Directory not found\n");
    vga_set_color(COLOR_WHITE, COLOR_BLACK);
}
void cmd_cat(const char *args) {
    char buffer[512];
    size_t size = 0;
    char path[64];

    if (!args || args[0] == 0) {
        vga_set_color(COLOR_LRED, COLOR_BLACK);
        vga_puts("Usage: cat <file>\n");
        vga_set_color(COLOR_WHITE, COLOR_BLACK);
        return;
    }

    if (!build_path(args, path, sizeof(path))) {
        vga_set_color(COLOR_LRED, COLOR_BLACK);
        vga_puts("Invalid path\n");
        vga_set_color(COLOR_WHITE, COLOR_BLACK);
        return;
    }

    vga_set_color(COLOR_LCYAN, COLOR_BLACK);
    if (fs_read_file(path, buffer, sizeof(buffer), &size)) {
        vga_puts(buffer);
        vga_putchar('\n');
    } else {
        vga_puts("File not found\n");
    }
    vga_set_color(COLOR_WHITE, COLOR_BLACK);
}

void cmd_restart(void) {
    vga_set_color(COLOR_YELLOW, COLOR_BLACK);
    vga_puts("Restarting...\n");
    vga_set_color(COLOR_WHITE, COLOR_BLACK);

    outb(0x64, 0xFE);
    __asm__ volatile ("cli");
    for (;;) {
        __asm__ volatile ("hlt");
    }
}

static void print_u32(uint32_t value) {
    char buffer[16];
    int i = 0;
    if (value == 0) {
        vga_putchar('0');
        return;
    }

    while (value > 0 && i < 15) {
        buffer[i++] = (char)('0' + (value % 10));
        value /= 10;
    }

    for (int j = i - 1; j >= 0; j--) {
        vga_putchar(buffer[j]);
    }
}

void cmd_uptime(void) {
    uint32_t ticks = timer_ticks();
    uint32_t hz = 100; /* PIT configured at 100Hz */
    uint32_t seconds = (hz > 0) ? (ticks / hz) : 0;
    uint32_t mins = seconds / 60;
    uint32_t hrs = mins / 60;

    vga_set_color(COLOR_LGREEN, COLOR_BLACK);
    vga_puts("Uptime: ");
    print_u32(hrs); vga_puts("h ");
    print_u32(mins % 60); vga_puts("m ");
    print_u32(seconds % 60); vga_puts("s");
    vga_puts("  (ticks: ");
    print_u32(ticks);
    vga_puts(", hz: ");
    print_u32(hz);
    vga_puts(")\n");
    vga_set_color(COLOR_WHITE, COLOR_BLACK);
}
void cmd_countdown(const char *args) {
    if (!args || args[0] == 0) {
        vga_set_color(COLOR_LRED, COLOR_BLACK);
        vga_puts("Usage: countdown <seconds>\n");
        vga_set_color(COLOR_WHITE, COLOR_BLACK);
        return;
    }

    int value = 0;
    for (int i = 0; args[i]; i++) {
        if (args[i] < '0' || args[i] > '9') break;
        value = value * 10 + (args[i] - '0');
    }

    if (value <= 0) {
        vga_set_color(COLOR_LRED, COLOR_BLACK);
        vga_puts("Enter a positive number.\n");
        vga_set_color(COLOR_WHITE, COLOR_BLACK);
        return;
    }

    vga_set_color(COLOR_LCYAN, COLOR_BLACK);
    while (value >= 0) {
        char buffer[16];
        int pos = 0;
        int temp = value;
        if (temp == 0) {
            buffer[pos++] = '0';
        } else {
            int digits[10];
            int digit_count = 0;
            while (temp > 0) {
                digits[digit_count++] = temp % 10;
                temp /= 10;
            }
            for (int j = digit_count - 1; j >= 0; j--) {
                buffer[pos++] = '0' + digits[j];
            }
        }
        buffer[pos] = 0;
        vga_puts(buffer);
        vga_puts("\n");
        value--;
    }
    vga_set_color(COLOR_WHITE, COLOR_BLACK);
}

void cmd_banner(const char *args) {
    if (!args || args[0] == 0) {
        vga_set_color(COLOR_LRED, COLOR_BLACK);
        vga_puts("Usage: banner <text>\n");
        vga_set_color(COLOR_WHITE, COLOR_BLACK);
        return;
    }

    vga_set_color(COLOR_LMAGENTA, COLOR_BLACK);
    vga_puts("---------------------------------------------------------------\n");
    vga_puts(args);
    vga_puts("\n");
    vga_puts("---------------------------------------------------------------\n");
    vga_set_color(COLOR_WHITE, COLOR_BLACK);
}

void cmd_echo(const char *args) {
    if (!args || args[0] == 0) {
        vga_putchar('\n');
        return;
    }

    vga_set_color(COLOR_LGREEN, COLOR_BLACK);
    vga_puts(args);
    vga_putchar('\n');
    vga_set_color(COLOR_WHITE, COLOR_BLACK);
}

void cmd_touch(const char *args) {
    char path[64];

    if (!args || args[0] == 0) {
        vga_set_color(COLOR_LRED, COLOR_BLACK);
        vga_puts("Usage: touch <file>\n");
        vga_set_color(COLOR_WHITE, COLOR_BLACK);
        return;
    }

    if (!build_path(args, path, sizeof(path))) {
        vga_set_color(COLOR_LRED, COLOR_BLACK);
        vga_puts("Invalid path\n");
        vga_set_color(COLOR_WHITE, COLOR_BLACK);
        return;
    }

    vga_set_color(COLOR_LCYAN, COLOR_BLACK);
    if (fs_create_file(path, "")) {
        vga_puts("Created file: ");
    } else {
        vga_puts("File exists or create failed: ");
    }
    vga_puts(path);
    vga_putchar('\n');
    vga_set_color(COLOR_WHITE, COLOR_BLACK);
}

void cmd_write(const char *args) {
    char buffer[256];
    char path[64];
    const char *scan = args;
    const char *last_space = NULL;

    if (!args || args[0] == 0) {
        vga_set_color(COLOR_LRED, COLOR_BLACK);
        vga_puts("Usage: write <text> <file>\n");
        vga_set_color(COLOR_WHITE, COLOR_BLACK);
        return;
    }

    while (*scan) {
        if (*scan == ' ') {
            last_space = scan;
        }
        scan++;
    }

    if (!last_space || last_space == args) {
        vga_set_color(COLOR_LRED, COLOR_BLACK);
        vga_puts("Usage: write <text> <file>\n");
        vga_set_color(COLOR_WHITE, COLOR_BLACK);
        return;
    }

    size_t content_len = (size_t)(last_space - args);
    size_t filename_len = strlen(last_space + 1);
    if (content_len == 0 || filename_len == 0 || content_len >= sizeof(buffer)) {
        vga_set_color(COLOR_LRED, COLOR_BLACK);
        vga_puts("Invalid write arguments\n");
        vga_set_color(COLOR_WHITE, COLOR_BLACK);
        return;
    }

    memcpy(buffer, args, content_len);
    buffer[content_len] = 0;

    if (!build_path(last_space + 1, path, sizeof(path))) {
        vga_set_color(COLOR_LRED, COLOR_BLACK);
        vga_puts("Invalid path\n");
        vga_set_color(COLOR_WHITE, COLOR_BLACK);
        return;
    }

    if (!fs_exists(path)) {
        fs_create_file(path, "");
    }

    vga_set_color(COLOR_LCYAN, COLOR_BLACK);
    if (fs_write_file(path, buffer, content_len)) {
        vga_puts("Wrote to file: ");
    } else {
        vga_puts("Write failed: ");
    }
    vga_puts(path);
    vga_putchar('\n');
    vga_set_color(COLOR_WHITE, COLOR_BLACK);
}

void cmd_locate(void) {
    vga_set_color(COLOR_LMAGENTA, COLOR_BLACK);
    vga_puts(current_dir);
    vga_putchar('\n');
    vga_set_color(COLOR_WHITE, COLOR_BLACK);
}

void cmd_ps(void) {
    vga_set_color(COLOR_LCYAN, COLOR_BLACK);
    vga_puts("PID  STATE    TICKS\n");
    vga_set_color(COLOR_WHITE, COLOR_BLACK);
    vga_puts("0    running  ");
    print_u32(timer_ticks());
    vga_putchar('\n');
}

const char *cmd_get_current_dir(void) {
    return current_dir;
}

void cmd_mkdir(const char *args) {
    char path[64];

    if (!args || args[0] == 0) {
        vga_set_color(COLOR_LRED, COLOR_BLACK);
        vga_puts("Usage: mkdir <dir>\n");
        vga_set_color(COLOR_WHITE, COLOR_BLACK);
        return;
    }

    if (!build_path(args, path, sizeof(path))) {
        vga_set_color(COLOR_LRED, COLOR_BLACK);
        vga_puts("Invalid path\n");
        vga_set_color(COLOR_WHITE, COLOR_BLACK);
        return;
    }

    vga_set_color(COLOR_LCYAN, COLOR_BLACK);
    if (fs_create_dir(path)) {
        vga_puts("Created directory: ");
    } else {
        vga_puts("Directory exists or create failed: ");
    }
    vga_puts(path);
    vga_putchar('\n');
    vga_set_color(COLOR_WHITE, COLOR_BLACK);
}

void cmd_rmdir(const char *args) {
    char path[64];

    if (!args || args[0] == 0) {
        vga_set_color(COLOR_LRED, COLOR_BLACK);
        vga_puts("Usage: rmdir <dir>\n");
        vga_set_color(COLOR_WHITE, COLOR_BLACK);
        return;
    }

    if (!build_path(args, path, sizeof(path))) {
        vga_set_color(COLOR_LRED, COLOR_BLACK);
        vga_puts("Invalid path\n");
        vga_set_color(COLOR_WHITE, COLOR_BLACK);
        return;
    }

    vga_set_color(COLOR_YELLOW, COLOR_BLACK);
    if (fs_remove(path)) {
        vga_puts("Removed directory: ");
    } else {
        vga_puts("Remove failed: ");
    }
    vga_puts(path);
    vga_putchar('\n');
    vga_set_color(COLOR_WHITE, COLOR_BLACK);
}

void cmd_rm(const char *args) {
    char path[64];

    if (!args || args[0] == 0) {
        vga_set_color(COLOR_LRED, COLOR_BLACK);
        vga_puts("Usage: rm <file>\n");
        vga_set_color(COLOR_WHITE, COLOR_BLACK);
        return;
    }

    if (!build_path(args, path, sizeof(path))) {
        vga_set_color(COLOR_LRED, COLOR_BLACK);
        vga_puts("Invalid path\n");
        vga_set_color(COLOR_WHITE, COLOR_BLACK);
        return;
    }

    vga_set_color(COLOR_LRED, COLOR_BLACK);
    if (fs_remove(path)) {
        vga_puts("Removed file: ");
    } else {
        vga_puts("Remove failed: ");
    }
    vga_puts(path);
    vga_putchar('\n');
    vga_set_color(COLOR_WHITE, COLOR_BLACK);
}

static uint32_t parse_u32_simple(const char *s, uint32_t def) {
    uint32_t v = 0;
    int any = 0;
    if (!s) return def;
    while (*s == ' ') s++;
    while (*s >= '0' && *s <= '9') { any = 1; v = v * 10 + (uint32_t)(*s - '0'); s++; }
    return any ? v : def;
}

void cmd_beep(const char *args) {
    uint32_t freq = 1000;
    uint32_t ms = 150;
    if (args && args[0]) {
        /* parse "freq ms" */
        char buf[32];
        size_t i = 0;
        while (args[i] && args[i] != ' ' && i < sizeof(buf)-1) { buf[i] = args[i]; i++; }
        buf[i] = 0;
        freq = parse_u32_simple(buf, 1000);
        if (args[i] == ' ') {
            ms = parse_u32_simple(args + i + 1, 150);
        }
    }
    if (freq < 20) freq = 20;
    if (freq > 5000) freq = 5000;
    if (ms < 10) ms = 10;
    if (ms > 2000) ms = 2000;

    vga_set_color(COLOR_YELLOW, COLOR_BLACK);
    vga_puts("Beep: ");
    print_u32(freq);
    vga_puts(" Hz, ");
    print_u32(ms);
    vga_puts(" ms\n");
    vga_set_color(COLOR_WHITE, COLOR_BLACK);
    adlib_beep((uint16_t)freq, ms);
}
static void print_hex32(uint32_t v) {
    const char *hex = "0123456789ABCDEF";
    vga_puts("0x");
    for (int i = 7; i >= 0; i--) {
        char c = hex[(v >> (i * 4)) & 0xF];
        char s[2] = {c, 0};
        vga_puts(s);
    }
}

static int read_file_to_buffer(const char *name, uint8_t *buf, size_t buf_size, size_t *out_size) {
    char path[64];
    if (!build_path(name, path, sizeof(path))) return 0;
    return fs_read_file(path, (char *)buf, buf_size, out_size);
}

void cmd_elfinfo(const char *args) {
    if (!args || !args[0]) {
        vga_set_color(COLOR_LRED, COLOR_BLACK);
        vga_puts("Usage: elfinfo <file>\n");
        vga_set_color(COLOR_WHITE, COLOR_BLACK);
        return;
    }
    vga_set_color(COLOR_YELLOW, COLOR_BLACK);
    vga_puts("elfinfo: not available in this build (use run <file>).\n");
    vga_set_color(COLOR_WHITE, COLOR_BLACK);
}

void cmd_elfload(const char *args) {
    if (!args || !args[0]) {
        vga_set_color(COLOR_LRED, COLOR_BLACK);
        vga_puts("Usage: elfload <file>\n");
        vga_set_color(COLOR_WHITE, COLOR_BLACK);
        return;
    }
    vga_set_color(COLOR_YELLOW, COLOR_BLACK);
    vga_puts("elfload: not available in this build (use run <file>).\n");
    vga_set_color(COLOR_WHITE, COLOR_BLACK);
}
void cmd_mount(void) {
    vga_set_color(COLOR_LCYAN, COLOR_BLACK);
    vga_puts("Mounted filesystems:\n");
    vga_set_color(COLOR_WHITE, COLOR_BLACK);
    vga_puts("  ramfs   -> /        (rw, in-memory)\n");
    vga_puts("  fat32   -> /fat     (ro, demo)\n");
    vga_puts("  initrd  -> /initrd  (ro,");
    vga_puts(initrd_is_ready() ? " ready)\n" : " not loaded)\n");
}

void cmd_hexdump(const char *args) {
    static uint8_t buf[256];
    size_t size = 0;
    if (!args || !args[0]) {
        vga_set_color(COLOR_LRED, COLOR_BLACK);
        vga_puts("Usage: hexdump <file>\n");
        vga_set_color(COLOR_WHITE, COLOR_BLACK);
        return;
    }
    if (!read_file_to_buffer(args, buf, sizeof(buf), &size)) {
        vga_set_color(COLOR_LRED, COLOR_BLACK);
        vga_puts("Cannot read file\n");
        vga_set_color(COLOR_WHITE, COLOR_BLACK);
        return;
    }
    if (size == 0) {
        vga_puts("(empty file)\n");
        return;
    }
    for (size_t i = 0; i < size; i += 16) {
        print_hex32((uint32_t)i);
        vga_puts(": ");
        for (size_t j = 0; j < 16; j++) {
            if (i + j < size) {
                const char *hex = "0123456789ABCDEF";
                char s[3];
                s[0] = hex[(buf[i + j] >> 4) & 0xF];
                s[1] = hex[buf[i + j] & 0xF];
                s[2] = 0;
                vga_puts(s);
                vga_puts(" ");
            } else {
                vga_puts("   ");
            }
        }
        vga_puts(" ");
        for (size_t j = 0; j < 16 && i + j < size; j++) {
            uint8_t c = buf[i + j];
            vga_putchar((c >= 32 && c <= 126) ? (char)c : '.');
        }
        vga_puts("\n");
        if (i + 16 < size && ((i / 16) % 16) == 15) {
            /* pause not implemented; keep simple */
        }
    }
}
void cmd_diskinfo(void) {
    vga_set_color(COLOR_LCYAN, COLOR_BLACK);
    vga_puts("Storage:\n");
    vga_set_color(COLOR_WHITE, COLOR_BLACK);
    vga_puts("  ATA primary master: ");
    if (ata_is_present()) {
        vga_set_color(COLOR_LGREEN, COLOR_BLACK);
        vga_puts("present (PIO, read-only)\n");
    } else {
        vga_set_color(COLOR_YELLOW, COLOR_BLACK);
        vga_puts("not detected\n");
    }
    vga_set_color(COLOR_WHITE, COLOR_BLACK);
    vga_puts("  RAM disk:           active (64 blocks x 512B)\n");
}
void cmd_fcheck(void) {
    vga_set_color(COLOR_LCYAN, COLOR_BLACK);
    vga_puts("Filesystem check:\n");
    vga_set_color(COLOR_WHITE, COLOR_BLACK);

    vga_puts("  /        -> RAMFS (rw, in-memory)\n");
    vga_puts("  /fat     -> FAT32 (");
    if (fat32_is_ready()) {
        vga_set_color(COLOR_LGREEN, COLOR_BLACK);
        vga_puts("mounted, rw");
        vga_set_color(COLOR_WHITE, COLOR_BLACK);
        vga_puts(")\n");
    } else {
        vga_set_color(COLOR_YELLOW, COLOR_BLACK);
        vga_puts("not mounted");
        vga_set_color(COLOR_WHITE, COLOR_BLACK);
        vga_puts(")\n");
    }
    vga_puts("  /initrd  -> INITRD (ro, ");
    vga_puts(initrd_is_ready() ? "loaded)\n" : "not loaded)\n");

    vga_set_color(COLOR_DGRAY, COLOR_BLACK);
    vga_puts("  disk: ATA PIO + 1024MB image support\n");
    vga_set_color(COLOR_WHITE, COLOR_BLACK);
}