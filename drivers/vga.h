#ifndef VGA_H
#define VGA_H

#include "types.h"

#define VGA_WIDTH  80
#define VGA_HEIGHT 25

#ifdef __cplusplus
extern "C" {
#endif

/* ANSI-style colors */
typedef enum {
    COLOR_BLACK   = 0, COLOR_BLUE      = 1, COLOR_GREEN  = 2,
    COLOR_CYAN    = 3, COLOR_RED       = 4, COLOR_MAGENTA= 5,
    COLOR_BROWN   = 6, COLOR_LGRAY     = 7, COLOR_DGRAY  = 8,
    COLOR_LBLUE   = 9, COLOR_LGREEN    = 10,COLOR_LCYAN  = 11,
    COLOR_LRED    = 12,COLOR_LMAGENTA  = 13,COLOR_YELLOW = 14,
    COLOR_WHITE   = 15
} vga_color_t;

void vga_init(void);
void vga_clear(void);
void vga_set_color(vga_color_t fg, vga_color_t bg);
uint8_t vga_get_color(void);
void vga_set_default_colors(vga_color_t fg, vga_color_t bg);
void vga_enable_cursor(uint8_t start_scanline, uint8_t end_scanline);
void vga_disable_cursor(void);
void vga_update_cursor(void);
void vga_set_clip(int x, int y, int width, int height);
void vga_reset_clip(void);
void vga_putchar(char c);
void vga_puts(const char *str);
void vga_puts_at(int x, int y, const char *str);
void vga_putc_at(int x, int y, char c, uint8_t color);
void vga_clear_line(int y, uint8_t color);
void vga_set_cursor(int x, int y);
void vga_get_cursor(int *x, int *y);
void vga_print_centered(int y, const char *str);
void vga_clear_region(int x, int y, int width, int height);

/* --- graphical backing (UI/graphic) ------------------------------- */
/* While the screen is a framebuffer, the cells live in kernel RAM and the
   renderer paints them; in plain text mode the same calls hit 0xB8000. */
const uint16_t *vga_cells(void);
const uint8_t *vga_transparency(void);
uint16_t vga_get_cell(int x, int y);
int vga_is_dirty(void);
void vga_mark_clean(void);
/* Lets the pixel layer (fb_*) request a redraw through the text present
   hook: fb drawing sets the flag, keyboard_has_char/getchar present. */
void vga_mark_dirty(void);
int vga_cursor_shown(void);
/* When enabled, newly written cells keep the pixels behind them (the
   renderer skips their background) - used for the desktop gradient. */
void vga_set_transparent_bg(int enabled);

#ifdef __cplusplus
}
#endif

#endif
