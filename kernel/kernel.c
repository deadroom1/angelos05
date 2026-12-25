#include "../drivers/vga.h"
#include "../drivers/keyboard.h"
#include "../errors/bsod.h"
#include "../commands/sys_cmd.h"
#include "../interrupts/idt.h"
#include "../interrupts/irq.h"
#include "../memory/mm.h"
#include "../arch/i386/cpu.h"
#include "../arch/i386/idt.h"
#include "../arch/i386/paging.h"
#include "../arch/i386/timer.h"
#include "../drivers/serial.h"
#include "../drivers/acpi.h"
#include "../drivers/adlib/adlib.h"
#include "../drivers/ata.h"
#include "../fs/inode.h"
#include "../fs/cdrom.h"
#include "../fs/iso9660.h"
#include "../fs/registry.h"
#include "../fs/install.h"
#include "../lib/types.h"
#include "../lib/multiboot.h"
#include "../kl/kernelloader.h"
#include "../UI/includes/render.hpp"
#include "task.h"
#include "usermode.h"
#include "../fs/vfs.h"
#include "../utils/string.h"
#include "../UI/includes/ui.hpp"

/* --- ?????? ????? ?? ??????? --- */
#include "../apps/includes/setting.hpp"

#define MIN_RAM_MB 256
#define MAX_RAM_MB 1024
#define RAM_TOLERANCE_KB 2048

uint32_t kernel_uptime_seconds(void) {
    return timer_ticks() / 100u;
}

static size_t kstrlen(const char *s) {
    size_t n = 0; while (s[n]) n++; return n;
}

static int kstrcmp(const char *a, const char *b) {
    while (*a && *a == *b) { a++; b++; }
    return *a - *b;
}


static uint32_t parse_mmap_total_kb(const void *mboot) {
    uint32_t total_kb = 0;
    const multiboot2_tag_t *tag = multiboot2_first_tag(mboot);

    while (tag->type != MULTIBOOT2_TAG_END) {
        if (tag->type == MULTIBOOT2_TAG_MMAP) {
            const multiboot2_tag_mmap_t *map = (const multiboot2_tag_mmap_t *)tag;
            const uint8_t *cursor = (const uint8_t *)tag + sizeof(multiboot2_tag_mmap_t);
            const uint8_t *end = (const uint8_t *)tag + tag->size;
            uint32_t entry_size = map->entry_size;
            if (entry_size < sizeof(multiboot2_mmap_entry_t)) break;

            while (cursor + sizeof(multiboot2_mmap_entry_t) <= end) {
                const multiboot2_mmap_entry_t *entry =
                    (const multiboot2_mmap_entry_t *)cursor;
                if (entry->type == MULTIBOOT2_MEMORY_AVAILABLE) {
                    uint64_t len_kb = entry->len / 1024;
                    if (len_kb > 0xFFFFFFFFULL - total_kb) {
                        total_kb = 0xFFFFFFFFu;
                    } else {
                        total_kb += (uint32_t)len_kb;
                    }
                }
                cursor += entry_size;
            }
        }
        tag = multiboot2_next_tag(tag);
    }
    return total_kb;
}

static uint32_t get_total_memory_kb(void *mboot) {
    uint32_t lower_upper_kb = 0;
    uint32_t mmap_kb = parse_mmap_total_kb(mboot);

    const multiboot2_tag_t *tag = multiboot2_first_tag(mboot);
    while (tag->type != MULTIBOOT2_TAG_END) {
        if (tag->type == MULTIBOOT2_TAG_BASIC_MEMINFO) {
            const multiboot2_tag_basic_meminfo_t *mem =
                (const multiboot2_tag_basic_meminfo_t *)tag;
            lower_upper_kb = mem->mem_lower + mem->mem_upper;
            break;
        }
        tag = multiboot2_next_tag(tag);
    }

    if (mmap_kb != 0) return mmap_kb;
    if (lower_upper_kb != 0) return lower_upper_kb;

    bsod_fatal(BSOD_MEMORY, "Multiboot memory info unavailable");
    return 0;
}

static void check_memory_limit(void *mboot) {
    uint32_t total_kb = get_total_memory_kb(mboot);
    uint32_t min_kb = MIN_RAM_MB * 1024u - RAM_TOLERANCE_KB;
    uint32_t max_kb = MAX_RAM_MB * 1024u;
    if (total_kb < min_kb) {
        bsod_fatal_code(BSOD_MEMORY, "RAM size too low", total_kb);
    }
    if (total_kb > max_kb) {
        bsod_fatal_code(BSOD_MEMORY, "RAM size too high", total_kb);
    }
}

/* ?? boot splash ??????????????????????????????????????? */
static const char *logo[] = {
    "     A   A  N   N   GGG   EEEEE  L       OOO   SSS ",
    "    A A  A  NN  N  G      E      L      O   O  S    ",
    "   A   A A  N N N  G  GG  EEEE   L      O   O   SSS ",
    "   A     A  N  NN  G   G  E      L      O   O      S",
    "   A     A  N   N   GGG   EEEEE  LLLLL   OOO   SSS ",
    NULL
};

static void draw_splash(void) {
    vga_clear();
    vga_set_color(COLOR_LGREEN, COLOR_BLACK);

    int logo_lines = 0;
    while (logo[logo_lines]) logo_lines++;

    int start_y = (VGA_HEIGHT - logo_lines - 2) / 2;

    for (int i = 0; logo[i]; i++) {
        int len = (int)kstrlen(logo[i]);
        int x = (VGA_WIDTH - len) / 2;
        if (x < 0) x = 0;
        vga_puts_at(x, start_y + i, logo[i]);
    }

    vga_set_color(COLOR_DGRAY, COLOR_BLACK);
    const char *sub = "AngelOS  Build: AG-0.05";
    int sx = (VGA_WIDTH - (int)kstrlen(sub)) / 2;
    vga_puts_at(sx, start_y + logo_lines + 1, sub);
    vga_print_centered(start_y + logo_lines + 2, "Metro-OS Version 1.0 codename: D34DR00M-2");

    vga_set_color(COLOR_LGREEN, COLOR_BLACK);
    /* Get the splash on the framebuffer before the pause. */
    render_present_if_dirty();
    timer_sleep(1000);
}

/* Terminal is provided by shell/shell.c (Metro-OS DEADROOM terminal). */

static void task_log(const char *label, uint32_t value) {
    __asm__ volatile ("cli");
    serial_puts("[task] ");
    serial_puts(label);
    serial_puts(" ");
    serial_putdec(value);
    serial_puts("\n");
    __asm__ volatile ("sti");
}

static void worker_sleeper(void *argument) {
    (void)argument;
    uint32_t round = 0;
    for (;;) {
        round++;
        task_log("worker-a round", round);
        task_sleep(50);
    }
}

static void worker_spinner(void *argument) {
    (void)argument;
    uint32_t next_log = timer_ticks() + 300u;
    uint32_t rounds = 0;

    while (rounds < 10u) {
        for (volatile uint32_t spin = 0; spin < 512u; spin++) {
        }
        uint32_t now = timer_ticks();
        if ((int32_t)(now - next_log) >= 0) {
            next_log = now + 300u;
            rounds++;
            task_log("worker-b (never yields) round", rounds);
        }
    }
    task_log("worker-b finished after rounds", rounds);
    task_exit();
}

/* ?? entry ????????????????????????????????????????????? */
static void serial_print_ptr(uint32_t value) {
    const char hex[] = "0123456789ABCDEF";
    char text[11];
    text[0] = '0';
    text[1] = 'x';
    for (int index = 0; index < 8; index++) {
        text[2 + index] = hex[(value >> (28 - index * 4)) & 0xF];
    }
    text[10] = 0;
    serial_puts(text);
}

void kernel_main(uint32_t magic, void *mboot) {
    serial_init();
    serial_puts("[boot] kernel_main start\n");
    render_init(magic, mboot);
    vga_init();
    if (render_active()) {
        serial_puts("[boot] VGA init done (graphics ");
        serial_putdec((uint32_t)render_screen_width());
        serial_puts("x");
        serial_putdec((uint32_t)render_screen_height());
        serial_puts(")\n");
        serial_puts("[gfx] cells=");
        serial_print_ptr((uint32_t)vga_cells());
        serial_puts("\n");
    } else {
        serial_puts("[boot] VGA init done (text mode)\n");
    }

    if (magic != MULTIBOOT2_BOOTLOADER_MAGIC) {
        serial_puts("[boot] invalid multiboot magic\n");
        bsod_fatal_code(BSOD_BOOT, "Invalid boot signature", magic);
    }
    if (mboot == NULL) {
        serial_puts("[boot] missing multiboot info\n");
        bsod_fatal(BSOD_BOOT, "Missing Multiboot information");
    }
    serial_puts("[boot] cpu_init\n");
    cpu_init();
    serial_puts("[boot] memory check\n");
    check_memory_limit(mboot);
    if (!cpu_vendor_supported()) {
        serial_puts("[boot] unsupported cpu vendor\n");
        bsod_fatal_code(BSOD_CPU, "Unsupported CPU vendor", 0xC001);
    }
    serial_puts("[boot] mm_init\n");
    mm_init();
    serial_puts("[boot] paging_init\n");
    paging_init(mboot);
    render_map();
    if (render_active() && render_mapped()) {
        serial_puts("[boot] framebuffer mapped\n");
    } else if (!render_active()) {
        /* Either no fb tag, or mapping failed and render_map() deactivated.
           Re-init VGA so it falls back to text mode cleanly (only useful on
           real text-mode boots; on a graphics-mode screen this won't show). */
        vga_init();
        serial_puts("[boot] framebuffer not active after map\n");
    }
    serial_puts("[boot] paging mapped MB=");
    serial_putdec(paging_mapped_mb());
    serial_puts("\n");

    uint32_t paging_probe = 0;
    if (paging_selftest(&paging_probe)) {
        serial_puts("[boot] paging probe at 16MB ok\n");
    } else {
        serial_puts("[boot] paging probe at 16MB FAILED\n");
    }
    serial_puts("[boot] idt_init\n");
    idt_init();
    serial_puts("[boot] irq_init\n");
    irq_init();
    serial_puts("[boot] timer_init\n");
    timer_init();
    serial_puts("[boot] acpi_init\n");
    acpi_init();
    serial_puts("[boot] adlib_init\n");
    adlib_init();
    if (adlib_is_ready()) serial_puts("[info] AdLib (OPL2) detected\n");
    else serial_puts("[info] AdLib not detected\n");
    serial_puts("[boot] keyboard_init\n");
    keyboard_init();
    serial_puts("[boot] irq_enable\n");
    irq_enable();

    /* KernelLoader runs before boot logo: checks + FS format choice (AngelFS/FAT32). */
    serial_puts("[boot] ata_init\n");
    ata_init();
    serial_puts("[boot] kernelloader\n");
    kl_run(magic, mboot);

    serial_puts("[boot] fs_init\n");
    int filesystem_status = fs_init();
    if (filesystem_status == FS_INIT_NEEDS_FORMAT) {
        /* Fallback if user skipped format in KernelLoader. */
        serial_puts("[boot] format prompt fallback\n");
        ui_confirm_filesystem_format();
        filesystem_status = fs_init();
        if (filesystem_status != FS_INIT_READY) filesystem_status = fs_init();
    }
    (void)filesystem_status;
    serial_puts("[boot] cdrom_init\n");
    cdrom_init();
    serial_puts("[boot] iso9660_init\n");
    iso9660_init();

    /* The boot CD carries the OS payload (registry, apps, config, user data).
       Seed it onto the HDD before anything reads it. */
    serial_puts("[boot] install_seed\n");
    serial_puts("  files copied: ");
    serial_putdec((uint32_t)install_seed_from_cd());
    serial_puts("\n");

    // ??? ??? ????: ??? ???? ??????? ? ????? ?? ???
    serial_puts("[boot] registry_apply\n");
    registry_apply_system();
    serial_puts("[boot] settings_load\n");
    settings_load();
    uint8_t theme_fg, theme_bg;
    settings_theme_colors(settings_get()->theme, &theme_fg, &theme_bg);
    vga_set_default_colors((vga_color_t)theme_fg, (vga_color_t)theme_bg);
    // ????????????????????????????????????????

    serial_puts("[boot] task_init\n");
    task_init();
    serial_puts("[boot] vfs_init\n");
    vfs_init();
    task_create("worker-a", worker_sleeper, (void *)0);
    task_create("worker-b", worker_spinner, (void *)0);

    serial_puts("[boot] usermode\n");
    if (fs_check() && fs_exists("/hello.elf")) {
        static char *boot_argv[1] = {"/hello.elf"};
        if (usermode_exec("/hello.elf", 1, boot_argv) < 0) {
            serial_puts("[boot] auto-run failed\n");
        }
    } else {
        serial_puts("[boot] no /hello.elf on the volume\n");
    }

    serial_puts("[boot] task_start\n");
    task_start();

    serial_puts("[boot] splash\n");
    draw_splash();

    serial_puts("[boot] ui_run\n");
    ui_run();
}
