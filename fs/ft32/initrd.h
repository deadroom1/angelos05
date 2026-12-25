#ifndef INITRD_H
#define INITRD_H

#include "../../lib/types.h"

typedef struct {
    uint32_t magic;
    uint32_t version;
    uint32_t file_count;
} initrd_header_t;

typedef struct {
    char name[32];
    uint32_t offset;
    uint32_t size;
} initrd_file_t;

void initrd_init(const void *image, size_t image_size);
int initrd_is_ready(void);
int initrd_find_file(const char *name, initrd_file_t *out_file);
int initrd_read_file(const char *name, char *buffer, size_t buffer_size, size_t *out_size);
int initrd_list_files(char *buffer, size_t buffer_size);

#endif
