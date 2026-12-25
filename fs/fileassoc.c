#include "fileassoc.h"
#include "../utils/string.h"

/* Programs live in the userspace apps; declare them with C linkage. */
extern void notepad_run_file(const char *path);
extern void registry_run_file(const char *path);

static const struct {
    const char *extension;
    fileassoc_program_t program;
} fileassoc_table[] = {
    { ".txt", notepad_run_file },
    { ".rgs", registry_run_file },
};

static char lower_ascii(char value) {
    if (value >= 'A' && value <= 'Z') return (char)(value + ('a' - 'A'));
    return value;
}

static int equals_ignore_case(const char *left, const char *right) {
    while (*left && *right) {
        if (lower_ascii(*left) != lower_ascii(*right)) return 0;
        left++;
        right++;
    }
    return *left == 0 && *right == 0;
}

/* Copies the extension (including the dot) of the basename of path into
   out.  Returns 0 when there is no extension. */
static int extension_of(const char *path, char *out, size_t out_size) {
    const char *base = path;
    for (const char *scan = path; *scan; scan++) {
        if (*scan == '/') base = scan + 1;
    }

    const char *dot = NULL;
    for (const char *scan = base; *scan; scan++) {
        if (*scan == '.') dot = scan;
    }
    if (!dot || dot == base) return 0;

    size_t length = 0;
    while (dot[length] && length + 1 < out_size) {
        out[length] = dot[length];
        length++;
    }
    out[length] = 0;
    return 1;
}

int fileassoc_lookup(const char *path, fileassoc_program_t *program) {
    char extension[16];
    if (!path || !program) return 0;
    if (!extension_of(path, extension, sizeof(extension))) return 0;

    for (int index = 0;
         index < (int)(sizeof(fileassoc_table) / sizeof(fileassoc_table[0]));
         index++) {
        if (equals_ignore_case(extension, fileassoc_table[index].extension)) {
            *program = fileassoc_table[index].program;
            return 1;
        }
    }
    return 0;
}
