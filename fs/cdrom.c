#include "cdrom.h"
#include "../arch/i386/ports.h"

#define CD_DATA 0x170
#define CD_ERROR 0x171
#define CD_FEATURES 0x171
#define CD_SECTOR_COUNT 0x172
#define CD_LBA_LOW 0x173
#define CD_LBA_MID 0x174
#define CD_LBA_HIGH 0x175
#define CD_DRIVE 0x176
#define CD_STATUS 0x177
#define CD_COMMAND 0x177
#define CD_CONTROL 0x376
#define ATA_CMD_IDENTIFY_PACKET 0xA1
#define ATA_CMD_PACKET 0xA0
#define ATAPI_READ12 0xA8
#define STATUS_ERR 0x01
#define STATUS_DRQ 0x08
#define STATUS_BUSY 0x80
#define ATAPI_RETRIES 3u
#define CD_SECTOR_SIZE 2048u

static int cd_ready = 0;

static int cd_wait(uint8_t mask, uint8_t value) {
    for (uint32_t attempt = 0; attempt < 1000000u; attempt++) {
        uint8_t status = inb(CD_STATUS);
        if (status & STATUS_ERR) return 0;
        if ((status & mask) == value) return 1;
    }
    return 0;
}

/* The ATA spec allows 400 ns after a command before the status register
 * reflects it. Four status reads cover that delay and give slower
 * emulations (PCem) time to latch the command before the first check. */
static void cd_settle(void) {
    (void)inb(CD_STATUS);
    (void)inb(CD_STATUS);
    (void)inb(CD_STATUS);
    (void)inb(CD_STATUS);
}

void cdrom_init(void) {
    cd_ready = 0;
    outb(CD_CONTROL, 0x02);
    outb(CD_DRIVE, 0xA0);
    outb(CD_COMMAND, ATA_CMD_IDENTIFY_PACKET);
    cd_settle();
    if (inb(CD_STATUS) == 0 || !cd_wait(STATUS_BUSY, 0)) return;
    if ((inb(CD_STATUS) & STATUS_DRQ) == 0) return;
    for (uint32_t word = 0; word < 256; word++) (void)inw(CD_DATA);
    /* Drain complete: wait for the identify command to finish so the first
       READ packet is not issued while it is still completing. */
    (void)cd_wait(STATUS_BUSY, 0);
    cd_ready = 1;
}

int cdrom_available(void) {
    return cd_ready;
}

int cdrom_read_sector(uint32_t sector, void *buffer) {
    if (!cd_ready || !buffer) return 0;

    for (uint32_t retry = 0; retry < ATAPI_RETRIES; retry++) {

    /* Reading the status register drops a stale error flag from the
       previous command; then make sure that command has really finished. */
    (void)inb(CD_STATUS);
    if (!cd_wait(STATUS_BUSY, 0)) continue;

    uint8_t packet[12] = {0};
    packet[0] = ATAPI_READ12;
    packet[2] = (uint8_t)(sector >> 24);
    packet[3] = (uint8_t)(sector >> 16);
    packet[4] = (uint8_t)(sector >> 8);
    packet[5] = (uint8_t)sector;
    packet[9] = 1;

    /* ATAPI renames the Cylinder registers: Cylinder Low = Byte Count Low
       (0x174), Cylinder High = Byte Count High (0x175); Sector Count and
       LBA Low are unused for packet devices. The old code left the byte
       count at whatever the IDENTIFY signature had put there (0x14 / 0xEB),
       so PCem planned a 60 KB transfer, our 2 KB read never saw DRQ clear
       and every CD read failed - QEMU ignores the count and hid the bug. */
    outb(CD_FEATURES, 0);                       /* 0 = PIO transfer */
    outb(CD_SECTOR_COUNT, 0);                   /* unused (interrupt reason) */
    outb(CD_LBA_LOW, 0);                        /* unused */
    outb(CD_LBA_MID, (uint8_t)(CD_SECTOR_SIZE & 0xFF));   /* byte count low */
    outb(CD_LBA_HIGH, (uint8_t)(CD_SECTOR_SIZE >> 8));    /* byte count high */
    outb(CD_DRIVE, 0xA0);
    outb(CD_COMMAND, ATA_CMD_PACKET);
    cd_settle();
    if (!cd_wait(STATUS_BUSY, 0)) continue;
    if (!cd_wait(STATUS_DRQ, STATUS_DRQ)) continue;

    for (uint32_t word = 0; word < sizeof(packet) / 2; word++) {
        outw(CD_DATA, (uint16_t)packet[word * 2] |
                      ((uint16_t)packet[word * 2 + 1] << 8));
    }
    cd_settle();
    if (!cd_wait(STATUS_BUSY, 0)) continue;
    if (!cd_wait(STATUS_DRQ, STATUS_DRQ)) continue;

    uint16_t *words = (uint16_t *)buffer;
    for (uint32_t word = 0; word < CD_SECTOR_SIZE / 2; word++) {
        words[word] = inw(CD_DATA);
    }

    /* If the drive still holds data (a byte count we got wrong), drain it
       instead of leaving DRQ set for the next packet - that stale DRQ is
       what killed the state machine on PCem. Then wait for the command to
       finish before returning: the next packet must not be issued while
       this one is still completing. */
    for (uint32_t extra = 0; extra < 8192u; extra++) {
        uint8_t status = inb(CD_STATUS);
        if (status & STATUS_ERR) return 0;
        if ((status & STATUS_DRQ) == 0) break;
        (void)inw(CD_DATA);
    }
    if (!cd_wait(STATUS_DRQ, 0)) return 0;
    if (!cd_wait(STATUS_BUSY, 0)) return 0;
    return 1;
    }
    return 0;
}
