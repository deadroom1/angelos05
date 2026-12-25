#include "vga.h"
#include "../UI/includes/render.hpp"

static uint16_t *const VGA_TEXT_MEM = (uint16_t *)0xB8000;

/* Graphical mode backing: the renderer paints these cells onto the
   framebuffer.  In plain text mode vga_mem points at 0xB8000 instead and
   the shadow stays unused. */
static uint16_t shadow_cells[VGA_WIDTH * VGA_HEIGHT];
static uint8_t  shadow_trans[VGA_WIDTH * VGA_HEIGHT];
static uint16_t *vga_mem = VGA_TEXT_MEM;

static int vga_graphics = 0;
static int vga_dirty = 1;
static uint8_t trans_mode = 0;

static int cursor_x = 0, cursor_y = 0;
static uint8_t current_color = 0;
static int clip_x = 0, clip_y = 0;
static int clip_width = VGA_WIDTH, clip_height = VGA_HEIGHT;
static int cursor_enabled = 0;

static inline void vga_outb(uint16_t port, uint8_t value) {
    __asm__ volatile ("outb %0, %1" :: "a"(value), "Nd"(port));
}

static inline uint8_t vga_inb(uint16_t port) {
    uint8_t value;
    __asm__ volatile ("inb %1, %0" : "=a"(value) : "Nd"(port));
    return value;
}

static uint8_t vga_ac_read(uint8_t index) {
    (void)vga_inb(0x3DA);
    vga_outb(0x3C0, index);
    uint8_t value = vga_inb(0x3C1);
    vga_outb(0x3C0, 0x20);
    return value;
}

static void vga_ac_write(uint8_t index, uint8_t value) {
    (void)vga_inb(0x3DA);
    vga_outb(0x3C0, index);
    vga_outb(0x3C0, value);
    vga_outb(0x3C0, 0x20);
}

static void disable_blink_mode(void) {
    uint8_t mode = vga_ac_read(0x10);
    /* keep bit 3 (blink/intensity) behavior predictable; clear blink bit 0x08 */
    vga_ac_write(0x10, (uint8_t)(mode & ~0x08u));
}

static inline uint16_t make_entry(char c, uint8_t color) {
    return (uint16_t)(uint8_t)c | ((uint16_t)color << 8);
}

static inline uint8_t make_color(vga_color_t fg, vga_color_t bg) {
    return (uint8_t)((fg & 0x0F) | ((bg & 0x0F) << 4));
}

/* Single write path: cell + transparency flag + redraw hint. */
static inline void vga_store(int x, int y, uint16_t entry) {
    int index = y * VGA_WIDTH + x;
    vga_mem[index] = entry;
    shadow_trans[index] = trans_mode;
    vga_dirty = 1;
}

void vga_update_cursor(void) {
    if (!cursor_enabled) return;
    if (vga_graphics) return; /* renderer draws the cursor itself */
    int x = cursor_x;
    int y = cursor_y;
    if (x < 0) x = 0;
    if (x >= VGA_WIDTH) x = VGA_WIDTH - 1;
    if (y < 0) y = 0;
    if (y >= VGA_HEIGHT) y = VGA_HEIGHT - 1;
    uint16_t pos = (uint16_t)(y * VGA_WIDTH + x);
    vga_outb(0x3D4, 0x0F);
    vga_outb(0x3D5, (uint8_t)(pos & 0xFF));
    vga_outb(0x3D4, 0x0E);
    vga_outb(0x3D5, (uint8_t)((pos >> 8) & 0xFF));
}

void vga_enable_cursor(uint8_t start_scanline, uint8_t end_scanline) {
    cursor_enabled = 1;
    if (!vga_graphics) {
        vga_outb(0x3D4, 0x0A);
        vga_outb(0x3D5, (uint8_t)((vga_inb(0x3D5) & 0xC0) | (start_scanline & 0x1F)));
        vga_outb(0x3D4, 0x0B);
        vga_outb(0x3D5, (uint8_t)((vga_inb(0x3D5) & 0xE0) | (end_scanline & 0x1F)));
    }
    vga_update_cursor();
    vga_dirty = 1;
}

void vga_disable_cursor(void) {
    cursor_enabled = 0;
    if (!vga_graphics) {
        vga_outb(0x3D4, 0x0A);
        vga_outb(0x3D5, 0x20);
    }
    vga_dirty = 1;
}

void vga_init(void) {
    vga_graphics = render_active();
    vga_mem = vga_graphics ? shadow_cells : VGA_TEXT_MEM;
    trans_mode = 0;
    if (!vga_graphics) disable_blink_mode();
    current_color = make_color(COLOR_LGRAY, COLOR_BLACK);
    vga_clear();
    vga_disable_cursor();
}

void vga_clear(void) {
    for (int row = clip_y; row < clip_y + clip_height; row++) {
        for (int column = clip_x; column < clip_x + clip_width; column++) {
            vga_store(column, row, make_entry(' ', current_color));
        }
    }
    cursor_x = clip_x;
    cursor_y = clip_y;
    vga_update_cursor();
}

void vga_set_color(vga_color_t fg, vga_color_t bg) {
    current_color = make_color(fg, bg);
}

uint8_t vga_get_color(void) {
    return current_color;
}

void vga_set_default_colors(vga_color_t fg, vga_color_t bg) {
    current_color = make_color(fg, bg);
}

void vga_set_clip(int x, int y, int width, int height) {
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    if (x >= VGA_WIDTH) x = VGA_WIDTH - 1;
    if (y >= VGA_HEIGHT) y = VGA_HEIGHT - 1;
    if (width < 1) width = 1;
    if (height < 1) height = 1;
    if (x + width > VGA_WIDTH) width = VGA_WIDTH - x;
    if (y + height > VGA_HEIGHT) height = VGA_HEIGHT - y;

    clip_x = x;
    clip_y = y;
    clip_width = width;
    clip_height = height;
    cursor_x = clip_x;
    cursor_y = clip_y;
    vga_update_cursor();
}

void vga_reset_clip(void) {
    clip_x = 0;
    clip_y = 0;
    clip_width = VGA_WIDTH;
    clip_height = VGA_HEIGHT;
    cursor_x = cursor_y = 0;
    vga_update_cursor();
}

void vga_set_cursor(int x, int y) {
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    if (x >= VGA_WIDTH) x = VGA_WIDTH - 1;
    if (y >= VGA_HEIGHT) y = VGA_HEIGHT - 1;
    cursor_x = x;
    cursor_y = y;
    vga_update_cursor();
    vga_dirty = 1;
}

void vga_get_cursor(int *x, int *y) {
    if (x) *x = cursor_x;
    if (y) *y = cursor_y;
}

void vga_putc_at(int x, int y, char c, uint8_t color) {
    if (x < 0 || x >= VGA_WIDTH || y < 0 || y >= VGA_HEIGHT) return;
    vga_store(x, y, make_entry(c, color));
}

void vga_clear_line(int y, uint8_t color) {
    if (y < 0 || y >= VGA_HEIGHT) return;
    for (int x = 0; x < VGA_WIDTH; x++) {
        vga_store(x, y, make_entry(' ', color));
    }
}

void vga_putchar(char c) {
    int clip_right = clip_x + clip_width;
    int clip_bottom = clip_y + clip_height;

    if (cursor_x < clip_x || cursor_x >= clip_right) cursor_x = clip_x;
    if (cursor_y < clip_y || cursor_y >= clip_bottom) cursor_y = clip_y;

    if (c == '\n') {
        cursor_x = clip_x;
        cursor_y++;
    } else if (c == '\r') {
        cursor_x = clip_x;
    } else if (c == '\b') {
        if (cursor_x > clip_x) {
            cursor_x--;
            vga_store(cursor_x, cursor_y, make_entry(' ', current_color));
        }
    } else {
        vga_store(cursor_x, cursor_y, make_entry(c, current_color));
        cursor_x++;
    }

    if (cursor_x >= clip_right) { cursor_x = clip_x; cursor_y++; }
    if (cursor_y >= clip_bottom) {
        for (int row = clip_y; row < clip_bottom - 1; row++) {
            for (int column = clip_x; column < clip_right; column++) {
                int dst = row * VGA_WIDTH + column;
                int src = (row + 1) * VGA_WIDTH + column;
                vga_mem[dst] = vga_mem[src];
                shadow_trans[dst] = shadow_trans[src];
            }
        }
        for (int column = clip_x; column < clip_right; column++) {
            vga_store(column, clip_bottom - 1, make_entry(' ', current_color));
        }
        cursor_y = clip_bottom - 1;
        vga_dirty = 1;
    }
    vga_update_cursor();
}

void vga_puts(const char *str) {
    while (*str) vga_putchar(*str++);
}

void vga_puts_at(int x, int y, const char *str) {
    if (!str || y < 0 || y >= VGA_HEIGHT) return;
    int column = x < 0 ? 0 : x;
    while (*str && column < VGA_WIDTH) {
        vga_store(column, y, make_entry(*str, current_color));
        column++;
        str++;
    }
}

void vga_print_centered(int y, const char *str) {
    int len = 0;
    while (str[len]) len++;
    int x = (VGA_WIDTH - len) / 2;
    if (x < 0) x = 0;
    vga_puts_at(x, y, str);
}

/* Fills a rectangular cell region with spaces using the current colour and
   transparency mode - the graphical UI uses it to wipe stale text out of a
   panel area before drawing pixel chrome underneath. */
void vga_clear_region(int x, int y, int width, int height) {
    if (width < 1 || height < 1) return;
    if (x < 0) { width += x; x = 0; }
    if (y < 0) { height += y; y = 0; }
    if (x >= VGA_WIDTH || y >= VGA_HEIGHT) return;
    if (x + width > VGA_WIDTH) width = VGA_WIDTH - x;
    if (y + height > VGA_HEIGHT) height = VGA_HEIGHT - y;
    for (int row = y; row < y + height; row++) {
        for (int column = x; column < x + width; column++) {
            vga_store(column, row, make_entry(' ', current_color));
        }
    }
}

/* --- graphical backing access ------------------------------------- */

const uint16_t *vga_cells(void) {
    return vga_mem;
}

const uint8_t *vga_transparency(void) {
    return shadow_trans;
}

uint16_t vga_get_cell(int x, int y) {
    if (x < 0 || x >= VGA_WIDTH || y < 0 || y >= VGA_HEIGHT) return 0;
    return vga_mem[y * VGA_WIDTH + x];
}

int vga_is_dirty(void) {
    return vga_dirty;
}

void vga_mark_clean(void) {
    vga_dirty = 0;
}

void vga_mark_dirty(void) {
    vga_dirty = 1;
}

int vga_cursor_shown(void) {
    return cursor_enabled;
}

void vga_set_transparent_bg(int enabled) {
    trans_mode = enabled ? 1 : 0;
}
