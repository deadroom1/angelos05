#ifndef APPS_NOTEPAD_HPP
#define APPS_NOTEPAD_HPP

#include "../../lib/types.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Runs the notepad editor on /NOTES.TXT until the user leaves it. */
void notepad_run(void);

/* Runs the notepad editor on an explicit AngelFS path. The path must be a
   full path such as "/NOTES.TXT" and is copied internally. */
void notepad_run_file(const char *path);

/* Shows `size` bytes of `data` as a read-only document (used for files on
   the CD, which cannot be saved). `label` appears in the title bar. */
void notepad_view_buffer(const char *label, const char *data, size_t size);

#ifdef __cplusplus
}
#endif

#endif
