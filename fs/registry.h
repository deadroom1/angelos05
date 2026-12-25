#ifndef FS_REGISTRY_H
#define FS_REGISTRY_H

#include "../lib/types.h"

/* The registry is stored as plain .rgs text files. The boot CD carries the
 * canonical copies and they are seeded onto the HDD volume at start-up. */

#ifdef __cplusplus
extern "C" {
#endif

#define REGISTRY_SYSTEM_PATH "/SYSTEM.RGS"
#define REGISTRY_USER_PATH   "/USER.RGS"

/* Copies the .rgs files from the boot CD onto the HDD volume.
 *
 * SYSTEM.RGS is refreshed on every boot: the registry editor treats it as
 * read-only, so the CD stays the single source of truth for it.
 * USER.RGS is only written when it is missing, so edits made with the
 * registry editor survive a reboot.
 *
 * Returns the number of files written. */
int registry_seed_from_cd(void);

/* Resolve the active path for system/user registry (FAT32 uses /registry/...). */
const char *registry_system_path(void);
const char *registry_user_path(void);

/* Read a key value from a .rgs file. Returns 1 on found. */
int registry_get_value(const char *path, const char *section, const char *key,
                       char *out, uint32_t out_size);
int registry_get_bool(const char *path, const char *section, const char *key,
                      int default_value);
uint32_t registry_get_uint(const char *path, const char *section, const char *key,
                           uint32_t default_value);

/* Read system registry and apply/log known settings. */
void registry_apply_system(void);

#ifdef __cplusplus
}
#endif

#endif
