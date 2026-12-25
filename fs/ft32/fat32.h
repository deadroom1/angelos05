#ifndef FAT32_H
#define FAT32_H

#include "../../lib/types.h"

int fat32_init(void);
int fat32_mount(void);
int fat32_is_ready(void);
int fat32_list_dir(const char *path, char *buffer, size_t buffer_size);
int fat32_read_file(const char *path, char *buffer, size_t buffer_size, size_t *out_size);
int fat32_write_file(const char *path, const char *buffer, size_t size);
int fat32_create_file(const char *path);
int fat32_mkdir(const char *path);
int fat32_remove(const char *path);
int fat32_is_dir(const char *path);
int fat32_exists(const char *path);
/* Exact-name presence check (no legacy 8.3 truncation matches); used by
 * the create paths so long names sharing an 8.3 alias still get created. */
int fat32_exists_exact(const char *path);
/* File size straight from the directory entry (no data read). */
int fat32_file_size(const char *path, uint32_t *out_size);
/* Direct cluster-chain slice; works for files of any size. */
int fat32_read_range(const char *path, uint32_t offset, char *buffer,
                     size_t count, size_t *out_read);
int fat32_format(void);
uint32_t fat32_total_sectors(void);
uint32_t fat32_free_clusters(void);
uint32_t fat32_total_clusters(void);
uint32_t fat32_sectors_per_cluster(void);

#endif