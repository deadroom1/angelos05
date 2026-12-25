#ifndef FS_INODE_H
#define FS_INODE_H

#include "../lib/types.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    FS_INODE_FILE = 1,
    FS_INODE_DIR = 2
} fs_inode_type_t;

#define FS_INIT_UNAVAILABLE 0
#define FS_INIT_READY 1
#define FS_INIT_FORMATTED 2
#define FS_INIT_NEEDS_FORMAT 3
/* The disk holds no filesystem at all (first sector blank): free to format. */
#define FS_INIT_BLANK 4
/* A legacy v5 volume was upgraded in place onto the whole disk. */
#define FS_INIT_MIGRATED 5

#define FS_TYPE_NONE    0
#define FS_TYPE_ANGELFS 1
#define FS_TYPE_FAT32   2

#define FS_MAX_NAME_LEN 16u
/* In-memory path buffer size for VFS/FAT32 views (not on-disk). */
#define FS_MAX_PATH_LEN 64u

/* Read-only view of one volume entry, for tools such as the file manager. */
typedef struct {
    char name[FS_MAX_PATH_LEN];
    uint32_t size;
    int is_directory;
} fs_entry_view_t;

int fs_init(void);
int fs_format(void);
int fs_create_file(const char *path, const char *content);

/* Like fs_create_file but for binary payloads (ELF images contain NULs). */
int fs_create_file_data(const char *path, const void *data, size_t size);

/* Size of a file on the volume; 0 and returns 0 when it does not exist. */
int fs_file_size(const char *path, uint32_t *out_size);

/* First volume block the file's data lives in (diagnostics). */
int fs_file_block(const char *path, uint32_t *out_block);

/* On-disk format version of the mounted volume (0 = nothing mounted). */
uint32_t fs_version(void);
int fs_create_dir(const char *path);
int fs_remove(const char *path);
int fs_read_file(const char *path, char *buffer, size_t buffer_size, size_t *out_size);

/* Reads up to `count` bytes starting at `offset`. Returns 1 on success and
   writes the number of bytes copied to *out_read (0 past the end of file). */
int fs_read_range(const char *path, uint32_t offset, char *buffer, size_t count,
                  size_t *out_read);

int fs_write_file(const char *path, const char *buffer, size_t size);
int fs_get_space(uint32_t *total_blocks, uint32_t *free_blocks);
int fs_check(void);
int fs_list_dir(const char *path, char *buffer, size_t buffer_size);
int fs_is_dir(const char *path);
int fs_exists(const char *path);
int fs_entry_count(void);
int fs_entry_at(int index, fs_entry_view_t *entry);
int fs_get_type(void);
void fs_set_type(int type);
const char *fs_type_name(void);

#ifdef __cplusplus
}
#endif

#endif
