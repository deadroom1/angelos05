#include "shell.h"
#include "../drivers/vga.h"
#include "../drivers/keyboard.h"
#include "../commands/sys_cmd.h"
#include "../config/config.h"
#include "../utils/string.h"
#include "../kernel/usermode.h"

#define CMD_BUF 128
#define HISTORY_MAX 16

static char history[HISTORY_MAX][CMD_BUF];
static int history_count = 0;
static int history_start = 0; /* oldest */

static void history_push(const char *cmd) {
    if (!cmd || cmd[0] == 0) return;
    /* avoid duplicate consecutive */
    if (history_count > 0) {
        int last = (history_start + history_count - 1) % HISTORY_MAX;
        if (strcmp(history[last], cmd) == 0) return;
    }
    int idx;
    if (history_count < HISTORY_MAX) {
        idx = (history_start + history_count) % HISTORY_MAX;
        history_count++;
    } else {
        idx = history_start;
        history_start = (history_start + 1) % HISTORY_MAX;
    }
    strncpy(history[idx], cmd, CMD_BUF - 1);
    history[idx][CMD_BUF - 1] = 0;
}

static const char *history_get(int offset_from_oldest) {
    if (offset_from_oldest < 0 || offset_from_oldest >= history_count) return NULL;
    return history[(history_start + offset_from_oldest) % HISTORY_MAX];
}

static void shell_prompt(void) {
    const char *cwd = cmd_get_current_dir();
    vga_set_color(COLOR_LGREEN, COLOR_BLACK);
    vga_puts("metro");
    vga_set_color(COLOR_DGRAY, COLOR_BLACK);
    vga_puts("@");
    vga_set_color(COLOR_LCYAN, COLOR_BLACK);
    vga_puts("deadroom");
    vga_set_color(COLOR_WHITE, COLOR_BLACK);
    vga_puts(":");
    vga_set_color(COLOR_YELLOW, COLOR_BLACK);
    vga_puts(cwd);
    vga_set_color(COLOR_LGREEN, COLOR_BLACK);
    vga_puts(" $ ");
    vga_set_color(COLOR_WHITE, COLOR_BLACK);
}

static void print_line(const char *text, vga_color_t fg) {
    vga_set_color(fg, COLOR_BLACK);
    vga_puts(text);
}

static void shell_header(void) {
    vga_clear();

    print_line("+------------------------------------------------------------------+\n", COLOR_DGRAY);
    print_line("|", COLOR_DGRAY);
    print_line("  METRO-OS :: DEADROOM TERMINAL                                  ", COLOR_LGREEN);
    print_line("|\n", COLOR_DGRAY);
    print_line("|", COLOR_DGRAY);
    print_line("  AngelOS " METRO_OS_BUILD_ID "  |  Metro-OS v1.0 D34DR00M-2                ", COLOR_LCYAN);
    print_line("|\n", COLOR_DGRAY);
    print_line("+------------------------------------------------------------------+\n", COLOR_DGRAY);

    print_line("[", COLOR_DGRAY);
    print_line("OK", COLOR_LGREEN);
    print_line("] ", COLOR_DGRAY);
    print_line("kernel online   ", COLOR_WHITE);
    print_line("[", COLOR_DGRAY);
    print_line("OK", COLOR_LGREEN);
    print_line("] ", COLOR_DGRAY);
    print_line("vga/keyboard ready   ", COLOR_WHITE);
    print_line("[", COLOR_DGRAY);
    print_line("OK", COLOR_LGREEN);
    print_line("] ", COLOR_DGRAY);
    print_line("terminal ready\n", COLOR_WHITE);

    print_line("type ", COLOR_DGRAY);
    print_line("help", COLOR_YELLOW);
    print_line(" for commands, ", COLOR_DGRAY);
    print_line("clear", COLOR_YELLOW);
    print_line(" to refresh, ", COLOR_DGRAY);
    print_line("esc", COLOR_YELLOW);
    print_line(" to return to desktop.\n\n", COLOR_DGRAY);

    vga_set_color(COLOR_WHITE, COLOR_BLACK);
}

static void shell_help(void) {
    vga_set_color(COLOR_LCYAN, COLOR_BLACK);
    vga_puts("Commands:\n");
    vga_set_color(COLOR_WHITE, COLOR_BLACK);
    vga_puts("  help                 show this help menu\n");
    vga_puts("  cls / clear          clear the screen\n");
    vga_puts("  ls / dir / ll        list directory\n");
    vga_puts("  cd <dir>             change directory\n");
    vga_puts("  pwd                  show current directory\n");
    vga_puts("  cat <file>           show file contents\n");
    vga_puts("  touch <file>         create file\n");
    vga_puts("  write <text> <file>  write text into file\n");
    vga_puts("  mkdir <dir>          create directory\n");
    vga_puts("  rm <file>            remove file\n");
    vga_puts("  rmdir <dir>          remove empty directory\n");
    vga_puts("  hexdump <file>       hex view of file\n");
    vga_puts("  mount                show mounted filesystems\n");
    vga_puts("  diskinfo             show disk/ata info\n");
    vga_puts("  fcheck               show filesystem types\n");
    vga_puts("  elfinfo <file>       show ELF32 info\n");
    vga_puts("  elfload <file>       load ELF32 into buffer (safe)\n");
    vga_puts("  run <file> [args]    load and run an ELF from C:\n");
    vga_puts("  mem / cpuinfo        system info\n");
    vga_puts("  time / uptime        time info\n");
    vga_puts("  ps                   process status\n");
    vga_puts("  beep [f] [ms]        PC speaker beep\n");
    vga_puts("  echo <text>          print text\n");
    vga_puts("  banner <text>        banner\n");
    vga_puts("  countdown <n>        countdown\n");
    vga_puts("  history              show command history\n");
    vga_puts("  syscalls             show syscall interface\n");
    vga_puts("  ver                  version\n");
    vga_puts("  restart / shutdown   reboot / halt\n");
    vga_puts("  ESC                  return to desktop\n");
}

static void cmd_history_print(void) {
    if (history_count == 0) {
        vga_puts("(history empty)\n");
        return;
    }
    for (int i = 0; i < history_count; i++) {
        const char *h = history_get(i);
        /* print index */
        char n[8];
        int v = i + 1;
        int p = 0;
        if (v == 0) n[p++] = '0';
        else {
            char tmp[8]; int t = 0;
            while (v > 0 && t < 8) { tmp[t++] = '0' + (v % 10); v /= 10; }
            while (t-- > 0) n[p++] = tmp[t];
        }
        n[p] = 0;
        vga_set_color(COLOR_DGRAY, COLOR_BLACK);
        vga_puts("  "); vga_puts(n); vga_puts("  ");
        vga_set_color(COLOR_WHITE, COLOR_BLACK);
        vga_puts(h); vga_puts("\n");
    }
}

static void clear_line_buffer(char *buf, int *pos) {
    while (*pos > 0) {
        (*pos)--;
        vga_putchar('\b');
    }
    buf[0] = 0;
}

static void set_line_buffer(char *buf, int *pos, const char *text) {
    clear_line_buffer(buf, pos);
    if (!text) return;
    while (text[*pos] && *pos < CMD_BUF - 1) {
        buf[*pos] = text[*pos];
        vga_putchar(buf[*pos]);
        (*pos)++;
    }
    buf[*pos] = 0;
}

static void shell_syscalls(void) {
    vga_set_color(COLOR_LCYAN, COLOR_BLACK);
    vga_puts("AngelOS syscall interface (int 0x80)\n");
    vga_set_color(COLOR_WHITE, COLOR_BLACK);
    vga_puts("  SYS_WRITE       0  write bounded text output\n");
    vga_puts("  SYS_EXIT        1  terminate user task\n");
    vga_puts("  SYS_UPTIME      2  read uptime ticks/seconds\n");
    vga_puts("  SYS_OPEN        3  open a file\n");
    vga_puts("  SYS_READ        4  read from file\n");
    vga_puts("  SYS_WRITE_FILE  5  write to file\n");
    vga_puts("  SYS_CLOSE       6  close file handle\n");
}

static void shell_run_program(const char *arguments) {
    static char command_line[64];
    char *tokens[4];
    int count = 0;

    if (!arguments || !arguments[0]) {
        vga_set_color(COLOR_LRED, COLOR_BLACK);
        vga_puts("Usage: run <file> [args]\n");
        vga_set_color(COLOR_WHITE, COLOR_BLACK);
        return;
    }

    strncpy(command_line, arguments, sizeof(command_line) - 1);
    command_line[sizeof(command_line) - 1] = 0;

    char *cursor = command_line;
    while (*cursor && count < 4) {
        while (*cursor == ' ') cursor++;
        if (!*cursor) break;
        tokens[count++] = cursor;
        while (*cursor && *cursor != ' ') cursor++;
        if (*cursor) *cursor++ = 0;
    }

    if (count == 0) return;

    int slot = usermode_exec(tokens[0], count, tokens);
    if (slot < 0) {
        vga_set_color(COLOR_LRED, COLOR_BLACK);
        if (slot == -2) vga_puts("run: file not found or empty\n");
        else if (slot == -3) vga_puts("run: AngelFS is not available\n");
        else if (slot == -4) vga_puts("run: not a loadable i386 ELF\n");
        else vga_puts("run: out of page directories, frames or task slots\n");
        vga_set_color(COLOR_WHITE, COLOR_BLACK);
        return;
    }

    vga_set_color(COLOR_LGREEN, COLOR_BLACK);
    vga_puts("started ");
    vga_puts(tokens[0]);
    vga_putchar('\n');
    vga_set_color(COLOR_WHITE, COLOR_BLACK);
}

static void run_command(char *buf) {
    int len = (int)strlen(buf);
    while (len > 0 && buf[len - 1] == ' ') {
        buf[--len] = 0;
    }
    if (len == 0) {
        return;
    }

    if (strcmp(buf, "help") == 0) {
        shell_help();
    } else if (strcmp(buf, "cls") == 0 || strcmp(buf, "clear") == 0) {
        shell_header();
    } else if (strcmp(buf, "mem") == 0) {
        cmd_mem();
    } else if (strcmp(buf, "time") == 0 || strcmp(buf, "date") == 0) {
        cmd_time();
    } else if (strcmp(buf, "uptime") == 0) {
        cmd_uptime();
    } else if (strcmp(buf, "cpuinfo") == 0) {
        cmd_cpuinfo();
    } else if (strcmp(buf, "shutdown") == 0) {
        cmd_shutdown();
    } else if (strcmp(buf, "dir") == 0 || strcmp(buf, "ls") == 0 || strcmp(buf, "ll") == 0 || strcmp(buf, "ls -l") == 0) {
        cmd_dir();
    } else if (strncmp(buf, "cd ", 3) == 0) {
        cmd_cd(buf + 3);
    } else if (strcmp(buf, "cd") == 0) {
        cmd_cd(NULL);
    } else if (strcmp(buf, "pwd") == 0 || strcmp(buf, "cmdlocate") == 0) {
        cmd_locate();
    } else if (strncmp(buf, "cat ", 4) == 0) {
        cmd_cat(buf + 4);
    } else if (strncmp(buf, "echo ", 5) == 0) {
        cmd_echo(buf + 5);
    } else if (strcmp(buf, "echo") == 0) {
        cmd_echo("");
    } else if (strncmp(buf, "touch ", 6) == 0) {
        cmd_touch(buf + 6);
    } else if (strncmp(buf, "write ", 6) == 0) {
        cmd_write(buf + 6);
    } else if (strncmp(buf, "mkdir ", 6) == 0) {
        cmd_mkdir(buf + 6);
    } else if (strncmp(buf, "rmdir ", 6) == 0) {
        cmd_rmdir(buf + 6);
    } else if (strncmp(buf, "rm ", 3) == 0) {
        cmd_rm(buf + 3);
    } else if (strcmp(buf, "ps") == 0) {
        cmd_ps();
    } else if (strncmp(buf, "countdown ", 10) == 0) {
        cmd_countdown(buf + 10);
    } else if (strncmp(buf, "banner ", 7) == 0) {
        cmd_banner(buf + 7);
    } else if (strcmp(buf, "restart") == 0) {
        cmd_restart();
    } else if (strcmp(buf, "ver") == 0) {
        vga_set_color(COLOR_LCYAN, COLOR_BLACK);
        vga_puts("AngelOS " METRO_OS_BUILD_ID " (" METRO_OS_NAME " v" METRO_OS_VERSION ")\n");
        vga_puts("Kernel: Metro-OS Version 1.0 codename: D34DR00M-2\n");
        vga_set_color(COLOR_WHITE, COLOR_BLACK);
    } else if (strcmp(buf, "mount") == 0) {
        cmd_mount();
    } else if (strcmp(buf, "fcheck") == 0) {
        cmd_fcheck();
    } else if (strcmp(buf, "diskinfo") == 0) {
        cmd_diskinfo();
    } else if (strncmp(buf, "hexdump ", 8) == 0) {
        cmd_hexdump(buf + 8);
    } else if (strcmp(buf, "beep") == 0) {
        cmd_beep(NULL);
    } else if (strncmp(buf, "beep ", 5) == 0) {
        cmd_beep(buf + 5);
    } else if (strncmp(buf, "elfinfo ", 8) == 0) {
        cmd_elfinfo(buf + 8);
    } else if (strncmp(buf, "elfload ", 8) == 0) {
        cmd_elfload(buf + 8);
    } else if (strncmp(buf, "run ", 4) == 0) {
        shell_run_program(buf + 4);
    } else if (strcmp(buf, "syscalls") == 0) {
        shell_syscalls();
    } else if (strcmp(buf, "history") == 0) {
        cmd_history_print();
    } else if (strncmp(buf, "copy ", 5) == 0) {
        cmd_copy(buf + 5);
    } else {
        vga_set_color(COLOR_LRED, COLOR_BLACK);
        vga_puts("[err] unknown command: ");
        vga_set_color(COLOR_WHITE, COLOR_BLACK);
        vga_puts(buf);
        vga_putchar('\n');
        vga_set_color(COLOR_DGRAY, COLOR_BLACK);
        vga_puts("hint: type 'help'\n");
        vga_set_color(COLOR_WHITE, COLOR_BLACK);
    }
}

void shell_run(void) {
    shell_header();

    char buf[CMD_BUF];
    int pos = 0;
    int hist_pos = history_count;
    buf[0] = 0;

    shell_prompt();

    while (1) {
        char c = keyboard_getchar();
        if (!c) continue;

        if (c == '\033') {
            /* ESC returns to desktop when terminal is opened from UI */
            return;
        }

        if (c == '\n') {
            vga_putchar('\n');
            buf[pos] = 0;
            history_push(buf);
            run_command(buf);
            pos = 0;
            buf[0] = 0;
            hist_pos = history_count;
            shell_prompt();
        } else if (c == '\b') {
            if (pos > 0) {
                pos--;
                buf[pos] = 0;
                vga_putchar('\b');
            }
        } else if (c == KEY_UP) {
            if (history_count > 0 && hist_pos > 0) {
                hist_pos--;
                const char *h = history_get(hist_pos);
                set_line_buffer(buf, &pos, h ? h : "");
            }
        } else if (c == KEY_DOWN) {
            if (history_count > 0 && hist_pos < history_count) {
                hist_pos++;
                if (hist_pos == history_count) {
                    set_line_buffer(buf, &pos, "");
                } else {
                    const char *h = history_get(hist_pos);
                    set_line_buffer(buf, &pos, h ? h : "");
                }
            } else {
                set_line_buffer(buf, &pos, "");
            }
        } else if (c >= 32 && c < 127) {
            if (pos < CMD_BUF - 1) {
                buf[pos++] = c;
                buf[pos] = 0;
                vga_putchar(c);
            }
        }
        /* ignore other special keys */
    }
}
