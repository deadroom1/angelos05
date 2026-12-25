#include "ui.hpp"
#include "window.hpp"
#include "messagebox.hpp"
#include "notepad.hpp"
#include "files.hpp"
#include "taskman.hpp"
#include "setting.hpp"
#include "registry_editor.hpp"
#include "../../kernel/usermode.h"
#include "../../drivers/vga.h"
#include "../../drivers/keyboard.h"
#include "../../commands/sys_cmd.h"
#include "../../fs/inode.h"
#include "../../utils/string.h"
#include "render.hpp"

extern "C" void shell_run(void);
extern "C" uint32_t kernel_uptime_seconds(void);

/* Main menu (opens above the taskbar "menu" button) */
static const int MENU_X = 1;
static const int MENU_WIDTH = 26;
static const int MENU_ITEMS = 5;
static const int MENU_HEIGHT = MENU_ITEMS + 4; /* 9 */
static const int MENU_Y = 22 - MENU_HEIGHT;    /* bottom sits on row 21 */

/* Application submenu (opens in the corner, one row higher) */
static const int SUB_X = MENU_X + MENU_WIDTH + 1;
static const int SUB_WIDTH = 26;
static const int SUB_ITEMS = 4;
static const int SUB_HEIGHT = SUB_ITEMS + 4;   /* 8 */
static const int SUB_Y = MENU_Y - 1;

static const int TASKBAR_ROW = 23;
static const int INFO_ROW = 22;

/* KDE Plasma "Breeze" palette (0xRRGGBB). */
#define WALL_TOP      0x2E74D8   /* wallpaper: fresh Plasma blue ...        */
#define WALL_BOTTOM   0x071A3E   /* ... fading to deep navy                */
#define PANEL_TOP     0x34393F   /* dark panel / popup body                */
#define PANEL_BOTTOM  0x23262A
#define PANEL_HEAD    0x3B4147   /* popup header, slightly lighter         */
#define PANEL_EDGE    0x454B52   /* hairline highlights on the panel       */
#define PANEL_TEXT    0xE3E7EA   /* light text on dark chrome              */
#define PANEL_DIM     0x9AA1A7   /* hint / secondary text                  */
#define ACCENT_TOP    0x3DAEE9   /* Breeze selection blue ...              */
#define ACCENT_BOTTOM 0x1C8FCF   /* ... gradient                           */

static void desktop_colors(vga_color_t *foreground, vga_color_t *background) {
	uint8_t theme_foreground = (uint8_t)COLOR_WHITE;
	uint8_t theme_background = (uint8_t)COLOR_BLUE;
	settings_theme_colors(settings_get()->theme, &theme_foreground, &theme_background);
	*foreground = (vga_color_t)theme_foreground;
	*background = (vga_color_t)theme_background;
}

/* Taskbar strip colours (pixel layer): the dark Plasma panel. */
#define TASKBAR_TOP    PANEL_TOP
#define TASKBAR_BOTTOM PANEL_BOTTOM

/* VGA palette entry -> 0xRRGGBB for the fb_* text calls. */
static uint32_t ui_rgb(vga_color_t color) {
	return render_vga_rgb((unsigned char)color);
}

/* Centred dialog line: pixel text in graphics mode, VGA cells in text
   mode.  The format/boot flows append these after ui_show_message(). */
static void ui_centered(int row, const char *text, vga_color_t fg) {
	if (render_active()) {
		fb_print_centered(row, text, ui_rgb(fg), 0, 0);
	} else {
		vga_set_color(fg, COLOR_WHITE);
		vga_print_centered(row, text);
	}
}

static void draw_clock_at(int x, int row, vga_color_t foreground, vga_color_t background) {
	(void)foreground;
	(void)background;
	uint32_t seconds = kernel_uptime_seconds();
	uint32_t hours = (seconds / 3600u) % 100u;
	uint32_t minutes = (seconds / 60u) % 60u;
	uint32_t current_seconds = seconds % 60u;
	char clock_text[9] = "00:00:00";
	clock_text[0] = (char)('0' + hours / 10u);
	clock_text[1] = (char)('0' + hours % 10u);
	clock_text[3] = (char)('0' + minutes / 10u);
	clock_text[4] = (char)('0' + minutes % 10u);
	clock_text[6] = (char)('0' + current_seconds / 10u);
	clock_text[7] = (char)('0' + current_seconds % 10u);
	if (render_active()) {
		/* Repaint the strip segment behind the clock so old digits vanish,
		   then draw light pixel text on the dark Plasma panel. */
		int cell_w = render_cell_width();
		int cell_h = render_cell_height();
		render_fill_gradient(x * cell_w, row * cell_h, 9 * cell_w, cell_h,
		                     TASKBAR_TOP, TASKBAR_BOTTOM);
		fb_puts_at(x, row, clock_text, PANEL_TEXT, 0, 0);
		return;
	}
	/* text mode: dark chip like the graphical panel */
	vga_set_color(COLOR_WHITE, COLOR_BLACK);
	vga_puts_at(x, row, clock_text);
}

static void draw_clock(void) {
	vga_color_t foreground;
	vga_color_t background;
	desktop_colors(&foreground, &background);
	/* clock sits at the right end of the taskbar */
	draw_clock_at(VGA_WIDTH - 9, TASKBAR_ROW, background, foreground);
}

static void draw_taskbar(void) {
	vga_color_t foreground;
	vga_color_t background;
	desktop_colors(&foreground, &background);

	int cell_w = render_cell_width();
	int cell_h = render_cell_height();

	if (render_active() && cell_w > 0 && cell_h > 0) {
		/* KDE Plasma panel: a dark strip with a hairline highlight on top,
		   a raised "Applications" launcher on the left, dim status labels
		   and a light clock on the right.  All labels are pixel text. */
		int screen_w = render_screen_width();
		int screen_h = render_screen_height();
		int y = TASKBAR_ROW * cell_h;
		int trim_h = screen_h - (y + cell_h);

		render_fill_gradient(0, y, screen_w, cell_h, PANEL_TOP, PANEL_BOTTOM);
		render_fill_rect(0, y, screen_w, 1, PANEL_EDGE);      /* top hairline */
		render_fill_rect(0, y, screen_w, 1, 0x1B1E22);        /* and its shade */
		if (trim_h > 0) {
			render_fill_rect(0, y + cell_h, screen_w, trim_h, 0x1B1E22);
			render_fill_rect(0, screen_h - 2, screen_w, 2, 0x14161A);
		}

		/* launcher button in the left corner ("Applications" = 12 cells) */
		int button_x = cell_w / 2;
		int button_w = 14 * cell_w;
		render_fill_gradient(button_x, y + 2, button_w, cell_h - 4,
		                     0x454B52, 0x34393F);
		render_fill_rect(button_x, y + 2, button_w, 1, 0x5A6169);
		render_fill_rect(button_x, y + cell_h - 3, button_w, 1, 0x26292E);

		/* hamburger glyph (3 bars) + label */
		int icon_x = button_x + cell_w / 2;
		for (int bar = 0; bar < 3; bar++) {
			render_fill_rect(icon_x, y + 7 + bar * 4, cell_w - 4, 2, ACCENT_TOP);
		}
		fb_puts_at(2, TASKBAR_ROW, "Applications", PANEL_TEXT, 0, 0);

		/* filesystem label in the middle */
		char fs_label[40];
		int p = 0;
		const char *prefix = "Filesystem: ";
		while (*prefix) fs_label[p++] = *prefix++;
		const char *fs_name = fs_type_name();
		while (*fs_name && p < 38) fs_label[p++] = *fs_name++;
		fs_label[p] = 0;
		int fs_x = (VGA_WIDTH - p) / 2 - 2;
		fb_puts_at(fs_x, TASKBAR_ROW, fs_label, PANEL_DIM, 0, 0);

		/* desktop name on the right */
		const char *desktop_name = "AngelOS Desktop: V0.05";
		int name_len = 0;
		while (desktop_name[name_len]) name_len++;
		fb_puts_at(VGA_WIDTH - name_len - 10, TASKBAR_ROW, desktop_name,
		           PANEL_DIM, 0, 0);
		if (settings_get()->show_clock) {
			draw_clock();
		}
		return;
	}

	/* Plain text mode: dark strip along the bottom (same spirit as the
	   graphical Plasma panel) */
	vga_set_color(COLOR_WHITE, COLOR_BLACK);
	for (int x = 0; x < VGA_WIDTH; x++) {
		vga_puts_at(x, TASKBAR_ROW, " ");
	}

	/* launcher button in the left corner */
	vga_set_color(COLOR_WHITE, COLOR_BLUE);
	vga_puts_at(1, TASKBAR_ROW, " Applications ");
	vga_set_color(COLOR_WHITE, COLOR_BLACK);

	/* filesystem label in the middle */
	vga_set_color(COLOR_WHITE, COLOR_BLACK);
	char fs_label[40];
	int p = 0;
	const char *prefix = "Filesystem: ";
	while (*prefix) fs_label[p++] = *prefix++;
	const char *fs_name = fs_type_name();
	while (*fs_name && p < 38) fs_label[p++] = *fs_name++;
	fs_label[p] = 0;
	int fs_x = (VGA_WIDTH - p) / 2 - 2;
	vga_puts_at(fs_x, TASKBAR_ROW, fs_label);

	/* desktop name and clock on the right */
	const char *desktop_name = "AngelOS Desktop: V0.05";
	int name_len = 0;
	while (desktop_name[name_len]) name_len++;
	vga_puts_at(VGA_WIDTH - name_len - 10, TASKBAR_ROW, desktop_name);
	if (settings_get()->show_clock) {
		draw_clock();
	}
}

static void draw_build_info(void) {
	vga_color_t foreground;
	vga_color_t background;
	desktop_colors(&foreground, &background);

	const char *line1 = "AngelOS V:0.05  BUILD ID: AG-0.05";
	const char *line2 = "Powered by Metro-OS";
	int len1 = 0;
	int len2 = 0;
	while (line1[len1]) len1++;
	while (line2[len2]) len2++;

	if (render_active()) {
		uint32_t fg = ui_rgb(foreground);
		fb_puts_at(VGA_WIDTH - len1 - 1, INFO_ROW, line1, fg, 0, 0);
		fb_puts_at(VGA_WIDTH - len2 - 1, INFO_ROW - 1, line2, fg, 0, 0);
		return;
	}
	vga_set_color(foreground, background);
	vga_puts_at(VGA_WIDTH - len1 - 1, INFO_ROW, line1);
	vga_puts_at(VGA_WIDTH - len2 - 1, INFO_ROW - 1, line2);
}

static void draw_desktop(void) {
	vga_color_t foreground;
	vga_color_t background;
	desktop_colors(&foreground, &background);

	vga_disable_cursor();

	/* Wallpaper: a Plasma-style vertical gradient in the pixel layer (a
	   no-op without a framebuffer).  Fresh blue at the top fading to deep
	   navy at the bottom; the text theme still drives text colours. */
	render_fill_gradient(0, 0, render_screen_width(), render_screen_height(),
	                     WALL_TOP, WALL_BOTTOM);

	/* Wipe every text cell: in graphics mode all desktop labels are pixels. */
	vga_set_color(foreground, background);
	vga_set_transparent_bg(1);
	vga_clear();

	if (render_active()) {
		uint32_t fg = ui_rgb(foreground);
		fb_print_centered(7, "AngelOS 0.05", fg, 0, 0);
		fb_print_centered(8, "Metro-OS Version 1.0 codename: D34DR00M-2", fg, 0, 0);
		fb_print_centered(10, "Welcome to the AngelOS desktop", fg, 0, 0);

		if (settings_get()->show_help_bar) {
			fb_puts_at(1, INFO_ROW - 1,
			           "TAB: menu | arrows: move | ENTER: open | ESC: close",
			           fg, 0, 0);
		}

		draw_build_info();
		vga_set_transparent_bg(0);
		draw_taskbar();
		return;
	}

	vga_print_centered(7, "AngelOS 0.05");
	vga_print_centered(8, "Metro-OS Version 1.0 codename: D34DR00M-2");
	vga_print_centered(10, "Welcome to the AngelOS desktop");

	if (settings_get()->show_help_bar) {
		vga_puts_at(1, INFO_ROW - 1, "TAB: menu | arrows: move | ENTER: open | ESC: close");
	}

	draw_build_info();
	vga_set_transparent_bg(0);
	draw_taskbar();
}

static const char *menu_item(int index) {
	switch (index) {
		case 0: return "Application";
		case 1: return "Terminal";
		case 2: return "Information";
		case 3: return "Registry Editor";
		default: return "Shutdown";
	}
}

static const char *sub_item(int index) {
	switch (index) {
		case 0: return "Notepad";
		case 1: return "File Manager";
		case 2: return "Task Manager";
		default: return "Settings";
	}
}

static void draw_menu_window(int x, int y, int width, int height,
                             const char *title, const char **items, int count,
                             int selected) {
	int cell_w = render_cell_width();
	int cell_h = render_cell_height();

	if (render_active() && cell_w > 0 && cell_h > 0 &&
	    x >= 0 && y >= 0 && x + width <= VGA_WIDTH && y + height <= VGA_HEIGHT) {
		/* Kickoff-style popup: hard shadow, dark panel body, a slightly
		   lighter header, a Breeze-blue selection bar and a 1px light edge. */
		int px = x * cell_w;
		int py = y * cell_h;
		int pw = width * cell_w;
		int ph = height * cell_h;

		render_fill_rect(px + 6, py + 6, pw, ph, 0x101317);      /* shadow */
		render_fill_gradient(px, py, pw, ph, PANEL_HEAD, PANEL_BOTTOM); /* body */

		if (selected >= 0 && selected < count) {
			render_fill_gradient(px + cell_w, (y + 2 + selected) * cell_h,
			                     pw - 2 * cell_w, cell_h,
			                     ACCENT_TOP, ACCENT_BOTTOM);
			render_fill_rect(px + cell_w, (y + 2 + selected) * cell_h,
			                 pw - 2 * cell_w, 1, 0x7FD4F5);      /* lit top edge */
		}

		/* header band above the title row */
		render_fill_gradient(px + 2, py + 2, pw - 4, cell_h - 4,
		                     PANEL_HEAD, PANEL_HEAD);
		render_fill_rect(px + 2, py + cell_h - 2, pw - 4, 2, ACCENT_TOP);

		/* 2px dark frame + hairline highlight */
		render_fill_rect(px, py, pw, 2, 0x14181D);
		render_fill_rect(px, py + ph - 2, pw, 2, 0x14181D);
		render_fill_rect(px, py, 2, ph, 0x14181D);
		render_fill_rect(px + pw - 2, py, 2, ph, 0x14181D);
		render_fill_rect(px + 2, py + 2, pw - 4, 1, PANEL_EDGE);

		/* Wipe stale cells out of the panel; the labels are pixel text
		   (fb_*), so the body/title/selection drawn above shows through. */
		vga_set_transparent_bg(1);
		vga_clear_region(x, y, width, height);
		vga_set_transparent_bg(0);

		if (title) {
			fb_puts_at(x + 2, y, title, PANEL_TEXT, 0, 0);
		}
		for (int index = 0; index < count; index++) {
			int row = y + 2 + index;
			uint32_t fg = (index == selected) ? 0xFFFFFF : PANEL_TEXT;
			fb_puts_at(x + 2, row, items[index], fg, 0, 0);
		}
		return;
	}

	/* Plain text mode: dark popup with a blue selection row */
	ui_draw_window(x, y, width, height, title);
	vga_set_color(COLOR_WHITE, COLOR_BLACK);
	for (int row = y + 1; row < y + height - 1; row++) {
		for (int column = x + 1; column < x + width - 1; column++) {
			vga_puts_at(column, row, " ");
		}
	}
	for (int index = 0; index < count; index++) {
		int row = y + 2 + index;
		if (index == selected) {
			vga_set_color(COLOR_WHITE, COLOR_BLUE);
			for (int column = x + 1; column < x + width - 1; column++) {
				vga_puts_at(column, row, " ");
			}
		} else {
			vga_set_color(COLOR_WHITE, COLOR_BLACK);
		}
		vga_puts_at(x + 2, row, items[index]);
	}
	vga_set_color(COLOR_BLACK, COLOR_WHITE);
}

static void draw_main_menu(int selected, int sub_selected, int sub_open) {
	const char *items[MENU_ITEMS];
	for (int i = 0; i < MENU_ITEMS; i++) items[i] = menu_item(i);
	draw_menu_window(MENU_X, MENU_Y, MENU_WIDTH, MENU_HEIGHT,
	                 " Main Menu ", items, MENU_ITEMS, selected);
	/* hint line on the dark panel (text mode keeps a dim chip) */
	if (render_active()) {
		fb_puts_at(MENU_X + 2, MENU_Y + MENU_HEIGHT - 2,
		           "ENTER: open  ESC: close", PANEL_DIM, 0, 0);
	} else {
		vga_set_color(COLOR_WHITE, COLOR_DGRAY);
		vga_puts_at(MENU_X + 2, MENU_Y + MENU_HEIGHT - 2, "ENTER: open  ESC: close");
	}

	if (sub_open) {
		const char *sub[SUB_ITEMS];
		for (int i = 0; i < SUB_ITEMS; i++) sub[i] = sub_item(i);
		draw_menu_window(SUB_X, SUB_Y, SUB_WIDTH, SUB_HEIGHT,
		                 " Application ", sub, SUB_ITEMS, sub_selected);
		if (render_active()) {
			fb_puts_at(SUB_X + 2, SUB_Y + SUB_HEIGHT - 2,
			           "ENTER: run  ESC: back", PANEL_DIM, 0, 0);
		} else {
			vga_set_color(COLOR_WHITE, COLOR_DGRAY);
			vga_puts_at(SUB_X + 2, SUB_Y + SUB_HEIGHT - 2, "ENTER: run  ESC: back");
		}
	}
	vga_set_transparent_bg(0);
	vga_set_color(COLOR_BLACK, COLOR_WHITE);
}

static void wait_for_escape(void) {
	while (keyboard_getchar() != '\033') {
	}
}

extern "C" void ui_show_format_success(void) {
	ui_show_message(" Filesystem ", "HDD formatted successfully");
	ui_centered(15, "Press ENTER to continue", COLOR_BLACK);
	while (keyboard_getchar() != '\n') {
	}
}

extern "C" void ui_confirm_filesystem_format(void) {
	ui_show_message(" Format C: HDD? ", "HDD is not formatted");
	ui_centered(12, "Select filesystem:", COLOR_BLACK);
	ui_centered(13, "[1] AngelFS (native)   [2] FAT32", COLOR_BLACK);
	ui_centered(15, "Press 1 or 2, ESC to cancel", COLOR_BLACK);

	int selected = 0;
	while (1) {
		char key = keyboard_getchar();
		if (key == '1') { selected = FS_TYPE_ANGELFS; break; }
		if (key == '2') { selected = FS_TYPE_FAT32; break; }
		if (key == 27) {
			ui_show_message(" Filesystem ", "Format cancelled");
			ui_centered(15, "Press ENTER to continue", COLOR_BLACK);
			while (keyboard_getchar() != '\n') { }
			return;
		}
	}

	const char *name = (selected == FS_TYPE_FAT32) ? "FAT32" : "AngelFS";
	ui_show_message(" Confirm Format ", "Selected filesystem:");
	ui_centered(13, name, COLOR_BLACK);
	ui_centered(15, "Format HDD? [Y/N]", COLOR_BLACK);
	while (1) {
		char key = keyboard_getchar();
		if (key == 'y' || key == 'Y') {
			fs_set_type(selected);
			if (fs_format()) {
				ui_show_format_success();
			} else {
				ui_show_message(" Filesystem ", "HDD format failed");
				ui_centered(15, "Press ENTER to continue", COLOR_BLACK);
				while (keyboard_getchar() != '\n') { }
			}
			return;
		}
		if (key == 'n' || key == 'N') {
			ui_show_message(" Filesystem ", "Format cancelled");
			ui_centered(15, "Press ENTER to continue", COLOR_BLACK);
			while (keyboard_getchar() != '\n') { }
			return;
		}
	}
}

static void open_terminal(void) {
	if (render_active()) {
		/* Full-screen terminal window: chrome and interior come from the
		   graphical window, the shell then writes opaque cells on top. */
		ui_draw_window(1, 1, 78, 23, " Terminal ");
		vga_set_color(COLOR_BLACK, COLOR_WHITE);
		vga_set_transparent_bg(0);
		vga_set_clip(2, 2, 76, 21);
		shell_run();
		vga_reset_clip();
		return;
	}

	vga_set_color(COLOR_BLACK, COLOR_WHITE);
	vga_clear();
	ui_draw_window(1, 1, 78, 23, " Terminal ");
	vga_set_color(COLOR_BLACK, COLOR_WHITE);
	vga_set_clip(2, 2, 76, 21);
	shell_run();
	vga_reset_clip();
}

static const char *settings_elf_path(void) {
	return (fs_get_type() == FS_TYPE_FAT32) ? "/bin/settings.elf" : "/settings.elf";
}

static int launch_volume_program_quiet(const char *path) {
	static char *arguments[1];
	arguments[0] = (char *)path;

	int slot = usermode_exec(path, 1, arguments);
	if (slot < 0) return 0;
	usermode_wait(slot);
	return 1;
}

static int launch_volume_program(const char *path) {
	if (launch_volume_program_quiet(path)) return 1;
	ui_show_message(" Launch failed ", "The program is not on the volume");
	ui_centered(15, "Run 'make image' to install it", COLOR_BLACK);
	while (keyboard_getchar() != '\033') {
	}
	return 0;
}

static int launch_settings_program(void) {
	const char *primary = settings_elf_path();
	if (launch_volume_program_quiet(primary)) return 1;
	/* Fallback for mixed/legacy layouts */
	if (fs_get_type() == FS_TYPE_FAT32) {
		if (launch_volume_program_quiet("/settings.elf")) return 1;
		if (launch_volume_program_quiet("/bin/SETTINGS.ELF")) return 1;
	} else {
		if (launch_volume_program_quiet("/bin/settings.elf")) return 1;
	}
	/* Show error once */
	return launch_volume_program(primary);
}

static void launch_app(int index) {
	switch (index) {
		case 0:
			notepad_run();
			break;
		case 1:
			files_run();
			break;
		case 2:
			taskman_run();
			break;
		default:
			settings_open_gui();
			settings_load();
			break;
	}
	draw_desktop();
}

static void open_system_info(void) {
	if (render_active()) {
		/* Window on the desktop: repaint the whole desktop gradient first -
		   clearing cells alone would leave the open menu's pixels visible
		   around the window - then redraw the taskbar over it.  The labels
		   are pixel text (fb_*). */
		render_fill_gradient(0, 0, render_screen_width(), render_screen_height(),
		                     WALL_TOP, WALL_BOTTOM);
		vga_set_transparent_bg(1);
		vga_clear_region(0, 0, VGA_WIDTH, TASKBAR_ROW);
		draw_taskbar();
		ui_draw_window(10, 3, 60, 18, " information ");
		uint32_t fg = ui_rgb(COLOR_BLACK);
		fb_puts_at(15, 5, "System Information", fg, 0, 0);
		fb_puts_at(15, 6, "----------------------------------------", fg, 0, 0);
		fb_puts_at(15, 8, "System Name: AngelOS", fg, 0, 0);
		fb_puts_at(15, 9, "Build ID: AG-0.05", fg, 0, 0);
		fb_puts_at(15, 10, "Kernel: Metro-OS Version 1.0", fg, 0, 0);
		fb_puts_at(15, 11, "Codename: D34DR00M-2", fg, 0, 0);
		fb_puts_at(15, 13, "Filesystem:", fg, 0, 0);
		fb_puts_at(27, 13, fs_type_name(), fg, 0, 0);
		fb_puts_at(15, 14,
		           fs_check() ? "Integrity: clean" : "Integrity: errors detected",
		           fg, 0, 0);
		fb_print_centered(18, "Press ESC to return", fg, 0, 0);
		wait_for_escape();
		return;
	}

	vga_set_color(COLOR_BLACK, COLOR_WHITE);
	vga_clear();
	ui_draw_window(10, 3, 60, 18, " information ");
	vga_set_color(COLOR_BLACK, COLOR_WHITE);
	vga_puts_at(15, 5, "System Information");
	vga_set_color(COLOR_BLACK, COLOR_WHITE);
	vga_puts_at(15, 6, "----------------------------------------");
	vga_set_color(COLOR_BLACK, COLOR_WHITE);
	vga_puts_at(15, 8, "System Name: AngelOS");
	vga_puts_at(15, 9, "Build ID: AG-0.05");
	vga_puts_at(15, 10, "Kernel: Metro-OS Version 1.0");
	vga_puts_at(15, 11, "Codename: D34DR00M-2");
	vga_puts_at(15, 13, "Filesystem:");
	vga_puts_at(27, 13, fs_type_name());
	vga_puts_at(15, 14, fs_check() ? "Integrity: clean" : "Integrity: errors detected");
	vga_print_centered(18, "Press ESC to return");
	wait_for_escape();
}

static void open_settings(void) {
	settings_open_gui();
	settings_load();
	draw_desktop();
}

extern "C" void ui_run(void) {
	int menu_open = 0;
	int selected = 0;
	int sub_selected = 0;
	int sub_open = 0;

	settings_load();
	draw_desktop();
	uint32_t last_clock = kernel_uptime_seconds();
	while (1) {
		if (!keyboard_has_char()) {
			uint32_t current_clock = kernel_uptime_seconds();
			if (current_clock != last_clock) {
				draw_clock();
				last_clock = current_clock;
			}
			__asm__ volatile("hlt");
			continue;
		}
		char key = keyboard_getchar();
		if (key == '\t' && !menu_open) {
			menu_open = 1;
			selected = 0;
			sub_selected = 0;
			sub_open = 0;
			draw_main_menu(selected, sub_selected, sub_open);
			continue;
		}
		if (!menu_open) continue;

		if (!sub_open) {
			if (key == '\033') {
				menu_open = 0;
				draw_desktop();
			} else if (key == KEY_UP) {
				selected = (selected + MENU_ITEMS - 1) % MENU_ITEMS;
				draw_main_menu(selected, sub_selected, sub_open);
			} else if (key == KEY_DOWN) {
				selected = (selected + 1) % MENU_ITEMS;
				draw_main_menu(selected, sub_selected, sub_open);
			} else if (key == KEY_RIGHT && selected == 0) {
				sub_open = 1;
				draw_main_menu(selected, sub_selected, sub_open);
			} else if (key == '\n' || key == ' ') {
				if (selected == 0) {
					sub_open = 1;
					draw_main_menu(selected, sub_selected, sub_open);
				} else if (selected == 1) {
					menu_open = 0;
					open_terminal();
					draw_desktop();
				} else if (selected == 2) {
					menu_open = 0;
					open_system_info();
					draw_desktop();
				} else if (selected == 3) {
					menu_open = 0;
					registry_run();
					draw_desktop();
				} else {
					cmd_shutdown();
				}
			}
			continue;
		}

		/* Submenu (Application) active */
		if (key == '\033' || key == KEY_LEFT) {
			sub_open = 0;
			draw_desktop();
			draw_main_menu(selected, sub_selected, sub_open);
		} else if (key == KEY_UP) {
			sub_selected = (sub_selected + SUB_ITEMS - 1) % SUB_ITEMS;
			draw_main_menu(selected, sub_selected, sub_open);
		} else if (key == KEY_DOWN) {
			sub_selected = (sub_selected + 1) % SUB_ITEMS;
			draw_main_menu(selected, sub_selected, sub_open);
		} else if (key == '\n' || key == ' ') {
			menu_open = 0;
			sub_open = 0;
			launch_app(sub_selected);
		}
	}
}
