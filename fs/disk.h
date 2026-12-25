#ifndef FS_DISK_H
#define FS_DISK_H

#include "../lib/types.h"

#ifdef __cplusplus
extern "C" {
#endif

#define FS_DISK_BLOCK_SIZE 512u

/* Size in blocks of a legacy (v5) volume and of the unit-test mock disk. */
#define FS_DISK_BLOCK_COUNT 128u

/* Hard cap on the detected disk size. The allocation bitmap lives in RAM
 * (one bit per block), so 4 GiB costs 1 MiB of .bss. The cap must stay a
 * multiple of 4096 blocks so the bitmap array always holds whole sectors. */
#define FS_DISK_MAX_BLOCK_COUNT 8388608u

void fs_disk_init(void);
int fs_disk_available(void);

/* Sectors the attached disk reports (IDENTIFY words 60-61, CHS fallback),
 * clamped to FS_DISK_MAX_BLOCK_COUNT. Unit tests provide their own copy. */
uint32_t fs_disk_block_count(void);

int fs_disk_read(uint32_t block, void *buffer, size_t size);
int fs_disk_write(uint32_t block, const void *buffer, size_t size);

/* Last ATA failure, for diagnostics: the status register byte and the stage
 * of the transfer that failed (see the ATA_STAGE_* values in disk.c). The
 * format dialog prints both so a failure on real hardware can be reported
 * instead of guessed at. */
uint8_t fs_disk_last_status(void);
uint8_t fs_disk_last_stage(void);

#ifdef __cplusplus
}
#endif

#endif
