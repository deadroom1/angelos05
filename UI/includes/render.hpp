#ifndef ANGELOS_RENDER_HPP
#define ANGELOS_RENDER_HPP

#include "types.h"

/* Graphical layer for AngelOS: the boot loader hands us a linear
   framebuffer (VBE), the renderer draws the logical 80x25 text screen
   on top of a pixel layer using the 8x16 bitmap font.

   Every function is a no-op when no framebuffer was provided, so the
   kernel keeps falling back to plain VGA text mode untouched. */

#ifdef __cplusplus
extern "C" {
#endif

/* Parse the multiboot framebuffer info. Returns 1 when graphics is active. */
int render_init(uint32_t magic, const void *mboot);

/* Identity-maps the framebuffer; call right after paging_init(). */
void render_map(void);

int render_active(void);
/* 1 once the framebuffer pages are identity-mapped (safe to draw). */
int render_mapped(void);
int render_screen_width(void);
int render_screen_height(void);

/* Pixel size of one 80x25 text cell (0 when graphics is inactive). The
   graphical UI aligns its panels, taskbar and windows to this grid so the
   cell text lands exactly inside the drawn shapes. */
int render_cell_width(void);
int render_cell_height(void);

/* Composes the logical text screen over the pixel layer and copies the
   result to the framebuffer. */
void render_present(void);
void render_present_if_dirty(void);

/* Pixel layer: drawn under the text cells and kept between frames. */
void render_clear_screen(uint32_t rgb);
void render_fill_rect(int x, int y, int w, int h, uint32_t rgb);
void render_draw_rect(int x, int y, int w, int h, uint32_t rgb);
void render_fill_gradient(int x, int y, int w, int h,
                          uint32_t top, uint32_t bottom);
void render_draw_char(int x, int y, char c, uint32_t fg, uint32_t bg,
                      int opaque);

/* VGA 16 colour palette entry -> 0xRRGGBB. */
uint32_t render_vga_rgb(unsigned char index);

/* Demo resolution/scale mode: 0=1024x768(native), 1=800x600(demo), 2=1280x720(demo). */
void render_set_demo_resolution(uint8_t mode);
uint8_t render_get_demo_resolution(void);
/* Apply real framebuffer resolution (BGA/QEMU). Returns 1 on success. */
int render_apply_resolution(uint8_t mode);

/* --- direct framebuffer drawing (fb_*) ------------------------------
   Text and shapes painted straight into the pixel layer with the 8x16
   font - the UI chrome (menus, window titles, dialogs, taskbar) uses
   these so its labels are real pixels instead of VGA cells.  Every
   function is a no-op without a framebuffer and marks the screen dirty
   so the present hook pushes it out. */

void fb_fill_rect(int x, int y, int w, int h, uint32_t rgb);
void fb_draw_rect(int x, int y, int w, int h, uint32_t rgb);
void fb_fill_gradient(int x, int y, int w, int h,
                      uint32_t top, uint32_t bottom);
/* Pixel coordinates; bg is painted first only when opaque != 0. */
void fb_draw_text(int x, int y, const char *text,
                  uint32_t fg, uint32_t bg, int opaque);
/* Cell-aligned (glyph centred in its cell block, same grid the text
   layer uses); bg fills the whole cell block when opaque != 0. */
void fb_puts_at(int col, int row, const char *text,
                uint32_t fg, uint32_t bg, int opaque);
void fb_print_centered(int row, const char *text,
                       uint32_t fg, uint32_t bg, int opaque);

#ifdef __cplusplus
}
#endif

#endif
