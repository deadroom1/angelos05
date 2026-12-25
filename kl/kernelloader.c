#include "kernelloader.h"
#include "config.h"
#include "../drivers/vga.h"
#include "../drivers/serial.h"
#include "../drivers/keyboard.h"
#include "../drivers/ata.h"
#include "../fs/inode.h"
#include "../fs/disk.h"
#include "../fs/ft32/fat32.h"
#include "../arch/i386/ports.h"
#include "../UI/includes/render.hpp"

#define MULTIBOOT2_BOOTLOADER_MAGIC 0x36D76289

static void kl_delay(uint32_t ms) {
    /* Push whatever was just drawn to the screen before pausing. */
    render_present_if_dirty();
    volatile uint32_t i;
    for (i = 0; i < ms * 5000; i++) {
        __asm__ volatile ("nop");
    }
}

static void kl_puts(const char *s) {
    vga_puts(s);
    serial_puts(s);
}

static void kl_clear_blue(void) {
    vga_set_color(COLOR_WHITE, COLOR_BLUE);
    vga_clear();
    vga_set_color(COLOR_WHITE, COLOR_BLUE);
}

static void kl_bsod(const char *reason) {
    kl_clear_blue();
    vga_set_color(COLOR_WHITE, COLOR_BLUE);
    vga_puts("\n");
    vga_puts("  METRO-OS BSOD\n");
    vga_puts("  --------------------------------------------------\n");
    vga_puts("  Kernel Loader stopped the boot process.\n\n");
    vga_puts("  Reason: ");
    vga_puts(reason);
    vga_puts("\n\n");
    vga_puts("  System halted. Please restart.\n");

    serial_puts("BSOD: ");
    serial_puts(reason);
    serial_puts("\n");
    serial_puts("System halted.\n");

    render_present();
    for (;;) {
        __asm__ volatile ("cli; hlt");
    }
}

static void kl_print_status(int ok) {
    vga_set_color(COLOR_WHITE, COLOR_BLUE);
    vga_puts("[");
    if (ok) {
        vga_set_color(COLOR_LGREEN, COLOR_BLUE);
        vga_puts("PASS!");
    } else {
        vga_set_color(COLOR_LRED, COLOR_BLUE);
        vga_puts("FAIL!");
    }
    vga_set_color(COLOR_WHITE, COLOR_BLUE);
    vga_puts("]\n");

    serial_puts(ok ? "[PASS!]\n" : "[FAIL!]\n");
}

static int kl_check_drivers(void) {
    /* Probe the active text backing store: the VGA text cell in graphics
       mode lives in kernel RAM, in text mode at 0xB8000. */
    uint16_t old = vga_get_cell(0, 0);
    vga_putc_at(0, 0, 'A', 0x1F);
    uint16_t readback = vga_get_cell(0, 0);
    vga_putc_at(0, 0, (char)(old & 0xFF), (uint8_t)(old >> 8));
    if (readback != (uint16_t)0x1F41) return 0;
    return 1;
}

static int kl_check_kernel(void) {
    uint16_t cs = 0;
    __asm__ volatile ("mov %%cs, %0" : "=r"(cs));
    if ((cs & 0x3) != 0) return 0;
    return 1;
}

static int kl_check_multiboot(uint32_t magic, void *mboot) {
    if (magic != MULTIBOOT2_BOOTLOADER_MAGIC) return 0;
    if (mboot == 0) return 0;
    return 1;
}

static void kl_line(const char *label) {
    vga_set_color(COLOR_WHITE, COLOR_BLUE);
    kl_puts(label);
}

static int kl_prompt_yes_no(const char *question) {
    vga_set_color(COLOR_YELLOW, COLOR_BLUE);
    kl_puts(question);
    vga_puts(" (Y/N): ");
    serial_puts(" (Y/N): ");
    while (1) {
        char k = keyboard_getchar();
        if (k == 'y' || k == 'Y') { kl_puts("Y\n"); return 1; }
        if (k == 'n' || k == 'N') { kl_puts("N\n"); return 0; }
    }
}

static int kl_prompt_fs_choice(void) {
    vga_set_color(COLOR_YELLOW, COLOR_BLUE);
    kl_puts(KL_TAG " Select filesystem for format:\n");
    vga_set_color(COLOR_WHITE, COLOR_BLUE);
    kl_puts("    [1] AngelFS (native)\n");
    kl_puts("    [2] FAT32\n");
    vga_set_color(COLOR_YELLOW, COLOR_BLUE);
    kl_puts(KL_TAG " Choice (1/2): ");
    serial_puts("Choice (1/2): ");
    while (1) {
        char k = keyboard_getchar();
        if (k == '1') { kl_puts("1 (AngelFS)\n"); return FS_TYPE_ANGELFS; }
        if (k == '2') { kl_puts("2 (FAT32)\n"); return FS_TYPE_FAT32; }
    }
}

static void kl_print_hex8_screen(uint8_t v) {
    const char *hex = "0123456789ABCDEF";
    char s[5];
    s[0] = '0'; s[1] = 'x'; s[2] = hex[(v >> 4) & 0xF]; s[3] = hex[v & 0xF]; s[4] = 0;
    vga_puts(s);
}

static void kl_ram_test(void) {
    static volatile uint8_t test_buf[1024];
    uint32_t bad = 0;
    kl_line(KL_TAG " RAM TEST... ");
    kl_delay(7000);
    vga_puts("\n");

    for (uint32_t i = 0; i < sizeof(test_buf); i++) {
        uint8_t patterns[4] = {0x00, 0xFF, 0xAA, 0x55};
        for (int p = 0; p < 4; p++) {
            test_buf[i] = patterns[p];
            if (test_buf[i] != patterns[p]) bad++;
        }
        test_buf[i] = 0x00;

        /* show current tested byte value as 0x00-style (no KL tag) */
        if ((i & 127u) == 0u) render_present_if_dirty();
        vga_puts("\r");
        vga_set_color(COLOR_LCYAN, COLOR_BLUE);
        kl_print_hex8_screen((uint8_t)(i & 0xFF));
        vga_set_color(COLOR_WHITE, COLOR_BLUE);
        vga_puts("   ");
    }

    vga_puts("\n");
    kl_line(KL_TAG " RAM TEST... ");
    if (bad == 0) {
        kl_print_status(1);
    } else {
        kl_print_status(0);
        kl_delay(7000);
        kl_bsod("RAM test failed");
    }
}

static void kl_check_hdd(void) {
    kl_line(KL_TAG " CHECKING THE HDD... ");
    kl_delay(7000);

    /* Detect existing filesystem (AngelFS or FAT32). */
    int fs_status = fs_init();

    if (!fs_disk_available() && !ata_is_present()) {
        vga_set_color(COLOR_YELLOW, COLOR_BLUE);
        vga_puts("[SKIP] (no ATA disk)\n");
        serial_puts("[SKIP] (no ATA disk)\n");
        return;
    }
    if (fs_status == FS_INIT_READY) {
        vga_set_color(COLOR_LGREEN, COLOR_BLUE);
        vga_puts("[OK] (");
        vga_puts(fs_type_name());
        vga_puts(")\n");
        serial_puts("[OK] mounted filesystem\n");
        return;
    }

    vga_set_color(COLOR_LRED, COLOR_BLUE);
    vga_puts("[NO FS]\n");
    serial_puts("[NO FS]\n");

    vga_set_color(COLOR_YELLOW, COLOR_BLUE);
    kl_puts(KL_TAG " Disk is not formatted (AngelFS/FAT32).\n");
    int choice = kl_prompt_fs_choice();

    const char *name = (choice == FS_TYPE_FAT32) ? "FAT32" : "AngelFS";
    vga_set_color(COLOR_YELLOW, COLOR_BLUE);
    kl_puts(KL_TAG " Format disk as ");
    kl_puts(name);
    kl_puts("?\n");
    if (!kl_prompt_yes_no(KL_TAG " Confirm format")) {
        kl_line(KL_TAG " HDD FORMAT SKIPPED. CONTINUING...\n");
        kl_delay(7000);
        return;
    }

    kl_line(KL_TAG " FORMATTING HDD... ");
    kl_delay(7000);
    fs_set_type(choice);
    int ok = fs_format();
    kl_print_status(ok);
    if (!ok) {
        kl_delay(7000);
        kl_bsod("HDD format failed");
    }

    /* Mount after format so runtime sees a ready FS. */
    int mounted = fs_init();
    if (mounted != FS_INIT_READY) {
        /* One retry: PCem/emulated IDE can be slow to settle after writes. */
        mounted = fs_init();
    }
    if (mounted != FS_INIT_READY) {
        if (choice == FS_TYPE_FAT32 && fat32_mount()) {
            fs_set_type(FS_TYPE_FAT32);
        } else {
            kl_delay(7000);
            kl_bsod("Filesystem mount after format failed");
        }
    }
}

void kl_run(uint32_t magic, void *mboot) {
    kl_clear_blue();

    vga_set_color(COLOR_LCYAN, COLOR_BLUE);
    kl_puts(KL_NAME " Version:" KL_VERSION "\n");
    vga_set_color(COLOR_WHITE, COLOR_BLUE);
    kl_puts("AngelOS AG-0.05 | Metro-OS Version 1.0 (D34DR00M-2)\n");
    kl_puts("----------------------------------------------\n\n");

    kl_delay(7000);

    kl_line(KL_TAG " CHECKING THE DRIVERS... ");
    kl_delay(7000);
    int drivers_ok = kl_check_drivers();
    kl_print_status(drivers_ok);
    if (!drivers_ok) {
        kl_delay(7000);
        kl_bsod("Driver check failed");
    }

    kl_line(KL_TAG " CHECKING KERNEL STATUS... ");
    kl_delay(7000);
    int kernel_ok = kl_check_kernel();
    kl_print_status(kernel_ok);
    if (!kernel_ok) {
        kl_delay(7000);
        kl_bsod("Kernel check failed");
    }

    kl_line(KL_TAG " CHECKING MULTIBOOT SYSTEM... ");
    kl_delay(7000);
    int mb_ok = kl_check_multiboot(magic, mboot);
    kl_print_status(mb_ok);
    if (!mb_ok) {
        kl_delay(7000);
        kl_bsod("Multiboot check failed");
    }

    kl_check_hdd();

    kl_ram_test();

    kl_line("\n" KL_TAG " ALL CHECKS PASSED. BOOT CONTINUES...\n");
    serial_puts("KL: all checks passed\n");
    kl_delay(7000);
}
