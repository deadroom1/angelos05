#include "../fs/inode.h"
#include "../fs/disk.h"
#include "../utils/string.h"

static uint8_t disk[FS_DISK_BLOCK_SIZE * FS_DISK_BLOCK_COUNT];

void fs_disk_init(void) {
}

int fs_disk_available(void) {
    return 1;
}

int fs_disk_read(uint32_t block, void *buffer, size_t size) {
    if (block >= FS_DISK_BLOCK_COUNT || !buffer || size > FS_DISK_BLOCK_SIZE) return 0;
    memcpy(buffer, disk + block * FS_DISK_BLOCK_SIZE, size);
    return 1;
}

int fs_disk_write(uint32_t block, const void *buffer, size_t size) {
    if (block >= FS_DISK_BLOCK_COUNT || !buffer || size > FS_DISK_BLOCK_SIZE) return 0;
    memcpy(disk + block * FS_DISK_BLOCK_SIZE, buffer, size);
    return 1;
}

int main(void) {
    char buffer[32];
    char listing[128];
    size_t size = 0;

    memset(disk, 0, sizeof(disk));
    if (fs_init() != FS_INIT_NEEDS_FORMAT) return 1;
    if (!fs_format()) return 2;
    if (fs_init() != FS_INIT_READY) return 3;
    if (!fs_create_dir("/home")) return 4;
    if (!fs_create_file("/home/a", "hello")) return 5;

    disk[0] ^= 0x01;
    if (fs_init() != FS_INIT_READY) return 6;
    if (fs_list_dir("/home", listing, sizeof(listing)) <= 0) return 7;
    if (strcmp(listing, "a\n") != 0) return 8;
    if (!fs_read_file("/home/a", buffer, sizeof(buffer), &size)) return 9;
    if (strcmp(buffer, "hello") != 0 || size != 5) return 10;
    if (fs_remove("/home")) return 11;
    if (!fs_remove("/home/a")) return 12;
    if (!fs_remove("/home")) return 13;
    if (!fs_check()) return 14;

    disk[FS_DISK_BLOCK_SIZE] ^= 0x80;
    if (fs_init() != FS_INIT_NEEDS_FORMAT) return 15;
    return 0;
}
