#include "disk.h"
#include "../arch/i386/ports.h"

#define ATA_DATA 0x1F0
#define ATA_ERROR 0x1F1
#define ATA_SECTOR_COUNT 0x1F2
#define ATA_LBA_LOW 0x1F3
#define ATA_LBA_MID 0x1F4
#define ATA_LBA_HIGH 0x1F5
#define ATA_DRIVE 0x1F6
#define ATA_STATUS 0x1F7
#define ATA_COMMAND 0x1F7
#define ATA_CMD_IDENTIFY 0xEC
#define ATA_CMD_READ 0x20
#define ATA_CMD_WRITE 0x30
#define ATA_CMD_CACHE_FLUSH 0xE7
#define ATA_STATUS_ERR 0x01
#define ATA_STATUS_DRQ 0x08
#define ATA_STATUS_BUSY 0x80
#define ATA_CONTROL 0x3F6
#define ATA_SOFT_RESET 0x04
#define ATA_RETRIES 3u

/* Failure stages reported through fs_disk_last_stage(). */
#define ATA_STAGE_NONE 0u
#define ATA_STAGE_IDENTIFY 1u    /* IDENTIFY never produced data */
#define ATA_STAGE_NOT_READY 2u   /* BUSY never cleared */
#define ATA_STAGE_DRQ 3u         /* drive never asked for the data */
#define ATA_STAGE_COMPLETE 4u    /* written sector never completed */

static int disk_ready = 0;
/* Set from the IDENTIFY words: only drives that advertise a write cache
 * need FLUSH CACHE. Emulations without one (PCem) may react to the unknown
 * command badly, so it is not issued "just in case". */
static int ata_write_cache = 0;
/* Sectors visible on the bus; the legacy 128-sector value is only the
 * fallback for disks that report neither LBA nor CHS sizes. */
static uint32_t disk_blocks = FS_DISK_BLOCK_COUNT;
static uint8_t disk_last_status = 0;
static uint8_t disk_last_stage = ATA_STAGE_NONE;

static int ata_wait(uint8_t mask, uint8_t value) {
    for (uint32_t attempt = 0; attempt < 1000000u; attempt++) {
        uint8_t status = inb(ATA_STATUS);
        if (status & ATA_STATUS_ERR) return 0;
        if ((status & mask) == value) return 1;
    }
    return 0;
}

/* The ATA spec allows 400 ns after a command before the status register
 * reflects it. Four status reads cover that delay and give slower
 * emulations (PCem) time to latch the command before the first check. */
static void ata_settle(void) {
    (void)inb(ATA_STATUS);
    (void)inb(ATA_STATUS);
    (void)inb(ATA_STATUS);
    (void)inb(ATA_STATUS);
}

static int ata_fail(uint8_t stage) {
    disk_last_status = inb(ATA_STATUS);
    disk_last_stage = stage;
    return 0;
}

static void ata_reset(void) {
    outb(ATA_CONTROL, ATA_SOFT_RESET);
    for (volatile uint32_t delay = 0; delay < 10000u; delay++) {
    }
    outb(ATA_CONTROL, 0);
}

static int ata_identify(void) {
    for (uint32_t attempt = 0; attempt < ATA_RETRIES; attempt++) {
        outb(ATA_DRIVE, 0xE0);
        outb(ATA_SECTOR_COUNT, 0);
        outb(ATA_LBA_LOW, 0);
        outb(ATA_LBA_MID, 0);
        outb(ATA_LBA_HIGH, 0);
        outb(ATA_COMMAND, ATA_CMD_IDENTIFY);
        ata_settle();

        uint8_t status = inb(ATA_STATUS);
        if (status != 0 && ata_wait(ATA_STATUS_BUSY, 0) &&
            (inb(ATA_STATUS) & ATA_STATUS_DRQ)) {
            uint16_t identify[256];
            for (uint32_t word = 0; word < 256; word++) {
                identify[word] = inw(ATA_DATA);
            }

            /* Words 60-61 carry the total number of LBA28 sectors. Older
             * disks only answer with the CHS geometry (words 1/3/6);
             * anything else falls back to the legacy 128-sector volume. */
            uint32_t sectors =
                ((uint32_t)identify[61] << 16) | (uint32_t)identify[60];
            if (sectors == 0) {
                sectors = (uint32_t)identify[1] * (uint32_t)identify[3] *
                          (uint32_t)identify[6];
            }
            if (sectors == 0) sectors = FS_DISK_BLOCK_COUNT;
            if (sectors > FS_DISK_MAX_BLOCK_COUNT) {
                sectors = FS_DISK_MAX_BLOCK_COUNT;
            }
            disk_blocks = sectors;
            /* Words 82/85 bit 5: WRITE CACHE supported/enabled. */
            ata_write_cache =
                (((identify[82] | identify[85]) & 0x0020u) != 0);
            return 1;
        }

        disk_last_status = status;
        disk_last_stage = ATA_STAGE_IDENTIFY;
        for (volatile uint32_t delay = 0; delay < 100000u; delay++) {
        }
        ata_reset();
    }
    return 0;
}

static int ata_transfer(uint32_t block, void *buffer, int write) {
    if (block >= disk_blocks || !buffer || !disk_ready) return 0;

    for (uint32_t retry = 0; retry < ATA_RETRIES; retry++) {
    /* A stale error flag (for example from a FLUSH CACHE the drive does
       not support) would fail every wait below before the command even
       starts - clear it by reading status and the error register first. */
    (void)inb(ATA_STATUS);
    (void)inb(ATA_ERROR);
    outb(ATA_DRIVE, (uint8_t)(0xE0 | ((block >> 24) & 0x0F)));
    outb(ATA_SECTOR_COUNT, 1);
    outb(ATA_LBA_LOW, (uint8_t)block);
    outb(ATA_LBA_MID, (uint8_t)(block >> 8));
    outb(ATA_LBA_HIGH, (uint8_t)(block >> 16));
    outb(ATA_COMMAND, write ? ATA_CMD_WRITE : ATA_CMD_READ);
    ata_settle();

    if (!ata_wait(ATA_STATUS_BUSY, 0)) {
        ata_fail(ATA_STAGE_NOT_READY);
        ata_reset();
        continue;
    }
    if (!ata_wait(ATA_STATUS_DRQ, ATA_STATUS_DRQ)) {
        ata_fail(ATA_STAGE_DRQ);
        ata_reset();
        continue;
    }

    if (write) {
        const uint16_t *words = (const uint16_t *)buffer;
        for (uint32_t word = 0; word < FS_DISK_BLOCK_SIZE / 2; word++) {
            outw(ATA_DATA, words[word]);
        }
        /* The drive raises BUSY the moment it has taken the whole sector
         * and clears it only when the sector is really stored; DRQ is
         * already clear inside that window. Waiting for DRQ alone therefore
         * returns while the write is still pending, and the next command
         * then races it: PCem keeps one completion timer per channel and
         * re-uses it for the next command, so a command issued that early
         * replaces the pending write - the sector is never written and the
         * following read hands back the untouched, zeroed sector (shown in
         * the install report as "diff@0 g=00000000"). Wait until neither
         * BUSY nor DRQ is set. */
        if (!ata_wait(ATA_STATUS_BUSY | ATA_STATUS_DRQ, 0)) {
            ata_fail(ATA_STAGE_COMPLETE);
            ata_reset();
            continue;
        }
        /* FLUSH CACHE: only drives that advertise a write cache get it -
         * a drive without one answers with an error, and some emulations
         * (PCem) react to the unsupported command badly, which then makes
         * every following transfer lose data. The sector is on the platter
         * by the time DRQ cleared anyway. */
        if (ata_write_cache) {
            outb(ATA_COMMAND, ATA_CMD_CACHE_FLUSH);
            ata_settle();
            (void)ata_wait(ATA_STATUS_BUSY, 0);
        }
        (void)inb(ATA_STATUS);
        (void)inb(ATA_ERROR);
        return 1;
    }

    uint16_t *words = (uint16_t *)buffer;
    for (uint32_t word = 0; word < FS_DISK_BLOCK_SIZE / 2; word++) {
        words[word] = inw(ATA_DATA);
    }
    /* The read command must be finished before the next one is issued:
       drain anything the drive still offers and wait for DRQ to clear.
       Returning mid-command lets the next READ race this one, which is
       exactly where a slower emulation (PCem) hands back wrong data. */
    int completed = 1;
    int drained = 0;
    for (uint32_t extra = 0; extra < 8192u; extra++) {
        uint8_t status = inb(ATA_STATUS);
        if (status & ATA_STATUS_ERR) {
            ata_fail(ATA_STAGE_COMPLETE);
            completed = 0;
            break;
        }
        if ((status & ATA_STATUS_DRQ) == 0) {
            drained = 1;
            break;
        }
        (void)inw(ATA_DATA);
    }
    if (!drained) {
        ata_fail(ATA_STAGE_COMPLETE);
        completed = 0;
    }
    (void)ata_wait(ATA_STATUS_BUSY, 0);
    if (!completed) continue;
    return 1;
    }
    return 0;
}

void fs_disk_init(void) {
    if (disk_ready) return;
    disk_blocks = FS_DISK_BLOCK_COUNT;
    ata_write_cache = 0;
    disk_ready = ata_identify();
}

int fs_disk_available(void) {
    return disk_ready;
}

uint32_t fs_disk_block_count(void) {
    return disk_blocks;
}

int fs_disk_read(uint32_t block, void *buffer, size_t size) {
    if (buffer == NULL || size > FS_DISK_BLOCK_SIZE) {
        return 0;
    }
    uint8_t sector[FS_DISK_BLOCK_SIZE];
    if (!ata_transfer(block, sector, 0)) return 0;
    for (size_t index = 0; index < size; index++) {
        ((uint8_t *)buffer)[index] = sector[index];
    }
    return 1;
}

int fs_disk_write(uint32_t block, const void *buffer, size_t size) {
    if (buffer == NULL || size > FS_DISK_BLOCK_SIZE) {
        return 0;
    }
    uint8_t sector[FS_DISK_BLOCK_SIZE] = {0};
    for (size_t index = 0; index < size; index++) {
        sector[index] = ((const uint8_t *)buffer)[index];
    }
    return ata_transfer(block, sector, 1);
}

uint8_t fs_disk_last_status(void) {
    return disk_last_status;
}

uint8_t fs_disk_last_stage(void) {
    return disk_last_stage;
}
