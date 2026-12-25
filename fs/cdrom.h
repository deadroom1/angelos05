#ifndef FS_CDROM_H
#define FS_CDROM_H

#include "../lib/types.h"

void cdrom_init(void);
int cdrom_available(void);
int cdrom_read_sector(uint32_t sector, void *buffer);

#endif
