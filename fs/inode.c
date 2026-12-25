#include "inode.h"
#include "disk.h"
#include "ft32/fat32.h"
#include "../lib/bitmap.h"
#include "../utils/string.h"
#include "../utils/log.h"


static int g_fs_type = FS_TYPE_NONE;

int fs_get_type(void) { return g_fs_type; }
void fs_set_type(int type) { g_fs_type = type; }
const char *fs_type_name(void) {
    if (g_fs_type == FS_TYPE_FAT32) return "FAT32";
    if (g_fs_type == FS_TYPE_ANGELFS) return "AngelFS";
    return "none";
}

#define FS_MAX_ENTRIES 16u
#define FS_ROOT_BLOCK 0u
#define FS_BITMAP_BLOCK 1u        /* first block of the allocation bitmap */
#define FS_MAGIC 0x414E474Cu
#define FS_VERSION_LEGACY 5u      /* fixed 128-block volume (old images) */
#define FS_VERSION 6u             /* volume spans the whole disk */
#define FS_LEGACY_VOLUME_BLOCKS FS_DISK_BLOCK_COUNT

/* The bitmap is sized for the largest disk we accept rather than for the
 * mounted volume, so fs_init() can format whatever the bus reports. */
#define FS_BITMAP_MAX_BYTES (((FS_DISK_MAX_BLOCK_COUNT + 7u) / 8u) + FS_DISK_BLOCK_SIZE)

typedef struct {
    char name[FS_MAX_NAME_LEN];
    uint8_t type;
    uint32_t block;
    uint32_t size;
} fs_entry_t;

typedef struct {
    fs_entry_t entries[FS_MAX_ENTRIES];
    uint32_t entry_count;
    uint32_t magic;
    uint32_t version;
    uint32_t generation;
    uint32_t bitmap_checksum;
    uint32_t checksum;
} fs_root_t;

static fs_root_t root_state;
static uint8_t fs_bitmap[FS_BITMAP_MAX_BYTES];

/* Layout of the mounted volume, derived from its block count:
 *   block 0                primary root
 *   block 1 .. N           allocation bitmap (N = 1 for a 128-block volume)
 *   block N+1              backup root
 *   block N+2 .. end       file data
 * A v5 volume always uses N = 1, which is byte-for-byte the old layout. */
static uint32_t fs_volume_blocks;   /* blocks the volume spans */
static uint32_t fs_bitmap_bytes;    /* bitmap bytes stored on disk */
static uint32_t fs_bitmap_blocks;   /* blocks the bitmap occupies */
static uint32_t fs_backup_block;    /* backup copy of the root */
static uint32_t fs_first_data;      /* first block after the metadata */
static uint32_t fs_active_version;  /* version of the mounted volume */

static void fs_set_layout(uint32_t volume_blocks, uint32_t version) {
    fs_volume_blocks = volume_blocks;
    fs_bitmap_bytes = (volume_blocks + 7u) / 8u;
    fs_bitmap_blocks = (fs_bitmap_bytes + FS_DISK_BLOCK_SIZE - 1u) /
                       FS_DISK_BLOCK_SIZE;
    fs_backup_block = FS_BITMAP_BLOCK + fs_bitmap_blocks;
    fs_first_data = fs_backup_block + 1u;
    fs_active_version = version;
}

static int fs_same_name(const char *a, const char *b) {
    return strcmp(a, b) == 0;
}

static int fs_valid_path(const char *path) {
    return path && path[0] != 0 && strlen(path) < FS_MAX_NAME_LEN;
}

static int fs_is_child_of(const char *path, const char *directory,
                          const char **child_name) {
    size_t directory_length = strlen(directory);
    int root_directory = strcmp(directory, "/") == 0;
    if (root_directory) directory_length = 0;
    if (strncmp(path, directory, directory_length) != 0) return 0;

    const char *child = path + directory_length;
    if (root_directory) {
        /* Entries are absolute paths; at the root only the name remains. */
        if (*child == '/') child++;
    } else {
        if (*child != '/') return 0;
        child++;
    }
    if (*child == 0 || child[0] == '/') return 0;
    for (const char *cursor = child; *cursor; cursor++) {
        if (*cursor == '/') return 0;
    }
    if (child_name) *child_name = child;
    return 1;
}

static int fs_has_children(const char *directory) {
    for (uint32_t index = 0; index < root_state.entry_count; index++) {
        if (root_state.entries[index].type == FS_INODE_DIR &&
            fs_is_child_of(root_state.entries[index].name, directory, (void *)0)) return 1;
        if (root_state.entries[index].type == FS_INODE_FILE &&
            fs_is_child_of(root_state.entries[index].name, directory, (void *)0)) return 1;
    }
    return 0;
}

static int fs_parent_exists(const char *path) {
    char parent[FS_MAX_NAME_LEN];
    size_t length = strlen(path);
    while (length > 1 && path[length - 1] != '/') length--;
    if (length <= 1) return 1;
    if (length - 1 >= sizeof(parent)) return 0;
    memcpy(parent, path, length - 1);
    parent[length - 1] = 0;
    return fs_is_dir(parent);
}

static uint32_t fs_blocks_for_size(size_t size) {
    return (uint32_t)((size + FS_DISK_BLOCK_SIZE - 1u) / FS_DISK_BLOCK_SIZE);
}

static int fs_find_free_range(uint32_t block_count, uint32_t *first_block,
                              fs_entry_t *ignored_entry) {
    (void)ignored_entry;
    if (block_count == 0) {
        *first_block = fs_first_data;
        return 1;
    }
    return bitmap_find_free_range(fs_bitmap, fs_volume_blocks,
                                  block_count, first_block);
}

static void fs_mark_range(uint32_t first_block, uint32_t block_count, int used) {
    for (uint32_t offset = 0; offset < block_count; offset++) {
        if (used) bitmap_set(fs_bitmap, first_block + offset);
        else bitmap_reset(fs_bitmap, first_block + offset);
    }
}

static int fs_write_data(uint32_t first_block, const char *buffer, size_t size) {
    for (uint32_t block = 0; block < fs_blocks_for_size(size); block++) {
        size_t offset = (size_t)block * FS_DISK_BLOCK_SIZE;
        size_t chunk = size - offset;
        if (chunk > FS_DISK_BLOCK_SIZE) chunk = FS_DISK_BLOCK_SIZE;
        if (!fs_disk_write(first_block + block, buffer + offset, chunk)) return 0;
    }
    return 1;
}

static int fs_read_data(uint32_t first_block, char *buffer, size_t size) {
    for (uint32_t block = 0; block < fs_blocks_for_size(size); block++) {
        size_t offset = (size_t)block * FS_DISK_BLOCK_SIZE;
        size_t chunk = size - offset;
        if (chunk > FS_DISK_BLOCK_SIZE) chunk = FS_DISK_BLOCK_SIZE;
        if (!fs_disk_read(first_block + block, buffer + offset, chunk)) return 0;
    }
    return 1;
}

static int fs_find_entry(const char *name, fs_entry_t **out_entry) {
    for (uint32_t i = 0; i < root_state.entry_count; i++) {
        if (fs_same_name(root_state.entries[i].name, name)) {
            if (out_entry) {
                *out_entry = &root_state.entries[i];
            }
            return 1;
        }
    }
    return 0;
}

static uint32_t fs_root_checksum(const fs_root_t *root) {
    const uint8_t *bytes = (const uint8_t *)root;
    uint32_t checksum = 2166136261u;
    for (size_t index = 0; index < sizeof(*root) - sizeof(root->checksum); index++) {
        checksum ^= bytes[index];
        checksum *= 16777619u;
    }
    return checksum;
}

static uint32_t fs_bitmap_checksum(void) {
    uint32_t checksum = 2166136261u;
    for (uint32_t index = 0; index < fs_bitmap_bytes; index++) {
        checksum ^= fs_bitmap[index];
        checksum *= 16777619u;
    }
    return checksum;
}

/* Number of set bits in the first bit_count bits (the tail of the last
 * byte may belong to no block at all and must not be counted). */
static uint32_t fs_bitmap_popcount(const uint8_t *bitmap, uint32_t bit_count) {
    uint32_t count = 0;
    uint32_t whole_bytes = bit_count / 8u;
    for (uint32_t index = 0; index < whole_bytes; index++) {
        uint8_t value = bitmap[index];
        while (value) {
            value &= (uint8_t)(value - 1u);
            count++;
        }
    }
    uint32_t rest = bit_count % 8u;
    if (rest) {
        uint8_t value = (uint8_t)(bitmap[whole_bytes] & ((1u << rest) - 1u));
        while (value) {
            value &= (uint8_t)(value - 1u);
            count++;
        }
    }
    return count;
}

static int fs_bitmap_load(void) {
    for (uint32_t index = 0; index < fs_bitmap_blocks; index++) {
        if (!fs_disk_read(FS_BITMAP_BLOCK + index,
                          fs_bitmap + index * FS_DISK_BLOCK_SIZE,
                          FS_DISK_BLOCK_SIZE)) return 0;
    }
    return 1;
}

static int fs_bitmap_store(void) {
    for (uint32_t index = 0; index < fs_bitmap_blocks; index++) {
        uint32_t offset = index * FS_DISK_BLOCK_SIZE;
        uint32_t remaining = fs_bitmap_bytes - offset;
        uint32_t chunk = remaining > FS_DISK_BLOCK_SIZE ? FS_DISK_BLOCK_SIZE
                                                       : remaining;
        if (!fs_disk_write(FS_BITMAP_BLOCK + index, fs_bitmap + offset,
                           chunk)) return 0;
    }
    return 1;
}

static int fs_save_metadata(void) {
    root_state.generation++;
    if (root_state.generation == 0) root_state.generation = 1;
    root_state.bitmap_checksum = fs_bitmap_checksum();
    root_state.checksum = 0;
    root_state.checksum = fs_root_checksum(&root_state);
    if (!fs_disk_write(fs_backup_block, &root_state, sizeof(root_state))) return 0;
    if (!fs_bitmap_store()) return 0;
    return fs_disk_write(FS_ROOT_BLOCK, &root_state, sizeof(root_state));
}

/* Works out which layout the volume on disk uses: the version field of
 * the primary root when it is readable, otherwise the version carried by
 * a backup root (first at the full-disk location, then at the legacy
 * fixed location). */
static int fs_sniff_layout(void) {
    fs_root_t root;

    if (fs_disk_read(FS_ROOT_BLOCK, &root, sizeof(root)) &&
        root.magic == FS_MAGIC &&
        (root.version == FS_VERSION_LEGACY || root.version == FS_VERSION)) {
        if (root.version == FS_VERSION_LEGACY) {
            fs_set_layout(FS_LEGACY_VOLUME_BLOCKS, FS_VERSION_LEGACY);
        } else {
            uint32_t blocks = fs_disk_block_count();
            if (blocks < 8u) return 0;
            fs_set_layout(blocks, FS_VERSION);
        }
        return 1;
    }

    /* Primary root damaged: the backup still carries magic and version. */
    uint32_t blocks = fs_disk_block_count();
    if (blocks >= 8u) {
        fs_set_layout(blocks, FS_VERSION);
        if (fs_disk_read(fs_backup_block, &root, sizeof(root)) &&
            root.magic == FS_MAGIC && root.version == FS_VERSION) return 1;
    }

    fs_set_layout(FS_LEGACY_VOLUME_BLOCKS, FS_VERSION_LEGACY);
    if (fs_disk_read(fs_backup_block, &root, sizeof(root)) &&
        root.magic == FS_MAGIC && root.version == FS_VERSION_LEGACY) return 1;

    return 0;
}

static int fs_load_metadata(void) {
    fs_root_t primary;
    fs_root_t backup;
    if (!fs_sniff_layout()) return 0;
    if (!fs_disk_read(FS_ROOT_BLOCK, &primary, sizeof(primary)) ||
        !fs_disk_read(fs_backup_block, &backup, sizeof(backup)) ||
        !fs_bitmap_load()) return 0;

    int primary_valid = primary.checksum != 0 &&
        primary.checksum == fs_root_checksum(&primary) &&
        primary.bitmap_checksum == fs_bitmap_checksum();
    int backup_valid = backup.checksum != 0 &&
        backup.checksum == fs_root_checksum(&backup) &&
        backup.bitmap_checksum == fs_bitmap_checksum();
    if (!primary_valid && !backup_valid) return 0;
    if (primary_valid && (!backup_valid || primary.generation >= backup.generation)) {
        root_state = primary;
    } else {
        root_state = backup;
    }
    return 1;
}

static int fs_metadata_valid(void) {
    if (root_state.magic != FS_MAGIC ||
        (root_state.version != FS_VERSION_LEGACY &&
         root_state.version != FS_VERSION) ||
        root_state.generation == 0 ||
        root_state.entry_count == 0 || root_state.entry_count > FS_MAX_ENTRIES) return 0;
    if (!bitmap_test(fs_bitmap, FS_ROOT_BLOCK) ||
        !bitmap_test(fs_bitmap, FS_BITMAP_BLOCK) ||
        !bitmap_test(fs_bitmap, fs_backup_block)) return 0;

    for (uint32_t index = 0; index < root_state.entry_count; index++) {
        fs_entry_t *entry = &root_state.entries[index];
        if (!fs_valid_path(entry->name)) return 0;
        if (entry->type == FS_INODE_FILE) {
            uint32_t blocks = fs_blocks_for_size(entry->size);
            if (blocks && (entry->block < fs_first_data ||
                           entry->block + blocks > fs_volume_blocks)) return 0;
            for (uint32_t offset = 0; offset < blocks; offset++) {
                if (!bitmap_test(fs_bitmap, entry->block + offset)) return 0;
            }
        } else if (entry->type != FS_INODE_DIR) return 0;
    }
    return 1;
}

/* Snapshot area for upgrading a legacy v5 volume: its files live in the
 * first 128 blocks, which the new layout needs for the bitmap. */
static uint8_t fs_upgrade_buffer[FS_LEGACY_VOLUME_BLOCKS * FS_DISK_BLOCK_SIZE];

/* True when the disk carries no metadata at all (a freshly truncated
 * image). Safe to format without asking the user. */
static int fs_volume_is_blank(void) {
    uint8_t sector[FS_DISK_BLOCK_SIZE];
    /* Four blocks: a wiped root over an old volume still shows its bitmap
     * or data here, and must keep going through the format prompt. */
    for (uint32_t block = 0; block < 4u; block++) {
        if (!fs_disk_read(block, sector, sizeof(sector))) return 0;
        for (size_t index = 0; index < sizeof(sector); index++) {
            if (sector[index] != 0) return 0;
        }
    }
    return 1;
}

/* Rebuilds a legacy 128-block volume on the whole disk without losing the
 * files on it. Returns 1 when upgraded, 0 to keep the legacy volume and
 * -1 when the rebuild itself failed. */
static int fs_upgrade_legacy_volume(void) {
    fs_entry_t saved[FS_MAX_ENTRIES];
    uint32_t offsets[FS_MAX_ENTRIES];
    uint32_t saved_count = root_state.entry_count;
    memcpy(saved, root_state.entries, sizeof(saved));
    memset(offsets, 0, sizeof(offsets));

    /* Snapshot every file first: the old blocks are about to be reused. */
    uint32_t cursor = 0;
    for (uint32_t index = 0; index < saved_count; index++) {
        if (saved[index].type != FS_INODE_FILE || saved[index].size == 0) continue;
        uint32_t blocks = fs_blocks_for_size(saved[index].size);
        if (cursor + blocks > FS_LEGACY_VOLUME_BLOCKS) return 0;
        offsets[index] = cursor;
        if (!fs_read_data(saved[index].block,
                          (char *)fs_upgrade_buffer +
                              cursor * FS_DISK_BLOCK_SIZE,
                          saved[index].size)) return 0;
        cursor += blocks;
    }

    if (!fs_format()) return -1;

    /* Directories first so files can land inside them. */
    for (uint32_t index = 0; index < saved_count; index++) {
        if (saved[index].type == FS_INODE_DIR &&
            strcmp(saved[index].name, "/") != 0) {
            fs_create_dir(saved[index].name);
        }
    }
    for (uint32_t index = 0; index < saved_count; index++) {
        if (saved[index].type != FS_INODE_FILE) continue;
        fs_create_file_data(saved[index].name,
                            fs_upgrade_buffer +
                                offsets[index] * FS_DISK_BLOCK_SIZE,
                            saved[index].size);
    }
    return 1;
}

int fs_init(void) {
    memset(&root_state, 0, sizeof(root_state));
    fs_set_layout(FS_LEGACY_VOLUME_BLOCKS, 0);
    fs_disk_init();
    if (!fs_disk_available()) return FS_INIT_UNAVAILABLE;

    if (fs_load_metadata() && fs_metadata_valid() &&
        root_state.entry_count > 0) {
        /* A legacy volume sitting on a bigger disk is upgraded in place. */
        if (fs_active_version == FS_VERSION_LEGACY &&
            fs_disk_block_count() > FS_LEGACY_VOLUME_BLOCKS) {
            int upgraded = fs_upgrade_legacy_volume();
            if (upgraded > 0) { g_fs_type = FS_TYPE_ANGELFS; return FS_INIT_MIGRATED; }
            if (upgraded < 0) return FS_INIT_NEEDS_FORMAT;
        }
        g_fs_type = FS_TYPE_ANGELFS;
        return FS_INIT_READY;
    }

    /* Try FAT32 as secondary supported filesystem. */
    if (fat32_mount()) {
        g_fs_type = FS_TYPE_FAT32;
        return FS_INIT_READY;
    }

    if (fs_volume_is_blank()) return FS_INIT_BLANK;
    g_fs_type = FS_TYPE_NONE;
    return FS_INIT_NEEDS_FORMAT;
}

static int fs_format_angelfs(void) {
    if (!fs_disk_available()) return 0;
    uint32_t blocks = fs_disk_block_count();
    if (blocks < 8u) return 0;

    memset(&root_state, 0, sizeof(root_state));
    fs_set_layout(blocks, FS_VERSION);
    root_state.magic = FS_MAGIC;
    root_state.version = FS_VERSION;
    bitmap_clear(fs_bitmap, fs_volume_blocks);
    bitmap_set(fs_bitmap, FS_ROOT_BLOCK);
    for (uint32_t index = 0; index < fs_bitmap_blocks; index++) {
        bitmap_set(fs_bitmap, FS_BITMAP_BLOCK + index);
    }
    bitmap_set(fs_bitmap, fs_backup_block);
    g_fs_type = FS_TYPE_ANGELFS;
    return fs_create_dir("/");
}

int fs_format(void) {
    if (g_fs_type == FS_TYPE_FAT32) {
        int ok = fat32_format();
        if (ok) {
            g_fs_type = FS_TYPE_FAT32;
            fat32_mount();
        }
        return ok;
    }
    return fs_format_angelfs();
}

int fs_create_dir(const char *path) {
    if (g_fs_type == FS_TYPE_FAT32) {
        if (!path || path[0] == 0) return 0;
        if (fat32_exists_exact(path)) return 0;
        return fat32_mkdir(path);
    }
    if (!fs_valid_path(path)) {
        return 0;
    }

    if (!fs_parent_exists(path)) return 0;

    if (fs_exists(path)) {
        return 0;
    }

    if (root_state.entry_count >= FS_MAX_ENTRIES) {
        return 0;
    }

    fs_root_t old_root = root_state;
    fs_entry_t *entry = &root_state.entries[root_state.entry_count];
    memset(entry, 0, sizeof(*entry));
    strncpy(entry->name, path, FS_MAX_NAME_LEN - 1);
    entry->type = FS_INODE_DIR;
    entry->block = FS_ROOT_BLOCK;
    entry->size = 0;
    root_state.entry_count++;
    if (!fs_save_metadata()) {
        root_state = old_root;
        return 0;
    }
    return 1;
}

int fs_create_file(const char *path, const char *content) {
    if (!content) return 0;
    return fs_create_file_data(path, content, strlen(content));
}

int fs_create_file_data(const char *path, const void *data, size_t size) {
    if (g_fs_type == FS_TYPE_FAT32) {
        if (!path || !data) return 0;
        if (fat32_exists_exact(path)) return 0;
        if (!fat32_create_file(path)) {
            /* maybe parent missing was created; try write path which creates */
        }
        return fat32_write_file(path, (const char *)data, size);
    }
    if (!fs_valid_path(path) || !data ||
        size > (size_t)FS_DISK_BLOCK_SIZE *
                   (size_t)(fs_volume_blocks - fs_first_data)) {
        return 0;
    }

    if (fs_exists(path)) {
        return 0;
    }

    if (root_state.entry_count >= FS_MAX_ENTRIES) {
        return 0;
    }

    fs_entry_t *entry = &root_state.entries[root_state.entry_count];
    uint32_t block_count = fs_blocks_for_size(size);
    uint32_t first_block = 0;
    
    /* اگر فایل خالی است (سایز صفر)، به آن بلاکی اختصاص نمی‌دهیم */
    if (block_count > 0) {
        if (!fs_find_free_range(block_count, &first_block, (void *)0)) return 0;
    } else {
        first_block = 0; /* فایل خالی */
    }

    fs_root_t old_root = root_state;
    
    /* فقط اگر بلاکی نیاز بود، آن را در بیت‌مپ علامت بزن */
    if (block_count > 0) {
        fs_mark_range(first_block, block_count, 1);
    }

    memset(entry, 0, sizeof(*entry));
    strncpy(entry->name, path, FS_MAX_NAME_LEN - 1);
    entry->type = FS_INODE_FILE;
    entry->block = first_block;
    entry->size = (uint32_t)size;

    /* نوشتن دیتا فقط اگر سایز بزرگتر از صفر باشد */
    if (block_count > 0 && !fs_write_data(entry->block, (const char *)data, size)) {
        root_state = old_root;
        fs_mark_range(first_block, block_count, 0);
        return 0;
    }

    root_state.entry_count++;
    if (!fs_save_metadata()) {
        root_state = old_root;
        if (block_count > 0) fs_mark_range(first_block, block_count, 0);
        return 0;
    }
    return 1;
}

int fs_remove(const char *path) {
    if (!path || path[0] == 0) return 0;
    if (g_fs_type == FS_TYPE_FAT32) {
        return fat32_remove(path);
    }

    for (uint32_t i = 0; i < root_state.entry_count; i++) {
        if (fs_same_name(root_state.entries[i].name, path)) {
            if (root_state.entries[i].type == FS_INODE_DIR && fs_has_children(path)) return 0;
            fs_root_t old_root = root_state;
            int freed = root_state.entries[i].type == FS_INODE_FILE &&
                        root_state.entries[i].size > 0;
            uint32_t freed_block = root_state.entries[i].block;
            uint32_t freed_blocks = fs_blocks_for_size(root_state.entries[i].size);
            if (freed) fs_mark_range(freed_block, freed_blocks, 0);
            for (uint32_t j = i; j + 1 < root_state.entry_count; j++) {
                root_state.entries[j] = root_state.entries[j + 1];
            }
            root_state.entry_count--;
            if (!fs_save_metadata()) {
                root_state = old_root;
                if (freed) fs_mark_range(freed_block, freed_blocks, 1);
            }
            return root_state.entry_count != old_root.entry_count;
        }
    }
    return 0;
}

int fs_read_file(const char *path, char *buffer, size_t buffer_size, size_t *out_size) {
    if (g_fs_type == FS_TYPE_FAT32) {
        if (!path || !buffer || buffer_size == 0) return 0;
        size_t sz = 0;
        if (!fat32_read_file(path, buffer, buffer_size, &sz)) return 0;
        if (out_size) *out_size = sz;
        return 1;
    }
    fs_entry_t *entry = NULL;
    if (!path || !buffer || buffer_size == 0 || !fs_find_entry(path, &entry)) {
        return 0;
    }

    if (entry->type != FS_INODE_FILE) {
        return 0;
    }

    if (entry->size == 0) {
        buffer[0] = 0;
        if (out_size) *out_size = 0;
        return 1;
    }

    size_t size = entry->size < buffer_size - 1 ? entry->size : buffer_size - 1;
    if (!fs_read_data(entry->block, buffer, size)) {
        return 0;
    }

    buffer[size] = 0;
    if (out_size) {
        *out_size = size;
    }
    return 1;
}

int fs_read_range(const char *path, uint32_t offset, char *buffer, size_t count,
                  size_t *out_read) {
    if (g_fs_type == FS_TYPE_FAT32) {
        if (out_read) *out_read = 0;
        if (!path || !buffer || count == 0) return 0;
        return fat32_read_range(path, offset, buffer, count, out_read);
    }
    fs_entry_t *entry = NULL;

    if (out_read) *out_read = 0;
    if (!path || !buffer || count == 0 || !fs_find_entry(path, &entry)) return 0;
    if (entry->type != FS_INODE_FILE) return 0;
    if (offset >= entry->size) return 1;

    size_t available = entry->size - offset;
    if (count > available) count = available;

    char block_buffer[FS_DISK_BLOCK_SIZE];
    size_t done = 0;

    while (done < count) {
        uint32_t position = offset + (uint32_t)done;
        uint32_t block = entry->block + position / FS_DISK_BLOCK_SIZE;
        size_t within = position % FS_DISK_BLOCK_SIZE;
        size_t chunk = FS_DISK_BLOCK_SIZE - within;
        if (chunk > count - done) chunk = count - done;

        if (!fs_disk_read(block, block_buffer, FS_DISK_BLOCK_SIZE)) return 0;
        memcpy(buffer + done, block_buffer + within, chunk);
        done += chunk;
    }

    if (out_read) *out_read = done;
    return 1;
}

int fs_write_file(const char *path, const char *buffer, size_t size) {
    if (g_fs_type == FS_TYPE_FAT32) {
        if (!path || !buffer) return 0;
        if (!fat32_exists_exact(path)) {
            if (!fat32_create_file(path)) return 0;
        }
        return fat32_write_file(path, buffer, size);
    }
    fs_entry_t *entry = NULL;
    if (!path || !buffer || size == 0 ||
        size > (size_t)FS_DISK_BLOCK_SIZE *
                   (size_t)(fs_volume_blocks - fs_first_data) ||
        !fs_find_entry(path, &entry)) {
        return 0;
    }

    if (entry->type != FS_INODE_FILE) {
        return 0;
    }

    uint32_t old_block = entry->block;
    uint32_t old_size = entry->size;
    uint32_t old_blocks = fs_blocks_for_size(old_size);
    int had_old = old_size > 0;
    fs_root_t old_root = root_state;

    /* فقط اگر فایل قبلاً محتوا داشت، بلاک‌های قبلی را آزاد کن */
    if (had_old) {
        fs_mark_range(old_block, old_blocks, 0);
    }

    uint32_t new_blocks = fs_blocks_for_size(size);
    uint32_t first_block = 0;
    if (!fs_find_free_range(new_blocks, &first_block, (void *)0)) {
        if (had_old) fs_mark_range(old_block, old_blocks, 1);
        return 0;
    }

    fs_mark_range(first_block, new_blocks, 1);

    /* On failure only the ranges touched here are rolled back: the new
     * allocation is released and the old one claimed again (they may
     * overlap, so the release has to come first). */
    if (!fs_write_data(first_block, buffer, size)) {
        root_state = old_root;
        fs_mark_range(first_block, new_blocks, 0);
        if (had_old) fs_mark_range(old_block, old_blocks, 1);
        return 0;
    }

    entry->block = first_block;
    entry->size = (uint32_t)size;
    
    if (!fs_save_metadata()) {
        root_state = old_root;
        fs_mark_range(first_block, new_blocks, 0);
        if (had_old) fs_mark_range(old_block, old_blocks, 1);
        return 0;
    }
    return 1;
}

int fs_get_space(uint32_t *total_blocks, uint32_t *free_blocks) {
    if (g_fs_type == FS_TYPE_FAT32) {
        if (!fat32_is_ready()) return 0;
        /* Report in 512-byte sectors so the unit matches the label. */
        uint32_t spc = fat32_sectors_per_cluster();
        if (total_blocks) *total_blocks = fat32_total_clusters() * spc;
        if (free_blocks) *free_blocks = fat32_free_clusters() * spc;
        return 1;
    }
    if (!fs_disk_available() || fs_active_version == 0) return 0;
    /* Every metadata block (root, bitmap, backup) sits below fs_first_data
     * and is always marked, so the free count is the data area minus the
     * set bits found there. */
    uint32_t used = fs_bitmap_popcount(fs_bitmap, fs_volume_blocks);
    uint32_t used_data = used > fs_first_data ? used - fs_first_data : 0;
    uint32_t data_blocks = fs_volume_blocks - fs_first_data;
    if (total_blocks) *total_blocks = data_blocks;
    if (free_blocks) *free_blocks = data_blocks > used_data
                                        ? data_blocks - used_data
                                        : 0;
    return 1;
}

int fs_check(void) {
    if (g_fs_type == FS_TYPE_FAT32) {
        return fat32_is_ready();
    }
    if (!fs_disk_available() || !fs_metadata_valid()) return 0;

    /* Blocks the metadata owns: root, every bitmap block and the backup. */
    uint32_t expected = fs_first_data;

    for (uint32_t index = 0; index < root_state.entry_count; index++) {
        fs_entry_t *entry = &root_state.entries[index];
        if (entry->type != FS_INODE_FILE) continue;
        uint32_t blocks = fs_blocks_for_size(entry->size);
        if (blocks == 0) continue;

        /* Ranges must stay inside the data area and must not overlap. */
        if (entry->block < fs_first_data ||
            entry->block + blocks > fs_volume_blocks) return 0;
        for (uint32_t other = index + 1;
             other < root_state.entry_count; other++) {
            fs_entry_t *peer = &root_state.entries[other];
            if (peer->type != FS_INODE_FILE) continue;
            uint32_t peer_blocks = fs_blocks_for_size(peer->size);
            if (peer_blocks == 0) continue;
            if (entry->block < peer->block + peer_blocks &&
                peer->block < entry->block + blocks) return 0;
        }

        /* Every block of the file has to be marked ... */
        for (uint32_t offset = 0; offset < blocks; offset++) {
            if (!bitmap_test(fs_bitmap, entry->block + offset)) return 0;
        }
        expected += blocks;
    }

    /* ... and no others: the totals must match exactly. */
    if (fs_bitmap_popcount(fs_bitmap, fs_volume_blocks) != expected) return 0;
    return 1;
}

int fs_list_dir(const char *path, char *buffer, size_t buffer_size) {
    if (!buffer || buffer_size == 0) return 0;
    if (g_fs_type == FS_TYPE_FAT32) {
        return fat32_list_dir(path ? path : "/", buffer, buffer_size);
    }
    if (!fs_is_dir(path)) return 0;
    size_t offset = 0;
    for (uint32_t i = 0; i < root_state.entry_count; i++) {
        const char *child = (void *)0;
        if (!fs_is_child_of(root_state.entries[i].name, path, &child)) continue;
        size_t len = strlen(child);
        if (offset + len + 1 >= buffer_size) {
            break;
        }
        memcpy(buffer + offset, child, len);
        offset += len;
        buffer[offset++] = '\n';
    }
    if (offset > 0 && offset < buffer_size) {
        buffer[offset] = 0;
    }
    return (int)offset;
}

int fs_is_dir(const char *path) {
    if (g_fs_type == FS_TYPE_FAT32) {
        return fat32_is_dir(path);
    }
    fs_entry_t *entry = NULL;
    if (!path || !fs_find_entry(path, &entry)) {
        return 0;
    }
    return entry->type == FS_INODE_DIR;
}

int fs_exists(const char *path) {
    if (g_fs_type == FS_TYPE_FAT32) {
        return fat32_exists(path);
    }
    fs_entry_t *entry = NULL;
    return fs_find_entry(path, &entry);
}

int fs_file_size(const char *path, uint32_t *out_size) {
    if (g_fs_type == FS_TYPE_FAT32) {
        return fat32_file_size(path, out_size);
    }
    fs_entry_t *entry = NULL;
    if (!path || !out_size || !fs_find_entry(path, &entry) ||
        entry->type != FS_INODE_FILE) return 0;
    *out_size = entry->size;
    return 1;
}

int fs_file_block(const char *path, uint32_t *out_block) {
    if (g_fs_type == FS_TYPE_FAT32) {
        if (out_block) *out_block = 0;
        return (path && fat32_exists(path)) ? 1 : 0;
    }
    fs_entry_t *entry = NULL;
    if (!path || !out_block || !fs_find_entry(path, &entry) ||
        entry->type != FS_INODE_FILE) return 0;
    *out_block = entry->block;
    return 1;
}

uint32_t fs_version(void) {
    if (g_fs_type == FS_TYPE_FAT32) return 0;
    if (root_state.magic != FS_MAGIC || root_state.entry_count == 0) return 0;
    return root_state.version;
}

#define FAT32_ENUM_MAX 64

static fs_entry_view_t fat32_enum[FAT32_ENUM_MAX];
static int fat32_enum_count = 0;
static int fat32_enum_valid = 0;

static void fat32_enum_reset(void) {
    fat32_enum_count = 0;
    fat32_enum_valid = 0;
}

/* File manager expects a flat list with full paths (AngelFS was flat).
 * For FAT32 we walk directories iteratively so nested paths like /registry
 * are visible too. */
static void fat32_enum_build(void) {
    static char listbuf[1024];
    static char dirs[16][FS_MAX_PATH_LEN];
    int dir_count = 0;
    int dir_head = 0;

    fat32_enum_reset();
    strncpy(dirs[0], "/", FS_MAX_PATH_LEN - 1);
    dirs[0][FS_MAX_PATH_LEN - 1] = 0;
    dir_count = 1;

    while (dir_head < dir_count && fat32_enum_count < FAT32_ENUM_MAX) {
        char dir[FS_MAX_PATH_LEN];
        strncpy(dir, dirs[dir_head++], FS_MAX_PATH_LEN - 1);
        dir[FS_MAX_PATH_LEN - 1] = 0;

        int n = fat32_list_dir(dir, listbuf, sizeof(listbuf));
        if (n <= 0) continue;

        size_t i = 0;
        while (listbuf[i] && fat32_enum_count < FAT32_ENUM_MAX) {
            char name[64];
            size_t j = 0;
            int is_dir = 0;
            while (listbuf[i] && listbuf[i] != '\n' && j < sizeof(name) - 1) {
                name[j++] = listbuf[i++];
            }
            if (listbuf[i] == '\n') i++;
            name[j] = 0;
            if (j == 0) continue;
            if (j > 0 && name[j - 1] == '/') { is_dir = 1; name[j - 1] = 0; j--; }
            if (name[0] == 0) continue;
            if (name[0] == '.' && name[1] == 0) continue;
            if (name[0] == '.' && name[1] == '.' && name[2] == 0) continue;

            char full[FS_MAX_PATH_LEN];
            size_t p = 0;
            if (dir[0] == '/' && dir[1] == 0) {
                full[p++] = '/';
            } else {
                size_t dl = strlen(dir);
                if (dl >= FS_MAX_PATH_LEN - 2) dl = FS_MAX_PATH_LEN - 2;
                memcpy(full, dir, dl);
                p = dl;
                full[p++] = '/';
            }
            size_t nl = strlen(name);
            size_t room = (FS_MAX_PATH_LEN - 1 > p) ? (FS_MAX_PATH_LEN - 1 - p) : 0;
            if (nl > room) nl = room;
            memcpy(full + p, name, nl);
            p += nl;
            full[p] = 0;

            fs_entry_view_t *e = &fat32_enum[fat32_enum_count++];
            memset(e, 0, sizeof(*e));
            strncpy(e->name, full, FS_MAX_PATH_LEN - 1);
            e->is_directory = is_dir ? 1 : 0;
            e->size = 0;
            if (!is_dir) {
                uint32_t sz = 0;
                if (fs_file_size(e->name, &sz)) e->size = sz;
            } else if (dir_count < 16) {
                strncpy(dirs[dir_count], full, FS_MAX_PATH_LEN - 1);
                dirs[dir_count][FS_MAX_PATH_LEN - 1] = 0;
                dir_count++;
            }
        }
    }
    fat32_enum_valid = 1;
}

int fs_entry_count(void) {
    if (g_fs_type == FS_TYPE_FAT32) {
        fat32_enum_build();
        if (fat32_enum_count == 0) log_info("fat32_enum: count0");
        else log_info("fat32_enum: has entries");
        return fat32_enum_count;
    }
    return (int)root_state.entry_count;
}

int fs_entry_at(int index, fs_entry_view_t *entry) {
    if (g_fs_type == FS_TYPE_FAT32) {
        if (!fat32_enum_valid) fat32_enum_build();
        if (!entry || index < 0 || index >= fat32_enum_count) return 0;
        *entry = fat32_enum[index];
        return 1;
    }
    if (!entry || index < 0 || (uint32_t)index >= root_state.entry_count) {
        return 0;
    }

    fs_entry_t *source = &root_state.entries[index];
    memset(entry->name, 0, sizeof(entry->name));
    memcpy(entry->name, source->name, FS_MAX_NAME_LEN - 1u);
    entry->size = source->size;
    entry->is_directory = source->type == FS_INODE_DIR;
    return 1;
}