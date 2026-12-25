#ifndef FS_INSTALL_H
#define FS_INSTALL_H

#include "../lib/types.h"

/* The boot CD carries the whole OS payload: the registry files, the ring 3
 * programs and the default user data. install_seed_from_cd() copies them
 * onto the HDD volume so a blank disk becomes a working install. */

#ifdef __cplusplus
extern "C" {
#endif

/* Boot progress on screen: PCem (and other machines without a serial log)
 * can follow the install - row 17 names the file, row 16 the operation
 * (read from CD / write to HDD), so a crash shows its exact location. */
void install_trace_at(int row, const char *action, const char *name);

/* Records a failed install step on screen (row 16) and in the boot report.
 * detail is appended to the report line (e.g. "diff@512") or NULL. */
void install_record_failure(const char *action, const char *name,
                            const char *detail);

/* Reads the file back and records "size A/B", "rderr@N" or "diff@N" when it
 * does not match the data that was just written. 1 = really on the volume. */
int install_verify_file(const char *volume_path, const char *data,
                        size_t size);

/* "read /settings.elf; write /NOTES.TXT; " - NULL when every file landed. */
const char *install_failure_report(void);

/* Copies the payload from the boot CD onto the volume. Returns the number
 * of files that were actually written. */
int install_seed_from_cd(void);

#ifdef __cplusplus
}
#endif

#endif
