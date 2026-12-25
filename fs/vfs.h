#ifndef FS_VFS_H
#define FS_VFS_H

#include "../lib/types.h"

#ifdef __cplusplus
extern "C" {
#endif

#define VFS_MAX_FDS  6
#define VFS_PATH_MAX 16

/* open() flags */
#define VFS_READ     1
#define VFS_WRITE    2
#define VFS_CREATE   4
#define VFS_TRUNCATE 8   /* replace the file: implies create, starts empty */

/* Descriptors every task starts with. */
#define VFS_STDIN   0
#define VFS_STDOUT  1
#define VFS_STDERR  2
#define VFS_FIRST_USER_FD 3

/* Clears every table and sets up the standard descriptors for task 0. */
void vfs_init(void);

/* Gives a task a fresh descriptor table with stdin/stdout/stderr open. */
void vfs_reset_task(int slot);

/* Returns a descriptor >= VFS_FIRST_USER_FD, or a negative error:
   -1 no free descriptor or allocation failure
   -2 the file does not exist and VFS_CREATE was not requested
   -3 the path is invalid or too long */
int vfs_open(const char *path, int flags);

int vfs_close(int fd);

/* Returns the number of bytes transferred, or -1 on a bad descriptor. */
int vfs_read(int fd, char *buffer, size_t count);
int vfs_write(int fd, const char *buffer, size_t count);

#ifdef __cplusplus
}
#endif

#endif
