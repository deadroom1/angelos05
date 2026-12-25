#include "messagebox.hpp"
#include "window.hpp"
#include "render.hpp"
#include "../../drivers/vga.h"

/* Graphical modal dialog: a full-screen gradient backdrop, then a centred
   window with a drop shadow.  The message text is written transparent so it
   sits on the drawn body.  The transparency mode is left enabled when this
   returns - the format/boot flows append their own centred lines. */

void ui_show_message(const char *title, const char *message) {
	if (render_active()) {
		/* dark modal scrim over whatever was on screen (Plasma dim) */
		render_fill_gradient(0, 0, render_screen_width(), render_screen_height(),
		                     0x1E2126, 0x0B0D10);
		vga_set_transparent_bg(1);
		vga_clear(); /* wipe the old text cells */

		/* Rows 9..15: the message sits at row 11 so the format flow can
		   use rows 12/13/15 without overwriting it pixel-for-pixel. */
		ui_draw_window(18, 8, 44, 9, title);
		fb_print_centered(11, message, render_vga_rgb(COLOR_BLACK), 0, 0);
		fb_print_centered(14, "Press ESC to return",
		                  render_vga_rgb(COLOR_BLACK), 0, 0);
		return;
	}

	vga_set_color(COLOR_BLACK, COLOR_WHITE);
	vga_clear();
	ui_draw_window(18, 9, 44, 7, title);
	vga_set_color(COLOR_BLACK, COLOR_WHITE);
	vga_print_centered(12, message);
	vga_print_centered(14, "Press ESC to return");
}
