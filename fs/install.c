#include "install.h"
#include "disk.h"
#include "inode.h"
#include "iso9660.h"
#include "registry.h"
#include "../utils/string.h"
#include "../drivers/vga.h"
#include "../arch/i386/timer.h"
#include "../utils/log.h"

/* Set by the kernel while the format dialog is on screen: every trace line
 * then pauses briefly so even a fast crash leaves its phase readable. */
int boot_trace_delay = 0;

/* PCem has no serial console: the trace on rows 16/17 (just below the format
 * dialog window) shows which CD file is copied and which side of the copy
 * (CD read / HDD write) is running, so a crash during the install is pinned
 * to the exact operation by the last lines still on screen. */
void install_trace_at(int row, const char *action, const char *name) {
    char line[41];
    size_t index = 0;
    while (*action && index < sizeof(line) - 1) line[index++] = *action++;
    if (name && *name) {
        if (index < sizeof(line) - 1) line[index++] = ' ';
        while (*name && index < sizeof(line) - 1) line[index++] = *name++;
    }
    while (index < sizeof(line) - 1) line[index++] = ' ';
    line[index] = 0;
    vga_set_color(COLOR_BLACK, COLOR_WHITE);
    vga_puts_at(0, row, line);
    if (boot_trace_delay > 0) timer_sleep((uint32_t)boot_trace_delay);
}

static void install_trace(const char *name) {
    install_trace_at(17, "cd:", name);
}

/* Every failed step is recorded here so the boot can report exactly which
 * file could not be installed (PCem has no serial log to fall back on). */
#define INSTALL_REPORT_SIZE 512u

static char install_report[INSTALL_REPORT_SIZE];

static void install_append(char *out, size_t cap, size_t *used,
                           const char *text) {
    while (*text && *used + 1 < cap) out[(*used)++] = *text++;
}

static void install_put_u32(char *out, size_t cap, uint32_t value) {
    char digits[10];
    int count = 0;
    do {
        digits[count++] = (char)('0' + (value % 10u));
        value /= 10u;
    } while (value != 0 && count < (int)sizeof(digits));
    size_t index = 0;
    while (count > 0 && index + 1 < cap) out[index++] = digits[--count];
    out[index] = 0;
}

static void install_put_hex(char *out, uint8_t value) {
    static const char digits[] = "0123456789ABCDEF";
    out[0] = digits[(value >> 4) & 0x0Fu];
    out[1] = digits[value & 0x0Fu];
    out[2] = 0;
}

void install_record_failure(const char *action, const char *name,
                            const char *detail) {
    install_trace_at(16, action, name);
    log_info(action);
    if (name && name[0]) log_info(name);
    if (detail && detail[0]) log_info(detail);

    size_t used = strlen(install_report);
    if (used == 0) {
        /* First failure: note how big a disk the emulator reports, so a
           layout difference (PCem vs QEMU) is visible in the report. */
        char number[12];
        install_append(install_report, INSTALL_REPORT_SIZE, &used, "disk=");
        install_put_u32(number, sizeof(number), fs_disk_block_count());
        install_append(install_report, INSTALL_REPORT_SIZE, &used, number);
        install_append(install_report, INSTALL_REPORT_SIZE, &used, "; ");
    }
    const char *parts[5] = {action, " ", name ? name : "", " ",
                            detail ? detail : ""};
    for (int part = 0; part < 5; part++) {
        install_append(install_report, INSTALL_REPORT_SIZE, &used,
                       parts[part]);
    }
    install_append(install_report, INSTALL_REPORT_SIZE, &used, "; ");
}

const char *install_failure_report(void) {
    return install_report[0] ? install_report : (const char *)0;
}

/* Large enough for the biggest payload on the CD (the settings program).
 * iso9660_read_file() reports one byte less than the buffer as a size, so
 * a file that would not fit is refused instead of silently truncated. */
#define INSTALL_SEED_SIZE 32768u

static char install_buffer[INSTALL_SEED_SIZE];

enum {
    /* User data: created once, never overwritten afterwards. */
    INSTALL_KEEP_USER,
    /* Programs: refreshed whenever the CD carries a newer copy. */
    INSTALL_REFRESH
};

/* Does the volume already hold exactly this content? Compared block by
 * block so an ELF (full of NUL bytes) is handled like any other file.
 * On a mismatch the reason is put into detail:
 *   "size A/B"     the recorded size is wrong (metadata problem)
 *   "rderr@N"      reading the volume failed at byte N
 *   "diff@N e=XX g=XXXXXXXX" the bytes differ - e is what should be there,
 *                  g is what came back: all 00 means the write never
 *                  landed, recognisable content means another sector was
 *                  read. */
static const char *install_mismatch(const char *path, const char *data,
                                    size_t size, char *detail, size_t cap) {
    uint32_t existing = 0;
    size_t used = 0;
    detail[0] = 0;

    if (!fs_file_size(path, &existing)) {
        install_append(detail, cap, &used, "no size");
        return detail;
    }
    if (existing != (uint32_t)size) {
        char left[12], right[12];
        install_put_u32(left, sizeof(left), existing);
        install_put_u32(right, sizeof(right), (uint32_t)size);
        install_append(detail, cap, &used, "size ");
        install_append(detail, cap, &used, left);
        install_append(detail, cap, &used, "/");
        install_append(detail, cap, &used, right);
        return detail;
    }

    char chunk[FS_DISK_BLOCK_SIZE];
    uint32_t offset = 0;
    while (offset < size) {
        size_t want = size - offset;
        if (want > sizeof(chunk)) want = sizeof(chunk);
        size_t got = 0;
        if (!fs_read_range(path, offset, chunk, want, &got) || got != want) {
            char number[12];
            install_put_u32(number, sizeof(number), offset);
            install_append(detail, cap, &used, "rderr@");
            install_append(detail, cap, &used, number);
            return detail;
        }
        for (size_t inner = 0; inner < got; inner++) {
            if (chunk[inner] == data[offset + inner]) continue;
            char number[12], hex[4];
            size_t take = got - inner;
            if (take > 4) take = 4;
            install_put_u32(number, sizeof(number),
                            offset + (uint32_t)inner);
            install_append(detail, cap, &used, "diff@");
            install_append(detail, cap, &used, number);
            install_append(detail, cap, &used, " e=");
            install_put_hex(hex, (uint8_t)data[offset + inner]);
            install_append(detail, cap, &used, hex);
            install_append(detail, cap, &used, " g=");
            for (size_t byte = 0; byte < take; byte++) {
                install_put_hex(hex, (uint8_t)chunk[inner + byte]);
                install_append(detail, cap, &used, hex);
            }
            return detail;
        }
        offset += (uint32_t)got;
    }
    return (const char *)0;
}

/* Reads the file back after it was written and records the exact reason
 * when it does not match, prefixed with the volume block it lives in.
 * Returns 1 when the copy really is on the volume. */
int install_verify_file(const char *volume_path, const char *data,
                        size_t size) {
    char why[56];
    const char *reason = install_mismatch(volume_path, data, size, why,
                                          sizeof(why));
    if (!reason) return 1;

    char detail[72];
    size_t used = 0;
    detail[0] = 0;
    uint32_t block = 0;
    if (fs_file_block(volume_path, &block)) {
        char number[12];
        install_put_u32(number, sizeof(number), block);
        install_append(detail, sizeof(detail), &used, "blk=");
        install_append(detail, sizeof(detail), &used, number);
        install_append(detail, sizeof(detail), &used, " ");
    }
    install_append(detail, sizeof(detail), &used, why);
    install_record_failure("FAIL verify", volume_path, detail);
    return 0;
}

static int install_seed_one(const char *cd_name, const char *volume_path,
                            int policy) {
    size_t size = 0;

    install_trace_at(16, "read", cd_name);
    if (!iso9660_read_file(cd_name, install_buffer, sizeof(install_buffer),
                           &size)) {
        install_record_failure("FAIL read", cd_name, (const char *)0);
        return 0;
    }
    if (size == 0) {
        install_record_failure("FAIL empty", cd_name, (const char *)0);
        return 0;
    }
    if (size >= sizeof(install_buffer) - 1) {
        install_record_failure("FAIL too big", cd_name, (const char *)0);
        return 0; /* would be truncated */
    }

    if (fs_exists(volume_path)) {
        char why[56];
        if (policy == INSTALL_KEEP_USER) return 0;
        /* Already identical? Then there is nothing to copy. */
        if (!install_mismatch(volume_path, install_buffer, size, why,
                              sizeof(why))) return 0;
        install_trace_at(16, "write", volume_path);
        if (!fs_write_file(volume_path, install_buffer, size)) {
            install_record_failure("FAIL write", volume_path, (const char *)0);
            return 0;
        }
    } else {
        install_trace_at(16, "write", volume_path);
        if (!fs_create_file_data(volume_path, install_buffer, size)) {
            install_record_failure("FAIL write", volume_path, (const char *)0);
            return 0;
        }
    }

    /* Read the file back: a copy that does not survive the round trip is a
       failed install, not a silent success (this is how a corrupt settings
       program would otherwise slip through). */
    return install_verify_file(volume_path, install_buffer, size);
}

/* Raw drive round trip: a pattern goes into the top sector of the disk, is
 * read back, and the original bytes are restored. It only runs when some
 * file already failed, so the report can tell apart "the drive itself
 * misbehaves" (FAIL HDD roundtrip ...) from "the filesystem wrote the wrong
 * thing" (FAIL verify ... diff@N). */
static void install_disk_roundtrip(void) {
    uint8_t original[FS_DISK_BLOCK_SIZE];
    uint8_t pattern[FS_DISK_BLOCK_SIZE];
    uint8_t check[FS_DISK_BLOCK_SIZE];
    uint32_t blocks = fs_disk_block_count();
    uint32_t bad = 0;
    int have_bad = 0;

    if (blocks == 0) {
        install_record_failure("FAIL", "HDD", "no disk");
        return;
    }
    uint32_t block = blocks - 1;

    if (!fs_disk_read(block, original, FS_DISK_BLOCK_SIZE)) {
        install_record_failure("FAIL", "HDD read", (const char *)0);
        return;
    }
    for (uint32_t index = 0; index < FS_DISK_BLOCK_SIZE; index++) {
        pattern[index] = (uint8_t)(0xA5u ^ index ^ block);
    }
    if (!fs_disk_write(block, pattern, FS_DISK_BLOCK_SIZE)) {
        install_record_failure("FAIL", "HDD write", (const char *)0);
        return;
    }
    if (!fs_disk_read(block, check, FS_DISK_BLOCK_SIZE)) {
        install_record_failure("FAIL", "HDD reread", (const char *)0);
    } else {
        for (uint32_t index = 0; index < FS_DISK_BLOCK_SIZE; index++) {
            if (check[index] != pattern[index]) {
                bad = index;
                have_bad = 1;
                break;
            }
        }
    }
    /* Restore whatever was there before, whatever the outcome was. */
    (void)fs_disk_write(block, original, FS_DISK_BLOCK_SIZE);

    if (have_bad) {
        char detail[72];
        size_t used = 0;
        char number[12], hex[4];
        size_t take = FS_DISK_BLOCK_SIZE - bad;
        if (take > 4) take = 4;
        detail[0] = 0;
        install_append(detail, sizeof(detail), &used, "blk=");
        install_put_u32(number, sizeof(number), block);
        install_append(detail, sizeof(detail), &used, number);
        install_append(detail, sizeof(detail), &used, " diff@");
        install_put_u32(number, sizeof(number), bad);
        install_append(detail, sizeof(detail), &used, number);
        install_append(detail, sizeof(detail), &used, " e=");
        install_put_hex(hex, pattern[bad]);
        install_append(detail, sizeof(detail), &used, hex);
        install_append(detail, sizeof(detail), &used, " g=");
        for (size_t byte = 0; byte < take; byte++) {
            install_put_hex(hex, check[bad + byte]);
            install_append(detail, sizeof(detail), &used, hex);
        }
        install_record_failure("FAIL", "HDD roundtrip", detail);
    } else {
        /* Positive line: when the file failures above are listed, this says
           the raw drive path itself is healthy. */
        install_record_failure("HDD roundtrip", "ok", (const char *)0);
    }
}

static void install_ensure_dir(const char *path) {
    if (!path || !path[0]) return;
    if (fs_exists(path)) return;
    fs_create_dir(path);
}

int install_seed_from_cd(void) {
    install_report[0] = 0;

    if (!iso9660_available()) {
        install_trace("CD not ready");
        install_record_failure("FAIL", "CD not ready", (const char *)0);
        return 0;
    }
    if (!fs_exists("/")) {
        install_trace("no volume");
        install_record_failure("FAIL", "no volume", (const char *)0);
        return 0;
    }

    int fat32 = (fs_get_type() == FS_TYPE_FAT32);
    if (fat32) {
        install_trace("dirs");
        install_ensure_dir("/bin");
        install_ensure_dir("/registry");
        install_ensure_dir("/config");
        install_ensure_dir("/user");
    }

    /* SYSTEM.RGS is refreshed and USER.RGS appears once (see registry.c). */
    install_trace("registry");
    int written = registry_seed_from_cd();

    /* Programs follow the CD so a newer disc updates them in place. */
    install_trace("hello.elf");
    written += install_seed_one("/hello.elf",
                                fat32 ? "/bin/hello.elf" : "/hello.elf",
                                INSTALL_REFRESH);
    install_trace("settings.elf");
    written += install_seed_one("/settings.elf",
                                fat32 ? "/bin/settings.elf" : "/settings.elf",
                                INSTALL_REFRESH);

    /* Default user data is only created when the volume has none yet. */
    install_trace("settings.cfg");
    written += install_seed_one("/settings.cfg",
                                fat32 ? "/config/SETTINGS.CFG" : "/SETTINGS.CFG",
                                INSTALL_KEEP_USER);
    install_trace("notes.txt");
    written += install_seed_one("/notes.txt",
                                fat32 ? "/user/NOTES.TXT" : "/NOTES.TXT",
                                INSTALL_KEEP_USER);
    install_trace("appcfg.rgs");
    written += install_seed_one("/appcfg.rgs",
                                fat32 ? "/registry/appcfg.rgs" : "/appcfg.rgs",
                                INSTALL_KEEP_USER);

    /* FAT32 fallback: also seed legacy root paths so older launchers/config lookups work. */
    if (fat32) {
        install_trace("settings.elf(root)");
        written += install_seed_one("/settings.elf", "/settings.elf", INSTALL_REFRESH);
        install_trace("hello.elf(root)");
        written += install_seed_one("/hello.elf", "/hello.elf", INSTALL_REFRESH);
        install_trace("settings.cfg(root)");
        written += install_seed_one("/settings.cfg", "/SETTINGS.CFG", INSTALL_KEEP_USER);
    }

    /* Something failed: check the raw drive as well, so the report says
       whether the hardware path or the filesystem layer is at fault. */
    if (install_report[0]) install_disk_roundtrip();

    return written;
}
