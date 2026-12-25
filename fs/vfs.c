#include "vfs.h"
#include "inode.h"
#include "../kernel/task.h"
#include "../drivers/serial.h"
#include "../utils/string.h"

#define VFS_WRITE_LIMIT (16u * 1024u)

typedef enum {
    VFS_FREE = 0,
    VFS_CONSOLE_IN,
    VFS_CONSOLE_OUT,
    VFS_FILE
} vfs_kind_t;

typedef struct {
    vfs_kind_t kind;
    char path[VFS_PATH_MAX];
    uint32_t offset;
    uint32_t size;
    int writable;
} vfs_handle_t;

static vfs_handle_t handles[TASK_MAX][VFS_MAX_FDS];
static uint8_t write_scratch[VFS_WRITE_LIMIT + 1];

void vfs_reset_task(int slot) {
    if (slot < 0 || slot >= TASK_MAX) return;

    memset(handles[slot], 0, sizeof(handles[slot]));
    handles[slot][VFS_STDIN].kind = VFS_CONSOLE_IN;
    handles[slot][VFS_STDOUT].kind = VFS_CONSOLE_OUT;
    handles[slot][VFS_STDERR].kind = VFS_CONSOLE_OUT;
}

void vfs_init(void) {
    memset(handles, 0, sizeof(handles));
    vfs_reset_task(0);
}

static vfs_handle_t *handle_for(int fd) {
    int slot = task_slot();
    if (slot < 0 || slot >= TASK_MAX) return (vfs_handle_t *)0;
    if (fd < 0 || fd >= VFS_MAX_FDS) return (vfs_handle_t *)0;
    if (handles[slot][fd].kind == VFS_FREE) return (vfs_handle_t *)0;
    return &handles[slot][fd];
}

static uint32_t file_size_of(const char *path) {
    int count = fs_entry_count();
    for (int index = 0; index < count; index++) {
        fs_entry_view_t entry;
        if (!fs_entry_at(index, &entry)) continue;
        if (!entry.is_directory && strcmp(entry.name, path) == 0) return entry.size;
    }
    return 0;
}

int vfs_open(const char *path, int flags) {
    int slot = task_slot();
    if (slot < 0 || slot >= TASK_MAX || !path || !path[0]) return -1;
    if (strlen(path) >= VFS_PATH_MAX) return -3;
    
    if (!fs_check()) return -1;

    int exists = fs_exists(path);

    // اگر فایل وجود دارد و TRUNCATE خواسته شده، آن را پاک می‌کنیم
    if ((flags & VFS_TRUNCATE) && exists) {
        if (!fs_remove(path)) return -1;
        exists = 0;
    }

    // اگر فایل وجود ندارد، ایجاد می‌شود
    if (!exists) {
        if (!(flags & (VFS_CREATE | VFS_TRUNCATE))) return -2;
        if (!fs_create_file(path, "")) return -1;
    }

    int fd = -1;
    for (int index = VFS_FIRST_USER_FD; index < VFS_MAX_FDS; index++) {
        if (handles[slot][index].kind == VFS_FREE) {
            fd = index;
            break;
        }
    }
    if (fd < 0) return -1;

    vfs_handle_t *handle = &handles[slot][fd];
    handle->kind = VFS_FILE;
    memset(handle->path, 0, VFS_PATH_MAX);
    strncpy(handle->path, path, VFS_PATH_MAX - 1);
    handle->offset = 0;
    handle->size = file_size_of(path);
    handle->writable = (flags & VFS_WRITE) != 0;
    return fd;
}

int vfs_close(int fd) {
    vfs_handle_t *handle = handle_for(fd);
    if (!handle) return -1;
    if (handle->kind != VFS_FILE) return -1;

    handle->kind = VFS_FREE;
    return 0;
}

int vfs_read(int fd, char *buffer, size_t count) {
    vfs_handle_t *handle = handle_for(fd);
    if (!handle || !buffer || count == 0) return -1;
    if (handle->kind != VFS_FILE) return -1;

    size_t read_bytes = 0;
    if (!fs_read_range(handle->path, handle->offset, buffer, count, &read_bytes)) {
        return -1;
    }
    handle->offset += (uint32_t)read_bytes;
    return (int)read_bytes;
}

int vfs_write(int fd, const char *buffer, size_t count) {
    vfs_handle_t *handle = handle_for(fd);
    if (!handle || !buffer) return -1;

    if (handle->kind == VFS_CONSOLE_OUT) {
        for (size_t index = 0; index < count; index++) {
            serial_putchar(buffer[index]);
        }
        return (int)count;
    }

    if (handle->kind != VFS_FILE || !handle->writable) return -1;
    if (count == 0) return 0;
    
    // اطمینان از اینکه نوشتن از انتهای فایل شروع می‌شود (حالت Append)
    // یا اینکه اگر فایل خالی است، اجازه نوشتن بده.
    if (handle->offset != handle->size && handle->size > 0) return -1;
    
    if ((size_t)handle->size + count > VFS_WRITE_LIMIT) return -1;

    size_t existing = 0;
    if (handle->size > 0) {
        if (!fs_read_file(handle->path, (char *)write_scratch,
                          sizeof(write_scratch), &existing)) {
            return -1;
        }
    }

    memcpy(write_scratch + existing, buffer, count);
    size_t total = existing + count;
    
    write_scratch[total] = 0;

    if (!fs_write_file(handle->path, (const char *)write_scratch, total)) {
        return -1;
    }

    handle->size = (uint32_t)total;
    handle->offset = (uint32_t)total;
    return (int)count;
}