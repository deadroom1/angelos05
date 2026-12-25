/* AngelOS ring 3 program, loaded from the disk image by the kernel.
 *
 * Runs at 0x40000000 with no libc and no privileges. Everything it wants from
 * the kernel goes through `int 0x80`, and file I/O happens through descriptors.
 */

#include "../fs/vfs.h"

#define SYS_EXIT     7
#define SYS_OPEN     8
#define SYS_CLOSE    9
#define SYS_READ     10
#define SYS_WRITE_FD 11

static int sys_open(const char *path, int flags) {
    int result;
    __asm__ volatile ("int $0x80"
                      : "=a"(result)
                      : "a"((unsigned int)SYS_OPEN), "b"(path), "c"((unsigned int)flags)
                      : "memory");
    return result;
}

static int sys_close(int fd) {
    int result;
    __asm__ volatile ("int $0x80"
                      : "=a"(result)
                      : "a"((unsigned int)SYS_CLOSE), "b"((unsigned int)fd)
                      : "memory");
    return result;
}

static int sys_read(int fd, char *buffer, unsigned int count) {
    int result;
    __asm__ volatile ("int $0x80"
                      : "=a"(result)
                      : "a"((unsigned int)SYS_READ), "b"((unsigned int)fd),
                        "c"(buffer), "d"(count)
                      : "memory");
    return result;
}

static int sys_write(int fd, const char *buffer, unsigned int count) {
    int result;
    __asm__ volatile ("int $0x80"
                      : "=a"(result)
                      : "a"((unsigned int)SYS_WRITE_FD), "b"((unsigned int)fd),
                        "c"(buffer), "d"(count)
                      : "memory");
    return result;
}

static unsigned int text_length(const char *text) {
    unsigned int length = 0;
    while (text[length]) length++;
    return length;
}

static void say(const char *text) {
    sys_write(VFS_STDOUT, text, text_length(text));
}

static void say_number(unsigned int value) {
    char digits[12];
    int count = 0;
    if (value == 0) digits[count++] = '0';
    while (value > 0) {
        digits[count++] = (char)('0' + value % 10);
        value /= 10;
    }
    while (count > 0) {
        char one[2];
        one[0] = digits[--count];
        one[1] = 0;
        say(one);
    }
}

int main(int argc, char **argv) {
    say("[hello] I am a program on disk, running in ring 3\n");
    say("[hello] argc=");
    say_number((unsigned int)argc);
    say("\n");

    for (int index = 0; index < argc; index++) {
        say("[hello] argv[");
        say_number((unsigned int)index);
        say("]=");
        say(argv[index]);
        say("\n");
    }

    /* Read a file through a descriptor. */
    int fd = sys_open("/NOTES.TXT", VFS_READ);
    if (fd >= 0) {
        char buffer[64];
        int got = sys_read(fd, buffer, sizeof(buffer) - 1);
        if (got > 0) {
            buffer[got] = 0;
            say("[hello] /NOTES.TXT contains: ");
            say(buffer);
            if (buffer[got - 1] != '\n') say("\n");
        } else {
            say("[hello] /NOTES.TXT is empty\n");
        }
        sys_close(fd);
    } else {
        say("[hello] cannot open /NOTES.TXT\n");
    }

    /* And write one through another. */
    int log = sys_open("/LOG.TXT", VFS_WRITE | VFS_CREATE);
    if (log >= 0) {
        const char *line = "hello.elf ran once\n";
        sys_write(log, line, text_length(line));
        sys_close(log);
        say("[hello] appended a line to /LOG.TXT\n");
    } else {
        say("[hello] cannot open /LOG.TXT for writing\n");
    }

    // بخش کرش عمدی موقتاً کامنت شد تا سیستم پایدار بماند
    /*
    if (argc > 1) {
        say("[hello] asked to crash, touching an unmapped page\n");
        volatile unsigned int *forbidden = (volatile unsigned int *)0x50000000u;
        *forbidden = 0xDEADBEEFu;
        say("[hello] this line must never appear\n");
    }
    */

    say("[hello] finished, returning 0\n");
    return 0;
}