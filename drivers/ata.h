#ifndef ATA_H
#define ATA_H

#include "types.h"

int ata_init(void);
int ata_read28(uint32_t lba, uint8_t count, void *buffer);
int ata_write28(uint32_t lba, uint8_t count, const void *buffer);
int ata_is_present(void);

#endif