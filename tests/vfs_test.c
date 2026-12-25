#include "../fs/vfs.h"
#include "../fs/inode.h"
#include "../utils/string.h"

#define FAKE_FILES 4
#define FAKE_SIZE  128

typedef struct {
    char name[16];
    char content[FAKE_SIZE];
    size_t size;
} fake_file_t;

static fake_file_t fake[FAKE_FILES];
static int fake_count = 0;
static int current_slot = 0;

/* ── the pieces of the kernel the VFS depends on ─────── */
int task_slot(void) {
    return current_slot;
}

void serial_putchar(char character) {
    (void)character;
}

int fs_check(void) {
    return 1;
}

int fs_entry_count(void) {
    return fake_count;
}

int fs_entry_at(int index, fs_entry_view_t *entry) {
    if (index < 0 || index >= fake_count) return 0;
    memset(entry->name, 0, sizeof(entry->name));
    strncpy(entry->name, fake[index].name, sizeof(entry->name) - 1);
    entry->size = (uint32_t)fake[index].size;
    entry->is_directory = 0;
    return 1;
}

static fake_file_t *fake_find(const char *path) {
    for (int index = 0; index < fake_count; index++) {
        if (strcmp(fake[index].name, path) == 0) return &fake[index];
    }
    return (fake_file_t *)0;
}

int fs_remove(const char *path) {
    fake_file_t *file = fake_find(path);
    if (!file) return 0;
    fake_file_t *last = &fake[fake_count - 1];
    if (file != last) *file = *last;
    fake_count--;
    return 1;
}

int fs_exists(const char *path) {
    return fake_find(path) != (fake_file_t *)0;
}

int fs_create_file(const char *path, const char *content) {
    if (!path || !content || fake_count >= FAKE_FILES || fake_find(path)) return 0;

    fake_file_t *file = &fake[fake_count++];
    memset(file, 0, sizeof(*file));
    strncpy(file->name, path, sizeof(file->name) - 1);

    size_t length = strlen(content);
    if (length >= FAKE_SIZE) length = FAKE_SIZE - 1;
    memcpy(file->content, content, length);
    file->size = length;
    return 1;
}

int fs_write_file(const char *path, const char *buffer, size_t size) {
    fake_file_t *file = fake_find(path);
    if (!file || !buffer || size >= FAKE_SIZE) return 0;
    memcpy(file->content, buffer, size);
    file->size = size;
    return 1;
}

int fs_read_file(const char *path, char *buffer, size_t buffer_size, size_t *out_size) {
    fake_file_t *file = fake_find(path);
    if (!file || !buffer || buffer_size == 0) return 0;

    size_t size = file->size;
    if (size > buffer_size - 1) size = buffer_size - 1;
    memcpy(buffer, file->content, size);
    buffer[size] = 0;
    if (out_size) *out_size = size;
    return 1;
}

int fs_read_range(const char *path, uint32_t offset, char *buffer, size_t count,
                  size_t *out_read) {
    fake_file_t *file = fake_find(path);
    if (out_read) *out_read = 0;
    if (!file || !buffer || count == 0) return 0;
    if (offset >= file->size) return 1;

    size_t available = file->size - offset;
    if (count > available) count = available;
    memcpy(buffer, file->content + offset, count);
    if (out_read) *out_read = count;
    return 1;
}

/* ── the test ────────────────────────────────────────── */
static void seed(void) {
    fake_count = 0;
    fs_create_file("/A.TXT", "alpha");
    fs_create_file("/B.TXT", "bravo");
    current_slot = 0;
    vfs_init();
}

int main(void) {
    seed();

    /* a missing file is reported, not silently created */
    if (vfs_open("/missing.txt", VFS_READ) != -2) return 1;

    /* read a whole file, then see EOF, then close */
    int fd = vfs_open("/A.TXT", VFS_READ);
    if (fd != VFS_FIRST_USER_FD) return 2;
    char buffer[32];
    if (vfs_read(fd, buffer, sizeof(buffer)) != 5) return 3;
    if (strncmp(buffer, "alpha", 5) != 0) return 4;
    if (vfs_read(fd, buffer, sizeof(buffer)) != 0) return 5;
    if (vfs_close(fd) != 0) return 6;
    if (vfs_read(fd, buffer, sizeof(buffer)) != -1) return 7;

    /* partial reads advance the descriptor offset */
    fd = vfs_open("/B.TXT", VFS_READ);
    if (fd < 0) return 8;
    if (vfs_read(fd, buffer, 2) != 2) return 9;
    if (strncmp(buffer, "br", 2) != 0) return 10;
    if (vfs_read(fd, buffer, sizeof(buffer)) != 3) return 11;
    if (strncmp(buffer, "avo", 3) != 0) return 12;
    if (vfs_close(fd) != 0) return 13;

    /* create a file, append twice, read it back */
    fd = vfs_open("/C.TXT", VFS_WRITE | VFS_CREATE);
    if (fd < 0) return 14;
    if (vfs_write(fd, "one ", 4) != 4) return 15;
    if (vfs_write(fd, "two", 3) != 3) return 16;
    if (vfs_close(fd) != 0) return 17;

    fd = vfs_open("/C.TXT", VFS_READ);
    if (fd < 0) return 18;
    memset(buffer, 0, sizeof(buffer));
    if (vfs_read(fd, buffer, sizeof(buffer)) != 7) return 19;
    if (strncmp(buffer, "one two", 7) != 0) return 20;
    if (vfs_close(fd) != 0) return 21;

    /* a read-only descriptor refuses writes */
    fd = vfs_open("/A.TXT", VFS_READ);
    if (fd < 0) return 22;
    if (vfs_write(fd, "x", 1) != -1) return 23;
    if (vfs_close(fd) != 0) return 24;

    /* the table is bounded */
    int opened = 0;
    for (int index = VFS_FIRST_USER_FD; index < VFS_MAX_FDS; index++) {
        if (vfs_open("/A.TXT", VFS_READ) < 0) break;
        opened++;
    }
    if (opened != VFS_MAX_FDS - VFS_FIRST_USER_FD) return 25;
    if (vfs_open("/A.TXT", VFS_READ) != -1) return 26;

    /* standard descriptors cannot be closed and still accept writes */
    if (vfs_close(VFS_STDOUT) != -1) return 27;
    if (vfs_write(VFS_STDOUT, "x", 1) != 1) return 28;

    /* another task gets its own table */
    current_slot = 1;
    vfs_reset_task(1);
    if (vfs_open("/A.TXT", VFS_READ) != VFS_FIRST_USER_FD) return 29;

    return 0;
}
