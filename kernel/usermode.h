#ifndef KERNEL_USERMODE_H
#define KERNEL_USERMODE_H

#include "../lib/types.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Reads an ELF from AngelFS, maps it into a fresh user address space and
   starts it as a task.

   Returns the task slot, or a negative error:
     -1 no resources left (page directory, frames or task slot)
     -2 the file is missing or unreadable
     -3 AngelFS is not available
     -4 the file is not a loadable i386 executable */
int usermode_exec(const char *path, int argc, char **argv);

/* Called from SYS_EXIT. Never returns. */
void usermode_exit(int code);

/* Blocks the caller until the task in `slot` has finished, and returns its
   exit code (-1 when the slot is not a finished task). */
int usermode_wait(int slot);

#ifdef __cplusplus
}
#endif

#endif
