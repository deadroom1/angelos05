/* AngelOS graphical renderer.

   The boot loader (GRUB) switches the card into a VBE linear framebuffer
   mode (800x600x32 by default) and passes the framebuffer address in the
   multiboot information.  The renderer draws a pixel layer (gradients,
   rectangles) and then composites the logical 80x25 text screen on top of
   it with the 8x16 bitmap font, so the whole existing UI keeps using the
   vga_* cell API while the screen is a real graphics mode.

   When no framebuffer was handed over (older boot loader, no VBE), every
   function here is a no-op and drivers/vga.c keeps writing 0xB8000. */

#include "render.hpp"
#include "font.hpp"
#include "../drivers/vga.h"
#include "../drivers/serial.h"
#include "../arch/i386/paging.h"
#include "../arch/i386/ports.h"
#include "../arch/i386/vbe.h"
#include "../lib/multiboot.h"

static int g_active = 0;
static int g_mapped = 0;
static uint8_t *g_fb = 0;
static uint32_t g_fb_phys = 0;
static uint32_t g_pitch = 0;
static uint32_t g_width = 0;
static uint32_t g_height = 0;
static int g_bpp = 0;

/* Incremental present: only recomposite cells that changed since the last
   present.  Pixel-layer draws (fb_*) set g_pixel_dirty which forces a full
   recomposite because transparent cells depend on the pixel background. */
static uint16_t g_prev_cells[VGA_WIDTH * VGA_HEIGHT];
static uint8_t g_prev_trans[VGA_WIDTH * VGA_HEIGHT];
static int g_present_ready = 0;
static int g_pixel_dirty = 1;
static uint8_t g_demo_res = 0;

/* Channel placement inside one framebuffer pixel (from multiboot colour
   info; the defaults are the usual 0x00RRGGBB layout). */
static int g_red_pos = 16, g_red_size = 8;
static int g_green_pos = 8, g_green_size = 8;
static int g_blue_pos = 0, g_blue_size = 8;

extern "C" void render_set_demo_resolution(uint8_t mode) {
    if (mode > 2) mode = 0;
    if (g_demo_res == mode) return;
    g_demo_res = mode;
    /* Force full recomposite so the new scaling applies cleanly. */
    g_present_ready = 0;
    g_pixel_dirty = 1;
}

extern "C" uint8_t render_get_demo_resolution(void) {
    return g_demo_res;
}

/* Classic VGA 16 colour palette as 0xRRGGBB. */
static const uint32_t vga_palette[16] = {
    0x000000, 0x0000AA, 0x00AA00, 0x00AAAA,
    0xAA0000, 0xAA00AA, 0xAA5500, 0xAAAAAA,
    0x555555, 0x5555FF, 0x55FF55, 0x55FFFF,
    0xFF5555, 0xFF55FF, 0xFFFF55, 0xFFFFFF,
};

uint32_t render_vga_rgb(unsigned char index) {
    return vga_palette[index & 0x0Fu];
}

static uint32_t pack_rgb(uint32_t rgb) {
    uint32_t r = (rgb >> 16) & 0xFFu;
    uint32_t g = (rgb >> 8) & 0xFFu;
    uint32_t b = rgb & 0xFFu;
    uint32_t out = 0;
    if (g_red_size > 0) out |= (r >> (8 - g_red_size)) << g_red_pos;
    if (g_green_size > 0) out |= (g >> (8 - g_green_size)) << g_green_pos;
    if (g_blue_size > 0) out |= (b >> (8 - g_blue_size)) << g_blue_pos;
    return out;
}

static void put_pixel(int x, int y, uint32_t rgb) {
    if (x < 0 || y < 0 || (uint32_t)x >= g_width || (uint32_t)y >= g_height) return;
    uint8_t *p = g_fb + (uint32_t)y * g_pitch + (uint32_t)x * (uint32_t)(g_bpp / 8);
    uint32_t value = pack_rgb(rgb);
    if (g_bpp == 32) {
        *(uint32_t *)p = value;
    } else if (g_bpp == 24) {
        p[0] = (uint8_t)(value & 0xFFu);
        p[1] = (uint8_t)((value >> 8) & 0xFFu);
        p[2] = (uint8_t)((value >> 16) & 0xFFu);
    } else {
        *(uint16_t *)p = (uint16_t)value;
    }
}

static void mark_pixel_dirty(void) {
    g_pixel_dirty = 1;
}

/* Bochs/QEMU VBE DISPI - used for runtime resolution switch (demo/real on QEMU). */
#define VBE_DISPI_IOPORT_INDEX 0x01CE
#define VBE_DISPI_IOPORT_DATA  0x01CF
#define VBE_DISPI_INDEX_ID     0x0
#define VBE_DISPI_INDEX_XRES   0x1
#define VBE_DISPI_INDEX_YRES   0x2
#define VBE_DISPI_INDEX_BPP    0x3
#define VBE_DISPI_INDEX_ENABLE 0x4
#define VBE_DISPI_DISABLED     0x00
#define VBE_DISPI_ENABLED      0x01
#define VBE_DISPI_LFB_ENABLED  0x40

static void bga_write(uint16_t index, uint16_t value) {
    outw(VBE_DISPI_IOPORT_INDEX, index);
    outw(VBE_DISPI_IOPORT_DATA, value);
}
static uint16_t bga_read(uint16_t index) {
    outw(VBE_DISPI_IOPORT_INDEX, index);
    return inw(VBE_DISPI_IOPORT_DATA);
}
static int bga_available(void) {
    uint16_t id = bga_read(VBE_DISPI_INDEX_ID);
    return (id >= 0xB0C0 && id <= 0xB0C6);
}

static void render_finish_mode_change(uint32_t w, uint32_t h, uint32_t pitch, uint32_t phys) {
    g_width = w; g_height = h; g_bpp = 32;
    g_pitch = pitch ? pitch : (w * 4);
    if (phys) { g_fb_phys = phys; g_fb = (uint8_t *)phys; }
    else if (g_fb_phys) { g_fb = (uint8_t *)g_fb_phys; }
    if (paging_is_on() && g_fb_phys) {
        uint32_t bytes = g_pitch * g_height;
        uint32_t start = g_fb_phys & ~0xFFFu;
        uint32_t end = (g_fb_phys + bytes + 0xFFFu) & ~0xFFFu;
        for (uint32_t addr = start; addr < end; addr += 0x1000u) paging_map_page(addr, addr);
        g_mapped = 1;
    }
    g_present_ready = 0; g_pixel_dirty = 1;
    for (int i = 0; i < VGA_WIDTH * VGA_HEIGHT; i++) { g_prev_cells[i] = 0; g_prev_trans[i] = 0; }
    if (g_fb) { uint32_t total = g_pitch * g_height; for (uint32_t i = 0; i < total; i += 4) *(uint32_t *)(g_fb + i) = 0; }
}

extern "C" int render_apply_resolution(uint8_t mode) {
    if (mode > 2) mode = 0;
    uint32_t w=1024, h=768;
    if (mode == 1) { w = 800; h = 600; }
    else if (mode == 2) { w = 1280; h = 720; }
    g_demo_res = mode;
    if (!g_active) { g_present_ready = 0; g_pixel_dirty = 1; return 0; }

    if (bga_available()) {
        bga_write(VBE_DISPI_INDEX_ENABLE, VBE_DISPI_DISABLED);
        bga_write(VBE_DISPI_INDEX_XRES, (uint16_t)w);
        bga_write(VBE_DISPI_INDEX_YRES, (uint16_t)h);
        bga_write(VBE_DISPI_INDEX_BPP, 32);
        bga_write(VBE_DISPI_INDEX_ENABLE, VBE_DISPI_ENABLED | VBE_DISPI_LFB_ENABLED);
        render_finish_mode_change(w, h, w * 4, 0);
        return 1;
    }

    uint32_t phys = 0, pitch = 0;
    if (vbe_hw_set_mode((uint16_t)w, (uint16_t)h, 32, &phys, &pitch)) {
        render_finish_mode_change(w, h, pitch, phys);
        return 1;
    }

    g_present_ready = 0; g_pixel_dirty = 1;
    return 0;
}

/* Boot diagnostics: paint the raw framebuffer with a stage colour so a
   headless/silent machine still shows how far the kernel got (the colours
   are overwritten as boot continues; the final UI paints over everything). */
static void diag_paint_raw(uint8_t *base, uint32_t pitch, uint32_t w,
                           uint32_t h, int bpp, uint32_t rgb) {
    if (!base || !pitch || !w || !h) return;
    if (bpp == 32) {
        for (uint32_t y = 0; y < h; y++) {
            uint32_t *line = (uint32_t *)(base + y * pitch);
            for (uint32_t x = 0; x < w; x++) line[x] = rgb;
        }
    } else if (bpp == 24) {
        for (uint32_t y = 0; y < h; y++) {
            uint8_t *line = base + y * pitch;
            for (uint32_t x = 0; x < w; x++) {
                line[x * 3] = (uint8_t)(rgb & 0xFFu);
                line[x * 3 + 1] = (uint8_t)((rgb >> 8) & 0xFFu);
                line[x * 3 + 2] = (uint8_t)((rgb >> 16) & 0xFFu);
            }
        }
    } else if (bpp == 16) {
        uint16_t value = (uint16_t)(((rgb >> 8) & 0xF800u) |
                                    ((rgb >> 5) & 0x07E0u) |
                                    ((rgb >> 3) & 0x001Fu));
        for (uint32_t y = 0; y < h; y++) {
            uint16_t *line = (uint16_t *)(base + y * pitch);
            for (uint32_t x = 0; x < w; x++) line[x] = value;
        }
    } else if (bpp == 8) {
        for (uint32_t y = 0; y < h; y++) {
            uint8_t *line = base + y * pitch;
            for (uint32_t x = 0; x < w; x++) line[x] = 4; /* palette index */
        }
    }
}

int render_init(uint32_t magic, const void *mboot) {
    g_active = 0;
    g_mapped = 0;
    g_fb = 0;

    if (magic != MULTIBOOT2_BOOTLOADER_MAGIC || mboot == 0) return 0;

    const multiboot2_tag_t *tag = multiboot2_first_tag(mboot);
    while (tag->type != MULTIBOOT2_TAG_END) {
        if (tag->type == MULTIBOOT2_TAG_FRAMEBUFFER) {
            const multiboot2_tag_framebuffer_t *fb =
                (const multiboot2_tag_framebuffer_t *)tag;

            serial_puts("[gfx] fb tag addr=");
            serial_puthex((uint32_t)fb->framebuffer_addr);
            serial_puts(" pitch=");
            serial_putdec(fb->framebuffer_pitch);
            serial_puts(" ");
            serial_putdec(fb->framebuffer_width);
            serial_puts("x");
            serial_putdec(fb->framebuffer_height);
            serial_puts("x");
            serial_putdec(fb->framebuffer_bpp);
            serial_puts(" type=");
            serial_putdec(fb->framebuffer_type);
            serial_puts("\n");

            int usable = (fb->framebuffer_type == MULTIBOOT_FRAMEBUFFER_TYPE_RGB) &&
                         fb->framebuffer_addr != 0 &&
                         fb->framebuffer_addr <= 0xFFFFFFFFULL &&
                         fb->framebuffer_width != 0 && fb->framebuffer_height != 0 &&
                         (fb->framebuffer_bpp == 16 || fb->framebuffer_bpp == 24 ||
                          fb->framebuffer_bpp == 32);
            if (!usable) {
                /* Tag present but rejected: still paint orange (0xFF8000) so
                   the screen shows the framebuffer was handed over in a form
                   we do not support instead of staying black. */
                serial_puts("[gfx] fb tag rejected\n");
                if (fb->framebuffer_addr && fb->framebuffer_addr <= 0xFFFFFFFFULL &&
                    fb->framebuffer_type == MULTIBOOT_FRAMEBUFFER_TYPE_RGB) {
                    diag_paint_raw((uint8_t *)(uint32_t)fb->framebuffer_addr,
                                   fb->framebuffer_pitch, fb->framebuffer_width,
                                   fb->framebuffer_height, fb->framebuffer_bpp,
                                   0x00FF8000u);
                }
                return 0;
            }

            g_fb = (uint8_t *)(uint32_t)fb->framebuffer_addr;
            g_fb_phys = (uint32_t)fb->framebuffer_addr;
            g_pitch = fb->framebuffer_pitch;
            g_width = fb->framebuffer_width;
            g_height = fb->framebuffer_height;
            g_bpp = (int)fb->framebuffer_bpp;

            /* Channel layout follows when GRUB passed at least 38 bytes. */
            if (tag->size >= 38u) {
                g_red_pos = fb->red_position;
                g_red_size = fb->red_mask_size;
                g_green_pos = fb->green_position;
                g_green_size = fb->green_mask_size;
                g_blue_pos = fb->blue_position;
                g_blue_size = fb->blue_mask_size;
            }
            if (g_red_size < 1 || g_red_size > 8 ||
                g_green_size < 1 || g_green_size > 8 ||
                g_blue_size < 1 || g_blue_size > 8) {
                g_red_size = 8; g_red_pos = 16;
                g_green_size = 8; g_green_pos = 8;
                g_blue_size = 8; g_blue_pos = 0;
            }

            g_active = 1;
            serial_puts("[gfx] render active\n");
            return 1;
        }
        tag = multiboot2_next_tag(tag);
    }
    serial_puts("[gfx] no framebuffer tag\n");
    return 0;
}

void render_map(void) {
    if (!g_active) return;
    uint32_t start = (uint32_t)g_fb & ~0xFFFu;
    uint32_t end = ((uint32_t)g_fb + g_pitch * g_height + 0xFFFu) & ~0xFFFu;
    for (uint32_t address = start; address < end; address += 4096u) {
        if (!paging_map_page(address, address)) {
            serial_puts("[gfx] fb map FAILED at ");
            serial_puthex(address);
            serial_puts(" (fb=");
            serial_puthex((uint32_t)g_fb);
            serial_puts(" end=");
            serial_puthex(end);
            serial_puts(")\n");
            /* Can't safely paint after paging is on; deactivate so the rest of
               the kernel doesn't keep writing to an unmapped framebuffer. */
            g_active = 0;
            g_mapped = 0;
            return;
        }
    }
    g_mapped = 1;
    serial_puts("[gfx] fb mapped ok\n");
}

int render_mapped(void) {
    return g_mapped;
}

int render_active(void) {
    return g_active;
}

int render_screen_width(void) {
    return (int)g_width;
}

int render_screen_height(void) {
    return (int)g_height;
}

int render_cell_width(void) {
    if (!g_active || VGA_WIDTH == 0) return 0;
    return (int)(g_width / VGA_WIDTH);
}

int render_cell_height(void) {
    if (!g_active || VGA_HEIGHT == 0) return 0;
    return (int)(g_height / VGA_HEIGHT);
}

void render_fill_rect(int x, int y, int w, int h, uint32_t rgb) {
    if (!g_active || w <= 0 || h <= 0) return;
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > (int)g_width) w = (int)g_width - x;
    if (y + h > (int)g_height) h = (int)g_height - y;
    if (w <= 0 || h <= 0) return;

    if (g_bpp == 32) {
        uint32_t value = pack_rgb(rgb);
        for (int row = 0; row < h; row++) {
            uint32_t *line = (uint32_t *)(g_fb + (uint32_t)(y + row) * g_pitch) + x;
            for (int col = 0; col < w; col++) line[col] = value;
        }
    } else {
        for (int row = 0; row < h; row++) {
            for (int col = 0; col < w; col++) put_pixel(x + col, y + row, rgb);
        }
    }
}

void render_draw_rect(int x, int y, int w, int h, uint32_t rgb) {
    if (!g_active || w <= 0 || h <= 0) return;
    render_fill_rect(x, y, w, 1, rgb);
    render_fill_rect(x, y + h - 1, w, 1, rgb);
    render_fill_rect(x, y, 1, h, rgb);
    render_fill_rect(x + w - 1, y, 1, h, rgb);
    mark_pixel_dirty();
}

void render_fill_gradient(int x, int y, int w, int h,
                          uint32_t top, uint32_t bottom) {
    if (!g_active || h <= 0 || w <= 0) return;
    int tr = (int)((top >> 16) & 0xFFu), tg = (int)((top >> 8) & 0xFFu), tb = (int)(top & 0xFFu);
    int br = (int)((bottom >> 16) & 0xFFu), bg = (int)((bottom >> 8) & 0xFFu), bb = (int)(bottom & 0xFFu);
    int divisor = (h > 1) ? h - 1 : 1;
    for (int row = 0; row < h; row++) {
        int r = tr + ((br - tr) * row) / divisor;
        int g = tg + ((bg - tg) * row) / divisor;
        int b = tb + ((bb - tb) * row) / divisor;
        render_fill_rect(x, y + row, w, 1,
                         ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b);
    }
    mark_pixel_dirty();
}

void render_clear_screen(uint32_t rgb) {
    if (!g_active) return;
    /* Never touch the framebuffer through an unmapped page (would fault). */
    if (paging_is_on() && !g_mapped) return;
    render_fill_rect(0, 0, (int)g_width, (int)g_height, rgb);
    mark_pixel_dirty();
}

void render_draw_char(int x, int y, char c, uint32_t fg, uint32_t bg, int opaque) {
    if (!g_active) return;
    if (opaque) render_fill_rect(x, y, FONT_GLYPH_WIDTH, FONT_GLYPH_HEIGHT, bg);
    const unsigned char *glyph = font8x16_glyph((unsigned char)c);
    for (int row = 0; row < FONT_GLYPH_HEIGHT; row++) {
        unsigned char bits = glyph[row];
        if (bits == 0) continue;
        for (int col = 0; col < FONT_GLYPH_WIDTH; col++) {
            if (bits & (unsigned char)(0x80u >> col)) {
                put_pixel(x + col, y + row, fg);
            }
        }
    }
}

void render_present(void) {
    if (!g_active) return;
    /* Before paging is on the framebuffer is directly reachable; after
       paging_init() render_map() must have run first. */
    if (!g_mapped && paging_is_on()) return;

    const uint16_t *cells = vga_cells();
    const uint8_t *trans = vga_transparency();
    if (cells == 0 || trans == 0) return;

    int cell_w = (int)(g_width / VGA_WIDTH);
    int cell_h = (int)(g_height / VGA_HEIGHT);
    if (cell_w <= 0 || cell_h <= 0) return;
    int off_x = (cell_w - FONT_GLYPH_WIDTH) / 2;
    int off_y = (cell_h - FONT_GLYPH_HEIGHT) / 2;

    static int prev_cx = -1;
    static int prev_cy = -1;
    static int prev_cursor_shown = 0;

    int cx = 0, cy = 0;
    int cursor_shown = vga_cursor_shown();
    if (cursor_shown) vga_get_cursor(&cx, &cy);

    int full = g_pixel_dirty || !g_present_ready;

    for (int row = 0; row < VGA_HEIGHT; row++) {
        for (int col = 0; col < VGA_WIDTH; col++) {
            int index = row * VGA_WIDTH + col;

            int changed = full || (cells[index] != g_prev_cells[index]) ||
                          (trans[index] != g_prev_trans[index]);
            /* Redraw old/new cursor cells so the cursor block doesn't ghost. */
            if (!changed && prev_cursor_shown && col == prev_cx && row == prev_cy) changed = 1;
            if (!changed && cursor_shown && col == cx && row == cy) changed = 1;
            if (!changed) continue;

            uint16_t entry = cells[index];
            uint8_t attr = (uint8_t)(entry >> 8);
            uint32_t fg = vga_palette[attr & 0x0Fu];
            uint32_t bg = vga_palette[(attr >> 4) & 0x0Fu];
            int px = col * cell_w;
            int py = row * cell_h;

            if (!trans[index]) {
                if (g_bpp == 32) {
                    uint32_t bgv = pack_rgb(bg);
                    for (int ry = 0; ry < cell_h; ry++) {
                        uint32_t *line =
                            (uint32_t *)(g_fb + (uint32_t)(py + ry) * g_pitch) + px;
                        for (int rx = 0; rx < cell_w; rx++) line[rx] = bgv;
                    }
                } else {
                    render_fill_rect(px, py, cell_w, cell_h, bg);
                }
            } else if (full) {
                /* Pixel layer already has the background; nothing to erase. */
            }

            char c = (char)(entry & 0xFFu);
            if (c != ' ' && c != 0) {
                const unsigned char *glyph = font8x16_glyph((unsigned char)c);
                if (g_bpp == 32) {
                    uint32_t fgv = pack_rgb(fg);
                    {
                        /* Crisp 1:1 8x16 glyph centered in cell (classic terminal look). */
                        int gx0 = px + (cell_w - FONT_GLYPH_WIDTH) / 2;
                        int gy0 = py + (cell_h - FONT_GLYPH_HEIGHT) / 2;
                        for (int gy = 0; gy < FONT_GLYPH_HEIGHT; gy++) {
                            unsigned char bits = glyph[gy];
                            if (!bits) continue;
                            uint32_t *line =
                                (uint32_t *)(g_fb + (uint32_t)(gy0 + gy) * g_pitch) + gx0;
                            for (int gx = 0; gx < FONT_GLYPH_WIDTH; gx++) {
                                if (bits & (unsigned char)(0x80u >> gx)) line[gx] = fgv;
                            }
                        }
                    }
                } else {
                    int gx0 = px + off_x;
                    int gy0 = py + off_y;
                    render_draw_char(gx0, gy0, c, fg, bg, 0);
                }
            }

            g_prev_cells[index] = entry;
            g_prev_trans[index] = trans[index];
        }
    }

    if (cursor_shown) {
        if (cx >= 0 && cx < VGA_WIDTH && cy >= 0 && cy < VGA_HEIGHT) {
            uint16_t entry = cells[cy * VGA_WIDTH + cx];
            uint32_t fg = vga_palette[entry >> 8 & 0x0Fu];
            int px = cx * cell_w;
            int py = cy * cell_h + cell_h - 3;
            int cw_cur = FONT_GLYPH_WIDTH;
            int cx_off = (cell_w - FONT_GLYPH_WIDTH) / 2;
            render_fill_rect(px + cx_off, py, cw_cur, 3, fg);
        }
    }

    prev_cx = cx;
    prev_cy = cy;
    prev_cursor_shown = cursor_shown;
    g_pixel_dirty = 0;
    g_present_ready = 1;
    vga_mark_clean();
}

void render_present_if_dirty(void) {
    if (!g_active) return;
    if (!vga_is_dirty()) return;
    render_present();
}

/* --- direct framebuffer drawing (fb_*) ------------------------------ */

/* Pixel writes are only safe once the framebuffer is identity-mapped
   (after paging went on, render_map() must have succeeded). */
static int fb_ready(void) {
    return g_active && (g_mapped || !paging_is_on());
}

void fb_fill_rect(int x, int y, int w, int h, uint32_t rgb) {
    if (!fb_ready()) return;
    render_fill_rect(x, y, w, h, rgb);
    mark_pixel_dirty();
    vga_mark_dirty();
}

void fb_draw_rect(int x, int y, int w, int h, uint32_t rgb) {
    if (!fb_ready()) return;
    render_draw_rect(x, y, w, h, rgb);
    vga_mark_dirty();
}

void fb_fill_gradient(int x, int y, int w, int h,
                      uint32_t top, uint32_t bottom) {
    if (!fb_ready()) return;
    render_fill_gradient(x, y, w, h, top, bottom);
    vga_mark_dirty();
}

void fb_draw_text(int x, int y, const char *text,
                  uint32_t fg, uint32_t bg, int opaque) {
    if (!fb_ready() || !text) return;
    int cursor = x;
    while (*text) {
        if (*text == ' ') {
            if (opaque) {
                render_fill_rect(cursor, y, FONT_GLYPH_WIDTH,
                                 FONT_GLYPH_HEIGHT, bg);
            }
        } else {
            render_draw_char(cursor, y, *text, fg, bg, opaque);
        }
        cursor += FONT_GLYPH_WIDTH;
        text++;
    }
    mark_pixel_dirty();
    vga_mark_dirty();
}

void fb_puts_at(int col, int row, const char *text,
                uint32_t fg, uint32_t bg, int opaque) {
    if (!fb_ready() || !text) return;
    int cell_w = render_cell_width();
    int cell_h = render_cell_height();
    if (cell_w < FONT_GLYPH_WIDTH || cell_h < FONT_GLYPH_HEIGHT) return;
    if (row < 0 || row >= VGA_HEIGHT) return;

    int off_x = (cell_w - FONT_GLYPH_WIDTH) / 2;
    int off_y = (cell_h - FONT_GLYPH_HEIGHT) / 2;
    int origin_y = row * cell_h + off_y;

    int index = 0;
    while (text[index]) {
        int cell_col = col + index;
        if (cell_col >= 0 && cell_col < VGA_WIDTH) {
            if (opaque) {
                render_fill_rect(cell_col * cell_w, row * cell_h,
                                 cell_w, cell_h, bg);
            }
            if (text[index] != ' ') {
                /* one glyph per cell: step by cell width, not glyph width */
                render_draw_char(cell_col * cell_w + off_x,
                                 origin_y, text[index], fg, bg, 0);
            }
        }
        index++;
    }
    mark_pixel_dirty();
    vga_mark_dirty();
}

void fb_print_centered(int row, const char *text,
                       uint32_t fg, uint32_t bg, int opaque) {
    if (!fb_ready() || !text) return;
    int length = 0;
    while (text[length]) length++;
    int col = (VGA_WIDTH - length) / 2;
    if (col < 0) {
        text += -col;
        col = 0;
    }
    fb_puts_at(col, row, text, fg, bg, opaque);
}
