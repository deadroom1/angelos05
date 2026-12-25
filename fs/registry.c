#include "registry.h"
#include "iso9660.h"
#include "inode.h"
#include "../utils/string.h"
#include "../utils/log.h"
#include "../utils/printf.h"
#include "../config/config.h"

/* A .rgs file is small plain text; one ISO sector plus change covers it. */
#define REGISTRY_SEED_SIZE 2048
#define REGISTRY_READ_SIZE 4096

static char registry_seed_buffer[REGISTRY_SEED_SIZE];
static char registry_read_buffer[REGISTRY_READ_SIZE];

const char *registry_system_path(void) {
    if (fs_get_type() == FS_TYPE_FAT32) return "/registry/SYSTEM.RGS";
    return REGISTRY_SYSTEM_PATH;
}

const char *registry_user_path(void) {
    if (fs_get_type() == FS_TYPE_FAT32) return "/registry/USER.RGS";
    return REGISTRY_USER_PATH;
}

static int reg_streq_nocase(const char *a, const char *b) {
    while (*a && *b) {
        char ca = *a; char cb = *b;
        if (ca >= 'A' && ca <= 'Z') ca = (char)(ca - 'A' + 'a');
        if (cb >= 'A' && cb <= 'Z') cb = (char)(cb - 'A' + 'a');
        if (ca != cb) return 0;
        a++; b++;
    }
    return *a == 0 && *b == 0;
}

static void reg_trim(char *s) {
    /* trim leading */
    size_t i = 0; while (s[i] == ' ' || s[i] == '\t' || s[i] == '\r') i++;
    if (i > 0) {
        size_t j = 0; while (s[i]) s[j++] = s[i++]; s[j] = 0;
    }
    /* trim trailing */
    size_t len = strlen(s);
    while (len > 0 && (s[len-1] == ' ' || s[len-1] == '\t' || s[len-1] == '\r' || s[len-1] == '\n')) {
        s[len-1] = 0; len--;
    }
}

static int reg_parse_line(char *line, char *section_out, uint32_t section_out_sz,
                          char *key_out, uint32_t key_out_sz,
                          char *value_out, uint32_t value_out_sz,
                          int *section_changed) {
    reg_trim(line);
    if (section_changed) *section_changed = 0;
    if (line[0] == 0 || line[0] == ';' || line[0] == '#') return 0;
    uint32_t len = (uint32_t)strlen(line);
    if (line[0] == '[' && line[len-1] == ']') {
        uint32_t n = len - 2;
        if (n >= section_out_sz) n = section_out_sz - 1;
        memcpy(section_out, line + 1, n);
        section_out[n] = 0;
        if (section_changed) *section_changed = 1;
        return 0;
    }
    char *eq = (char *)0;
    for (uint32_t i = 0; line[i]; i++) { if (line[i] == '=') { eq = &line[i]; break; } }
    if (!eq) return 0;
    *eq = 0;
    char *k = line;
    char *v = eq + 1;
    reg_trim(k); reg_trim(v);
    strncpy(key_out, k, key_out_sz - 1); key_out[key_out_sz - 1] = 0;
    strncpy(value_out, v, value_out_sz - 1); value_out[value_out_sz - 1] = 0;
    return (key_out[0] != 0);
}

static int registry_get_value_from_buffer(const char *buf, const char *section, const char *key,
                                          char *out, uint32_t out_size) {
    if (!buf || !section || !key || !out || out_size == 0) return 0;
    out[0] = 0;
    char current_section[48] = "";
    char line[160];
    uint32_t line_len = 0;
    char keybuf[64];
    char valbuf[96];
    int section_changed = 0;

    for (uint32_t i = 0; ; i++) {
        char c = buf[i];
        int end = (c == 0 || c == '\n');
        if (!end) {
            if (line_len + 1 < sizeof(line)) line[line_len++] = c;
        }
        if (end) {
            line[line_len] = 0;
            line_len = 0;
            char line_copy[160];
            strncpy(line_copy, line, sizeof(line_copy)-1); line_copy[sizeof(line_copy)-1] = 0;
            keybuf[0] = 0; valbuf[0] = 0; section_changed = 0;
            if (reg_parse_line(line_copy, current_section, sizeof(current_section), keybuf, sizeof(keybuf), valbuf, sizeof(valbuf), &section_changed)) {
                if (reg_streq_nocase(current_section, section) && reg_streq_nocase(keybuf, key)) {
                    strncpy(out, valbuf, out_size - 1);
                    out[out_size - 1] = 0;
                    return 1;
                }
            }
            if (c == 0) break;
        }
    }
    return 0;
}

static int registry_seed_one(const char *cd_name, const char *volume_path,
                             int refresh) {
    size_t size = 0;

    if (!iso9660_read_file(cd_name, registry_seed_buffer,
                           sizeof(registry_seed_buffer), &size)) {
        return 0;
    }
    if (size == 0) return 0;

    /* Keep whatever the user already has unless this file is refreshed. */
    if (!refresh && fs_exists(volume_path)) return 0;

    if (fs_exists(volume_path)) {
        return fs_write_file(volume_path, registry_seed_buffer, size);
    }
    if (!fs_create_file(volume_path, "")) {
        /* try write anyway */
    }
    return fs_write_file(volume_path, registry_seed_buffer, size);
}

int registry_seed_from_cd(void) {
    /* iso9660_read_file matches names case-insensitively, so the CD names do
       not have to match the volume names exactly. */
    if (!iso9660_available()) return 0;
    if (!fs_exists("/")) return 0;

    int fat32 = (fs_get_type() == FS_TYPE_FAT32);
    int written = 0;

    if (fat32) {
        if (!fs_exists("/registry")) fs_create_dir("/registry");
    }

    const char *sys_path = fat32 ? "/registry/SYSTEM.RGS" : REGISTRY_SYSTEM_PATH;
    const char *usr_path = fat32 ? "/registry/USER.RGS" : REGISTRY_USER_PATH;

    if (registry_seed_one(REGISTRY_SYSTEM_PATH, sys_path, 1)) written++;
    if (registry_seed_one(REGISTRY_USER_PATH, usr_path, 0)) written++;
    return written;
}

int registry_get_value(const char *path, const char *section, const char *key,
                       char *out, uint32_t out_size) {
    if (!path || !out || out_size == 0) return 0;
    out[0] = 0;
    size_t size = 0;
    if (!fs_read_file(path, registry_read_buffer, sizeof(registry_read_buffer) - 1, &size)) {
        return 0;
    }
    registry_read_buffer[size] = 0;
    return registry_get_value_from_buffer(registry_read_buffer, section, key, out, out_size);
}

int registry_get_bool(const char *path, const char *section, const char *key,
                      int default_value) {
    char val[32];
    if (!registry_get_value(path, section, key, val, sizeof(val))) return default_value;
    if (reg_streq_nocase(val, "1") || reg_streq_nocase(val, "true") || reg_streq_nocase(val, "on") || reg_streq_nocase(val, "yes")) return 1;
    if (reg_streq_nocase(val, "0") || reg_streq_nocase(val, "false") || reg_streq_nocase(val, "off") || reg_streq_nocase(val, "no")) return 0;
    return default_value;
}

uint32_t registry_get_uint(const char *path, const char *section, const char *key,
                           uint32_t default_value) {
    char val[32];
    if (!registry_get_value(path, section, key, val, sizeof(val))) return default_value;
    uint32_t n = 0;
    int any = 0;
    for (int i = 0; val[i]; i++) {
        if (val[i] < '0' || val[i] > '9') break;
        n = n * 10u + (uint32_t)(val[i] - '0');
        any = 1;
    }
    return any ? n : default_value;
}

void registry_apply_system(void) {
    const char *path = registry_system_path();
    char val[64];
    if (!fs_exists(path)) {
        log_info("registry: system.rgs not found");
        return;
    }
    log_info("registry: loading SYSTEM.RGS");

    if (registry_get_value(path, "RGS:OS_INFO", "os_name", val, sizeof(val))) {
        log_info("registry: os_name loaded");
    }
    if (registry_get_value(path, "RGS:OS_INFO", "codename", val, sizeof(val))) {
        /* codename is informational */
    }
    if (registry_get_value(path, "RGS:DRIVERS", "sound_driver", val, sizeof(val))) {
        if (reg_streq_nocase(val, "adlib")) log_info("registry: sound_driver=adlib");
        else log_info("registry: sound_driver set");
    }
    if (registry_get_value(path, "RGS:FILESYSTEM", "fs_type", val, sizeof(val))) {
        log_info("registry: fs_type tag loaded");
    }
}
