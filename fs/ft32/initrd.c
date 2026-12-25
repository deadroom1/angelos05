#include "initrd.h"
#include "../../utils/string.h"

#define INITRD_MAGIC 0x494E5254u
#define INITRD_VERSION 1u
#define INITRD_MAX_FILES 32u

typedef struct {
    const void *image;
    size_t image_size;
    uint32_t file_count;
    initrd_file_t files[INITRD_MAX_FILES];
    int ready;
} initrd_state_t;

static initrd_state_t g_initrd;

static int initrd_validate_image(const void *image, size_t image_size) {
    const initrd_header_t *header;
    const initrd_file_t *entries;
    const uint8_t *payload;
    size_t header_bytes;
    size_t entries_bytes;

    if (!image || image_size < sizeof(initrd_header_t)) {
        return 0;
    }

    header = (const initrd_header_t *)image;
    if (header->magic != INITRD_MAGIC || header->version != INITRD_VERSION) {
        return 0;
    }

    header_bytes = sizeof(initrd_header_t);
    entries_bytes = header->file_count * sizeof(initrd_file_t);
    if (header_bytes + entries_bytes > image_size) {
        return 0;
    }

    entries = (const initrd_file_t *)((const uint8_t *)image + header_bytes);
    payload = (const uint8_t *)image + header_bytes + entries_bytes;

    for (uint32_t i = 0; i < header->file_count; i++) {
        if (entries[i].offset > image_size || entries[i].size > image_size - entries[i].offset) {
            return 0;
        }
        if (payload + entries[i].offset + entries[i].size > (const uint8_t *)image + image_size) {
            return 0;
        }
    }

    return 1;
}

void initrd_init(const void *image, size_t image_size) {
    const initrd_header_t *header;
    const initrd_file_t *entries;
    const uint8_t *payload;
    size_t header_bytes;
    size_t entries_bytes;

    memset(&g_initrd, 0, sizeof(g_initrd));
    g_initrd.ready = 0;

    if (!initrd_validate_image(image, image_size)) {
        return;
    }

    header = (const initrd_header_t *)image;
    header_bytes = sizeof(initrd_header_t);
    entries_bytes = header->file_count * sizeof(initrd_file_t);
    entries = (const initrd_file_t *)((const uint8_t *)image + header_bytes);
    payload = (const uint8_t *)image + header_bytes + entries_bytes;

    g_initrd.image = image;
    g_initrd.image_size = image_size;
    g_initrd.file_count = header->file_count;
    for (uint32_t i = 0; i < header->file_count && i < INITRD_MAX_FILES; i++) {
        g_initrd.files[i] = entries[i];
        if (g_initrd.files[i].name[0] == 0) {
            g_initrd.files[i].name[0] = '\0';
        }
    }
    g_initrd.ready = 1;
    (void)payload;
}

int initrd_is_ready(void) {
    return g_initrd.ready;
}

int initrd_find_file(const char *name, initrd_file_t *out_file) {
    if (!g_initrd.ready || !name) {
        return 0;
    }

    for (uint32_t i = 0; i < g_initrd.file_count; i++) {
        if (strcmp(g_initrd.files[i].name, name) == 0) {
            if (out_file) {
                *out_file = g_initrd.files[i];
            }
            return 1;
        }
    }

    return 0;
}

int initrd_read_file(const char *name, char *buffer, size_t buffer_size, size_t *out_size) {
    initrd_file_t entry;
    const uint8_t *image_bytes;
    const uint8_t *payload;
    size_t copy_size;

    if (!g_initrd.ready || !name || !buffer || buffer_size == 0) {
        return 0;
    }

    if (!initrd_find_file(name, &entry)) {
        return 0;
    }

    image_bytes = (const uint8_t *)g_initrd.image;
    payload = image_bytes + sizeof(initrd_header_t) + (g_initrd.file_count * sizeof(initrd_file_t));

    copy_size = entry.size;
    if (copy_size >= buffer_size) {
        copy_size = buffer_size - 1;
    }

    memcpy(buffer, payload + entry.offset, copy_size);
    buffer[copy_size] = 0;

    if (out_size) {
        *out_size = copy_size;
    }

    return 1;
}

int initrd_list_files(char *buffer, size_t buffer_size) {
    size_t offset = 0;

    if (!g_initrd.ready || !buffer || buffer_size == 0) {
        return 0;
    }

    for (uint32_t i = 0; i < g_initrd.file_count; i++) {
        size_t len = strlen(g_initrd.files[i].name);
        if (offset + len + 1 >= buffer_size) {
            break;
        }
        memcpy(buffer + offset, g_initrd.files[i].name, len);
        offset += len;
        buffer[offset++] = '\n';
    }

    if (offset > 0 && offset < buffer_size) {
        buffer[offset] = 0;
    }

    return (int)offset;
}
