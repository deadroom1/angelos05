#include "ata.h"
#include "../arch/i386/ports.h"
#include "../utils/log.h"

#define ATA_DATA 0x1F0
#define ATA_SECCOUNT 0x1F2
#define ATA_LBA_LO 0x1F3
#define ATA_LBA_MID 0x1F4
#define ATA_LBA_HI 0x1F5
#define ATA_DRIVE 0x1F6
#define ATA_COMMAND 0x1F7
#define ATA_STATUS 0x1F7
#define ATA_ALT_STATUS 0x3F6

static int ata_present = 0;

static void ata_io_wait(void) {
    (void)inb(ATA_ALT_STATUS);
    (void)inb(ATA_ALT_STATUS);
    (void)inb(ATA_ALT_STATUS);
    (void)inb(ATA_ALT_STATUS);
}

static int ata_wait_bsy(void) {
    for (int i = 0; i < 1000000; i++) {
        uint8_t s = inb(ATA_ALT_STATUS);
        if (!(s & 0x80)) return 1;
    }
    return 0;
}

static int ata_wait_drq(void) {
    for (int i = 0; i < 1000000; i++) {
        uint8_t s = inb(ATA_ALT_STATUS);
        if (s & 0x01) return 0; /* ERR */
        if (s & 0x80) continue;  /* BSY */
        if (s & 0x08) return 1;  /* DRQ */
    }
    return 0;
}

int ata_init(void) {
    if (ata_present) return 1;

    outb(ATA_DRIVE, 0xA0);
    outb(ATA_SECCOUNT, 0);
    outb(ATA_LBA_LO, 0);
    outb(ATA_LBA_MID, 0);
    outb(ATA_LBA_HI, 0);
    outb(ATA_COMMAND, 0xEC); /* IDENTIFY */

    uint8_t status = inb(ATA_STATUS);
    if (status == 0) { ata_present = 0; return 0; }
    if (!ata_wait_bsy()) { ata_present = 0; return 0; }

    /* check for non-ATA devices */
    if (inb(ATA_LBA_MID) != 0 || inb(ATA_LBA_HI) != 0) { ata_present = 0; return 0; }
    if (!ata_wait_drq()) { ata_present = 0; return 0; }

    /* read identify data */
    for (int i = 0; i < 256; i++) { (void)inw(ATA_DATA); }
    ata_present = 1;
    log_info("ATA primary master detected");
    return 1;
}

int ata_is_present(void) { return ata_present; }

int ata_read28(uint32_t lba, uint8_t count, void *buffer) {
    uint16_t *buf = (uint16_t *)buffer;
    if (!ata_present || count == 0) return 0;

    if (!ata_wait_bsy()) return 0;
    outb(ATA_DRIVE, 0xE0 | ((lba >> 24) & 0x0F));
    outb(ATA_SECCOUNT, count);
    outb(ATA_LBA_LO, (uint8_t)lba);
    outb(ATA_LBA_MID, (uint8_t)(lba >> 8));
    outb(ATA_LBA_HI, (uint8_t)(lba >> 16));
    outb(ATA_COMMAND, 0x20); /* READ SECTORS */

    for (int s = 0; s < count; s++) {
        if (!ata_wait_bsy()) return 0;
        if (!ata_wait_drq()) return 0;
        for (int i = 0; i < 256; i++) {
            buf[s * 256 + i] = inw(ATA_DATA);
        }
    }
    return 1;
}
int ata_write28(uint32_t lba, uint8_t count, const void *buffer) {
    const uint16_t *buf = (const uint16_t *)buffer;
    if (!ata_present || count == 0) return 0;

    if (!ata_wait_bsy()) return 0;
    outb(ATA_DRIVE, 0xE0 | ((lba >> 24) & 0x0F));
    ata_io_wait();
    outb(ATA_SECCOUNT, count);
    outb(ATA_LBA_LO, (uint8_t)lba);
    outb(ATA_LBA_MID, (uint8_t)(lba >> 8));
    outb(ATA_LBA_HI, (uint8_t)(lba >> 16));
    outb(ATA_COMMAND, 0x30); /* WRITE SECTORS */

    for (int s = 0; s < count; s++) {
        if (!ata_wait_bsy()) { log_info("ata_write: bsy timeout before drq"); return 0; }
        if (!ata_wait_drq()) { log_info("ata_write: drq timeout/err"); return 0; }
        for (int i = 0; i < 256; i++) {
            outw(ATA_DATA, buf[s * 256 + i]);
        }
        ata_io_wait();
        if (!ata_wait_bsy()) { log_info("ata_write: bsy timeout after data"); return 0; }
        uint8_t st = inb(ATA_STATUS); /* clears IRQ */
        if (st & 0x01) { log_info("ata_write: ERR status"); return 0; }
        if (st & 0x20) { log_info("ata_write: DF status"); return 0; }
    }

    /* Flush write cache so PCem/real disks commit sectors before reboot. */
    outb(ATA_COMMAND, 0xE7);
    ata_io_wait();
    ata_wait_bsy();
    (void)inb(ATA_STATUS);
    return 1;
}