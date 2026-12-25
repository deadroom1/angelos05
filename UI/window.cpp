#include "window.hpp"
#include "render.hpp"
#include "../../drivers/vga.h"

/* Graphical window chrome in the KDE Plasma "Breeze" style (0xRRGGBB):
   a hard drop shadow, a light body, a neutral grey frame, a light title
   bar with dark text and the three window buttons (minimise / maximise /
   close) on the right.  The cell text is painted transparent on top, so
   the window looks like a real widget instead of an ASCII box. */

#define WIN_SHADOW   0x14181D
#define WIN_BORDER   0x8C949D
#define TITLE_TOP    0xFDFDFE
#define TITLE_BOTTOM 0xD8DDE3
#define TITLE_TEXT   0x14181C
#define TITLE_LINE   0xAEB5BD
#define BTN_FACE     0xC9CED4
#define BTN_EDGE     0xA3ABB3
#define BTN_GLYPH    0x31363B

/* Classic space-drawn window, kept for boot loaders that did not provide a
   framebuffer (plain VGA text mode).  Restyled the same way: dark shadow,
   grey frame, blue title bar with white text. */
static void draw_window_text(int x, int y, int width, int height,
                             const char *title) {
	int right = x + width - 1;
	int bottom = y + height - 1;

	/* dark drop shadow (right + bottom) */
	vga_set_color(COLOR_BLACK, COLOR_DGRAY);
	if (right + 1 < VGA_WIDTH) {
		for (int row = y + 1; row <= bottom + 1 && row < VGA_HEIGHT; row++) {
			vga_puts_at(right + 1, row, " ");
		}
	}
	if (bottom + 1 < VGA_HEIGHT) {
		for (int column = x + 1; column <= right + 1 && column < VGA_WIDTH; column++) {
			vga_puts_at(column, bottom + 1, " ");
		}
	}

	/* grey frame: sides + bottom */
	vga_set_color(COLOR_WHITE, COLOR_LGRAY);
	for (int column = x; column <= right; column++) {
		vga_puts_at(column, bottom, " ");
	}
	for (int row = y + 1; row < bottom; row++) {
		vga_puts_at(x, row, " ");
		vga_puts_at(right, row, " ");
	}

	/* blue title bar across the top */
	vga_set_color(COLOR_WHITE, COLOR_BLUE);
	for (int column = x; column <= right; column++) {
		vga_puts_at(column, y, " ");
	}
	if (title) {
		vga_puts_at(x + 2, y, title);
	}
	vga_set_color(COLOR_BLACK, COLOR_WHITE);
}

/* Title bar buttons (kind: 0 = minimise, 1 = maximise, 2 = close). */
static void title_button(int bx, int by, int kind) {
	render_fill_rect(bx, by, 12, 12, BTN_FACE);
	render_draw_rect(bx, by, 12, 12, BTN_EDGE);
	if (kind == 0) {
		render_fill_rect(bx + 3, by + 7, 6, 2, BTN_GLYPH);
	} else if (kind == 1) {
		render_draw_rect(bx + 3, by + 3, 6, 6, BTN_GLYPH);
	} else {
		for (int i = 0; i < 6; i++) {
			render_fill_rect(bx + 3 + i, by + 3 + i, 1, 1, BTN_GLYPH);
			render_fill_rect(bx + 8 - i, by + 3 + i, 1, 1, BTN_GLYPH);
		}
	}
}

void ui_draw_window(int x, int y, int width, int height, const char *title) {
	int cell_w = render_cell_width();
	int cell_h = render_cell_height();
	if (!render_active() || cell_w <= 0 || cell_h <= 0 ||
	    x < 0 || y < 0 || width < 3 || height < 2 ||
	    x + width > VGA_WIDTH || y + height > VGA_HEIGHT) {
		draw_window_text(x, y, width, height, title);
		return;
	}

	int px = x * cell_w;
	int py = y * cell_h;
	int pw = width * cell_w;
	int ph = height * cell_h;
	int title_h = cell_h - 4; /* title bar fills the first cell row */

	/* hard drop shadow */
	render_fill_rect(px + 6, py + 6, pw, ph, WIN_SHADOW);

	/* light body */
	render_fill_gradient(px, py, pw, ph, 0xFFFFFF, 0xE8ECF1);

	/* light title bar in the first cell row */
	render_fill_gradient(px + 2, py + 2, pw - 4, title_h,
	                     TITLE_TOP, TITLE_BOTTOM);
	/* separator under the title bar */
	render_fill_rect(px + 2, py + 2 + title_h, pw - 4, 2, TITLE_LINE);

	/* 2px neutral frame */
	render_fill_rect(px, py, pw, 2, WIN_BORDER);
	render_fill_rect(px, py + ph - 2, pw, 2, WIN_BORDER);
	render_fill_rect(px, py, 2, ph, WIN_BORDER);
	render_fill_rect(px + pw - 2, py, 2, ph, WIN_BORDER);

	/* window buttons, right-aligned inside the title bar */
	int by = py + 2 + (title_h - 12) / 2;
	int close_x = px + pw - 2 - 12;
	title_button(close_x, by, 2);
	title_button(close_x - 18, by, 1);
	title_button(close_x - 36, by, 0);

	/* Clear the window cells (transparent) so no stale desktop text bleeds
	   through the chrome.  The title is pixel text (fb_*): interior cells
	   stay transparent too, so application text composites over the body. */
	vga_set_transparent_bg(1);
	vga_clear_region(x, y, width, height);
	if (title) {
		/* keep long titles from running under the window buttons */
		char shown[64];
		int max_cells = width - 8;
		if (max_cells > 63) max_cells = 63;
		if (max_cells < 0) max_cells = 0;
		int i = 0;
		while (title[i] && i < max_cells) {
			shown[i] = title[i];
			i++;
		}
		shown[i] = 0;
		fb_puts_at(x + 2, y, shown, TITLE_TEXT, 0, 0);
	}
	vga_set_transparent_bg(0);
	vga_set_color(COLOR_BLACK, COLOR_WHITE);
}
