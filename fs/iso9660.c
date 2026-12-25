
#include "iso9660.h"
#include "cdrom.h"
#include "../utils/string.h"

#define ISO_SECTOR_SIZE 2048u
#define ISO_PVD_SECTOR 16u
#define ISO_ROOT_RECORD_OFFSET 156u
#define ISO_DIRECTORY_BUFFER_SIZE 4096u

static int iso_ready = 0;
static uint32_t root_extent = 0;
static uint32_t root_size = 0;

static uint32_t iso_u32(const uint8_t *value) {
    return (uint32_t)value[0] | ((uint32_t)value[1] << 8) |
           ((uint32_t)value[2] << 16) | ((uint32_t)value[3] << 24);
}

static int iso_name_equal(const char *left, const uint8_t *right, uint8_t length) {
    size_t left_length = strlen(left);
    if (left_length > length) return 0;
    for (size_t index = 0; index < left_length; index++) {
        char a = left[index];
        char b = (char)right[index];
        if (a >= 'a' && a <= 'z') a = (char)(a - 'a' + 'A');
        if (b >= 'a' && b <= 'z') b = (char)(b - 'a' + 'A');
        if (a != b) return 0;
    }
    // ISO9660 نام‌ها را با ";1" ذخیره می‌کند (نسخه فایل)
    return left_length == length || (left_length + 2 == length &&
           right[left_length] == ';' && right[left_length + 1] == '1');
}

static int iso_record_valid(const uint8_t *record, uint32_t remaining) {
    return remaining > 0 && record[0] >= 34 && record[0] <= remaining;
}

void iso9660_init(void) {
    uint8_t sector[ISO_SECTOR_SIZE];
    iso_ready = 0;
    if (!cdrom_read_sector(ISO_PVD_SECTOR, sector)) return;
    if (sector[0] != 1 || sector[1] != 'C' || sector[2] != 'D' ||
        sector[3] != '0' || sector[4] != '0' || sector[5] != '1') return;

    const uint8_t *root = sector + ISO_ROOT_RECORD_OFFSET;
    if (root[0] < 34) return;
    root_extent = iso_u32(root + 2);
    root_size = iso_u32(root + 10);
    if (root_extent == 0 || root_size == 0) return;
    iso_ready = 1;
}

int iso9660_available(void) {
    return iso_ready;
}

static int iso_read_directory(uint32_t extent, uint32_t size, uint8_t *directory) {
    uint32_t sectors = (size + ISO_SECTOR_SIZE - 1u) / ISO_SECTOR_SIZE;
    if (size > ISO_DIRECTORY_BUFFER_SIZE || sectors == 0) return 0;
    for (uint32_t sector = 0; sector < sectors; sector++) {
        if (!cdrom_read_sector(extent + sector,
                               directory + sector * ISO_SECTOR_SIZE)) return 0;
    }
    return 1;
}

static int iso_find_named_entry(uint32_t extent, uint32_t size, const char *name,
                                uint32_t *found_extent, uint32_t *found_size,
                                int *is_directory) {
    uint8_t directory[ISO_DIRECTORY_BUFFER_SIZE];
    if (!iso_read_directory(extent, size, directory)) return 0;

    uint32_t offset = 0;
    while (offset < size) {
        uint8_t length = directory[offset];
        if (length == 0) {
            // ورودی خالی، برو به رکورد بعدی
            offset++;
            continue;
        }
        if (!iso_record_valid(directory + offset, size - offset)) return 0;
        uint8_t name_length = directory[offset + 32];
        const uint8_t *record_name = directory + offset + 33;
        if (name_length > 0 && record_name[0] != 0 && record_name[0] != 1 &&
            iso_name_equal(name, record_name, name_length)) {
            if (found_extent) *found_extent = iso_u32(directory + offset + 2);
            if (found_size) *found_size = iso_u32(directory + offset + 10);
            if (is_directory) *is_directory = (directory[offset + 25] & 2) != 0;
            return 1;
        }
        offset += length;
    }
    return 0;
}

static int iso_next_path_part(const char **path, char *part, size_t part_size) {
    while (**path == '/') (*path)++;
    if (**path == 0) return 0;
    size_t length = 0;
    while (**path && **path != '/') {
        if (length + 1 >= part_size) return 0;
        part[length++] = *(*path)++;
    }
    part[length] = 0;
    return 1;
}

static int iso_resolve(const char *path, uint32_t *extent, uint32_t *size,
                       int *is_directory) {
    const char *cursor = path ? path : "/";
    char part[64];
    uint32_t current_extent = root_extent;
    uint32_t current_size = root_size;
    int current_is_directory = 1;

    while (iso_next_path_part(&cursor, part, sizeof(part))) {
        if (!current_is_directory || !iso_find_named_entry(current_extent, current_size,
                                                            part, &current_extent,
                                                            &current_size,
                                                            &current_is_directory)) {
            return 0;
        }
    }
    if (extent) *extent = current_extent;
    if (size) *size = current_size;
    if (is_directory) *is_directory = current_is_directory;
    return 1;
}

int iso9660_list_dir(const char *path, char *buffer, size_t buffer_size) {
    uint32_t extent, size;
    int is_directory;
    if (!buffer || buffer_size == 0 || !iso_resolve(path, &extent, &size, &is_directory) ||
        !is_directory) return 0;

    uint8_t directory[ISO_DIRECTORY_BUFFER_SIZE];
    size_t output = 0;
    if (!iso_read_directory(extent, size, directory)) return 0;
    uint32_t offset = 0;
    while (offset < size) {
        uint8_t length = directory[offset];
        if (length == 0) {
            offset++;
            continue;
        }
        if (!iso_record_valid(directory + offset, size - offset)) return 0;
        uint8_t name_length = directory[offset + 32];
        const uint8_t *name = directory + offset + 33;
        if (name_length > 0 && name[0] != 0 && name[0] != 1) {
            size_t copy_length = name_length;
            if (copy_length >= 2 && name[copy_length - 2] == ';' &&
                name[copy_length - 1] == '1') copy_length -= 2;
            if (output + copy_length + 1 >= buffer_size) break;
            memcpy(buffer + output, name, copy_length);
            output += copy_length;
            buffer[output++] = '\n';
        }
        offset += length;
    }
    if (output == 0) return 0;
    buffer[output] = 0;
    return (int)output;
}

int iso9660_list_entries(const char *path, fs_entry_view_t *entries, int max) {
    uint32_t extent, size;
    int is_directory;
    if (!entries || max <= 0) return 0;
    if (!iso_resolve(path, &extent, &size, &is_directory) || !is_directory) {
        return 0;
    }

    uint8_t directory[ISO_DIRECTORY_BUFFER_SIZE];
    if (!iso_read_directory(extent, size, directory)) return 0;

    const char *parent = (path && path[0]) ? path : "/";
    int count = 0;
    uint32_t offset = 0;
    while (offset < size && count < max) {
        uint8_t length = directory[offset];
        if (length == 0) {
            offset++;
            continue;
        }
        if (!iso_record_valid(directory + offset, size - offset)) break;
        uint8_t name_length = directory[offset + 32];
        const uint8_t *name = directory + offset + 33;
        if (name_length > 0 && name[0] != 0 && name[0] != 1) {
            size_t copy_length = name_length;
            if (copy_length >= 2 && name[copy_length - 2] == ';' &&
                name[copy_length - 1] == '1') copy_length -= 2;

            fs_entry_view_t *entry = &entries[count];
            memset(entry, 0, sizeof(*entry));

            /* Build the full path so the file manager's parent filtering
               and display-name stripping work exactly as on the HDD. */
            size_t used = 0;
            int needs_slash = !(parent[0] == '/' && parent[1] == 0);
            while (parent[used] != 0 && used < FS_MAX_NAME_LEN - 1u) {
                entry->name[used] = parent[used];
                used++;
            }
            if (needs_slash && used < FS_MAX_NAME_LEN - 1u) {
                entry->name[used++] = '/';
            }
            size_t room = FS_MAX_NAME_LEN - 1u - used;
            size_t take = copy_length < room ? copy_length : room;
            memcpy(entry->name + used, name, take);
            entry->name[used + take] = 0;

            entry->size = iso_u32(directory + offset + 10);
            entry->is_directory = (directory[offset + 25] & 2) != 0;
            count++;
        }
        offset += length;
    }
    return count;
}

int iso9660_read_file(const char *name, char *buffer, size_t buffer_size,
                      size_t *out_size) {
    uint32_t extent, file_size;
    int is_directory;
    if (!name || !buffer || buffer_size < 2 ||
        !iso_resolve(name, &extent, &file_size, &is_directory) || is_directory) return 0;
    {
            size_t copy_size = file_size < buffer_size - 1 ? file_size : buffer_size - 1;
            uint8_t sector[ISO_SECTOR_SIZE];
            size_t copied = 0;
            while (copied < copy_size) {
                if (!cdrom_read_sector(extent + (uint32_t)(copied / ISO_SECTOR_SIZE), sector)) return 0;
                size_t chunk = copy_size - copied;
                if (chunk > ISO_SECTOR_SIZE) chunk = ISO_SECTOR_SIZE;
                memcpy(buffer + copied, sector, chunk);
                copied += chunk;
            }
            buffer[copied] = 0;
            if (out_size) *out_size = copied;
            return 1;
    }
}