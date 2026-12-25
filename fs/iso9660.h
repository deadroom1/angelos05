#ifndef FS_ISO9660_H
#define FS_ISO9660_H

#include "../lib/types.h"
#include "inode.h"

#ifdef __cplusplus
extern "C" {
#endif

void iso9660_init(void);
int iso9660_available(void);
int iso9660_list_dir(const char *path, char *buffer, size_t buffer_size);
int iso9660_read_file(const char *name, char *buffer, size_t buffer_size,
                      size_t *out_size);

/* Fills `entries` with up to `max` children of directory `path`. Names are
   full paths (like the AngelFS listing) so the file manager can filter and
   display them the same way on both volumes. Returns the entry count. */
int iso9660_list_entries(const char *path, fs_entry_view_t *entries, int max);

#ifdef __cplusplus
}
#endif

#endif
