#include "notepad.hpp"
#include "window.hpp"
#include "../UI/includes/render.hpp"
#include "../drivers/vga.h"
#include "../drivers/keyboard.h"
#include "../fs/inode.h"
#include "../utils/string.h"

#define NP_MAX_LINES   64
#define NP_LINE_COLS   76

#define NP_WINDOW_X     0
#define NP_WINDOW_Y     0
#define NP_WINDOW_W    80
#define NP_WINDOW_H    24

#define NP_TEXT_LEFT    2
#define NP_TEXT_TOP     3
#define NP_TEXT_ROWS   17
#define NP_STATUS_ROW  20
#define NP_BAR_ROW     2
#define NP_HINT_ROW    23

#define NP_TAB_WIDTH    4

/* ── ribbon bar geometry (bottom row) ────────────────── */
#define NP_BAR_MENU_X  (NP_WINDOW_X + 2)
#define NP_BAR_HELP_X  (NP_WINDOW_X + 11)
#define NP_DROP_TOP     (NP_BAR_ROW + 1)
#define NP_MENU_ITEMS   2
#define NP_HELP_ITEMS   1

static const char NP_DEFAULT_PATH[] = "/NOTES.TXT";

static char np_path[FS_MAX_NAME_LEN];
static char np_lines[NP_MAX_LINES][NP_LINE_COLS + 1];
static char np_file_buffer[NP_MAX_LINES * (NP_LINE_COLS + 1) + 1];

static int np_line_count = 1;
static int np_cursor_line = 0;
static int np_cursor_col = 0;
static int np_scroll = 0;
static int np_modified = 0;
static int np_saved_flash = 0;
static const char *np_message = (const char *)0;

/* Read-only mode (files on the CD): the document comes from a buffer,
   editing and saving are disabled and ESC always leaves immediately. */
static int np_readonly = 0;
static const char *np_buffer = (const char *)0;
static size_t np_buffer_size = 0;

/* Set by the popup menu's "back to desktop" entry. */
static int np_leave = 0;
/* Ribbon-style bottom menu bar state: 0 = normal list, 1 = menu tab focused,
   2 = help tab focused, 3 = dropdown open. */
static int np_bar_active = 0;
/* Which tab has focus when the bar is active: 0 = menu, 1 = help. */
static int np_bar_focus = 0;


static int np_append(char *out, int position, const char *text) {
    while (*text) out[position++] = *text++;
    return position;
}

static int np_append_number(char *out, int position, int value) {
    char digits[12];
    int count = 0;
    if (value == 0) digits[count++] = '0';
    while (value > 0) {
        digits[count++] = (char)('0' + value % 10);
        value /= 10;
    }
    while (count > 0) out[position++] = digits[--count];
    return position;
}

static void np_pad_row(char *row) {
    int length = (int)strlen(row);
    for (int index = length; index < NP_LINE_COLS; index++) row[index] = ' ';
    row[NP_LINE_COLS] = 0;
}

static void np_reset(void) {
    memset(np_lines, 0, sizeof(np_lines));
    np_line_count = 1;
    np_cursor_line = 0;
    np_cursor_col = 0;
    np_scroll = 0;
    np_modified = 0;
    np_saved_flash = 0;
}

static int np_length(int line) {
    return (int)strlen(np_lines[line]);
}

static void np_ensure_visible(void) {
    if (np_cursor_line < np_scroll) np_scroll = np_cursor_line;
    if (np_cursor_line >= np_scroll + NP_TEXT_ROWS) {
        np_scroll = np_cursor_line - NP_TEXT_ROWS + 1;
    }
    if (np_scroll < 0) np_scroll = 0;
}

static void np_insert(char character) {
    int length = np_length(np_cursor_line);
    if (length >= NP_LINE_COLS) return;
    if (np_cursor_col > length) np_cursor_col = length;

    for (int index = length; index > np_cursor_col; index--) {
        np_lines[np_cursor_line][index] = np_lines[np_cursor_line][index - 1];
    }
    np_lines[np_cursor_line][np_cursor_col] = character;
    np_lines[np_cursor_line][length + 1] = 0;
    np_cursor_col++;
    np_modified = 1;
    np_saved_flash = 0;
}

static void np_backspace(void) {
    if (np_cursor_col > 0) {
        int length = np_length(np_cursor_line);
        for (int index = np_cursor_col - 1; index < length; index++) {
            np_lines[np_cursor_line][index] = np_lines[np_cursor_line][index + 1];
        }
        np_cursor_col--;
        np_modified = 1;
        np_saved_flash = 0;
    } else if (np_cursor_line > 0) {
        int previous = np_cursor_line - 1;
        int previous_length = np_length(previous);
        int current_length = np_length(np_cursor_line);
        if (previous_length + current_length > NP_LINE_COLS) return;

        memcpy(np_lines[previous] + previous_length,
               np_lines[np_cursor_line],
               (size_t)current_length + 1);

        for (int index = np_cursor_line; index + 1 < np_line_count; index++) {
            memcpy(np_lines[index], np_lines[index + 1], NP_LINE_COLS + 1);
        }
        memset(np_lines[np_line_count - 1], 0, NP_LINE_COLS + 1);
        np_line_count--;
        np_cursor_line = previous;
        np_cursor_col = previous_length;
        np_modified = 1;
        np_saved_flash = 0;
    }
}

static void np_delete(void) {
    int length = np_length(np_cursor_line);
    if (np_cursor_col < length) {
        for (int index = np_cursor_col; index < length; index++) {
            np_lines[np_cursor_line][index] = np_lines[np_cursor_line][index + 1];
        }
        np_modified = 1;
        np_saved_flash = 0;
    } else if (np_cursor_line + 1 < np_line_count) {
        int next_length = np_length(np_cursor_line + 1);
        if (length + next_length > NP_LINE_COLS) return;

        memcpy(np_lines[np_cursor_line] + length,
               np_lines[np_cursor_line + 1],
               (size_t)next_length + 1);

        for (int index = np_cursor_line + 1; index + 1 < np_line_count; index++) {
            memcpy(np_lines[index], np_lines[index + 1], NP_LINE_COLS + 1);
        }
        memset(np_lines[np_line_count - 1], 0, NP_LINE_COLS + 1);
        np_line_count--;
        np_modified = 1;
        np_saved_flash = 0;
    }
}

static void np_newline(void) {
    if (np_line_count >= NP_MAX_LINES) return;

    int length = np_length(np_cursor_line);
    if (np_cursor_col > length) np_cursor_col = length;

    for (int index = np_line_count; index > np_cursor_line + 1; index--) {
        memcpy(np_lines[index], np_lines[index - 1], NP_LINE_COLS + 1);
    }

    int tail = length - np_cursor_col;
    memcpy(np_lines[np_cursor_line + 1],
           np_lines[np_cursor_line] + np_cursor_col,
           (size_t)tail);
    np_lines[np_cursor_line + 1][tail] = 0;
    np_lines[np_cursor_line][np_cursor_col] = 0;

    np_line_count++;
    np_cursor_line++;
    np_cursor_col = 0;
    np_modified = 1;
    np_saved_flash = 0;
}

static int np_serialize(size_t *out_size) {
    size_t position = 0;
    for (int line = 0; line < np_line_count; line++) {
        size_t length = strlen(np_lines[line]);
        memcpy(np_file_buffer + position, np_lines[line], length);
        position += length;
        if (line + 1 < np_line_count) np_file_buffer[position++] = '\n';
    }
    np_file_buffer[position] = 0;
    *out_size = position;
    return 1;
}

static int np_save(void) {
    size_t size = 0;
    np_serialize(&size);

    if (size == 0) {
        np_message = "Nothing to save: the document is empty";
        return 0;
    }
    if (!fs_check()) {
        np_message = "Save failed: AngelFS is not available on C: HDD";
        return 0;
    }

    int saved;
    if (fs_exists(np_path)) {
        saved = fs_write_file(np_path, np_file_buffer, size);
    } else {
        saved = fs_create_file(np_path, np_file_buffer);
    }

    if (!saved) {
        np_message = "Save failed: disk full or write error";
        return 0;
    }
    return 1;
}

static void np_parse(const char *data, size_t size) {
    int line = 0;
    int column = 0;
    for (size_t index = 0; index < size && line < NP_MAX_LINES; index++) {
        char character = data[index];
        if (character == '\n') {
            np_lines[line][column] = 0;
            line++;
            column = 0;
        } else if (character == '\r') {
            continue;
        } else if (column < NP_LINE_COLS) {
            np_lines[line][column++] = character;
        }
    }
    if (line < NP_MAX_LINES) {
        np_lines[line][column] = 0;
        line++;
    }
    np_line_count = line > 0 ? line : 1;
}

static void np_load(void) {
    /* Read-only documents arrive as a buffer (CD content). */
    if (np_buffer) {
        np_parse(np_buffer, np_buffer_size);
        return;
    }
    if (!fs_check()) return;

    size_t size = 0;
    if (!fs_read_file(np_path, np_file_buffer, sizeof(np_file_buffer), &size)) return;
    
    /* اگر فایل خالی بود، هیچ کاری نکن */
    if (size == 0) return;

    np_parse(np_file_buffer, size);
}

/* ── ribbon-style bottom menu bar (mirrors the file manager) ── */
static void np_set_path(const char *path);

static void np_fill_row(int row, int from_x, int to_x) {
    char spaces[NP_LINE_COLS + 1];
    int width = to_x - from_x + 1;
    if (width < 0) width = 0;
    if (width > NP_LINE_COLS) width = NP_LINE_COLS;
    for (int index = 0; index < width; index++) spaces[index] = ' ';
    spaces[width] = 0;
    vga_puts_at(from_x, row, spaces);
}

static void np_draw_button(int x, const char *text, int state) {
    if (state == 2) {
        vga_set_color(COLOR_BLACK, COLOR_YELLOW);
    } else if (state == 1) {
        vga_set_color(COLOR_BLACK, COLOR_LGRAY);
    } else {
        vga_set_color(COLOR_BLACK, COLOR_WHITE);
    }
    vga_puts_at(x, NP_BAR_ROW, text);
}

static void np_draw_bar(void) {
    if (render_active()) {
        int cw = render_cell_width();
        int ch = render_cell_height();
        fb_fill_rect((NP_WINDOW_X + 1) * cw, NP_BAR_ROW * ch, (NP_WINDOW_W - 2) * cw, ch, 0xD8DDE3);
        int tx = (np_bar_focus == 0 ? NP_BAR_MENU_X : NP_BAR_HELP_X) * cw;
        uint32_t bg = np_bar_active ? 0x3DAEE9 : 0xC4CAD1;
        uint32_t fg = np_bar_active ? 0xFFFFFF : 0x1F2326;
        fb_fill_rect(tx, NP_BAR_ROW * ch, 6 * cw, ch, bg);
        const char *label = np_bar_focus == 0 ? " File " : " Help ";
        fb_draw_text(tx + 4, NP_BAR_ROW * ch + 4, label, fg, 0, 0);
        vga_set_transparent_bg(1);
        vga_set_color(COLOR_BLACK, COLOR_WHITE);
        np_fill_row(NP_BAR_ROW, NP_WINDOW_X + 1, NP_WINDOW_X + NP_WINDOW_W - 2);
        vga_set_transparent_bg(0);
        return;
    }
    vga_set_color(COLOR_BLACK, COLOR_LGRAY);
    np_fill_row(NP_BAR_ROW, NP_WINDOW_X + 1, NP_WINDOW_X + NP_WINDOW_W - 2);

    np_draw_button(NP_BAR_MENU_X, " File ",
                   np_bar_focus == 0 ? (np_bar_active ? 2 : 1) : 0);
    np_draw_button(NP_BAR_HELP_X, " Help ",
                   np_bar_focus == 1 ? (np_bar_active ? 2 : 1) : 0);
}

static int np_drop_count(int which) {
    return which == 0 ? NP_MENU_ITEMS : NP_HELP_ITEMS;
}

/* The menu tab: create a new file, back to desktop.  The help tab has
   "about notepad". */
static const char *np_drop_item(int which, int index) {
    if (which == 0) {
        if (index == 0) return " Create a New File ";
        return " Back to desktop ";
    }
    return " about notepad ";
}

/* The box grows upwards from the bar so its bottom edge meets the button. */
static void np_drop_box(int which, int *out_x, int *out_y, int *out_w,
                        int *out_h) {
    *out_h = np_drop_count(which) + 3;      /* border + padding + items + border */
    *out_y = NP_DROP_TOP;
    *out_x = (which == 0) ? NP_BAR_MENU_X : NP_BAR_HELP_X;
    *out_w = (which == 0) ? 46 : 32;
}

static void np_draw_dropdown(int which, int selected) {
    int x, y, w, h;
    np_drop_box(which, &x, &y, &w, &h);
    if (render_active()) {
        int cw = render_cell_width();
        int ch = render_cell_height();
        fb_fill_rect((x + 1) * cw, (y + 1) * ch, w * cw, h * ch, 0x14181D);
        fb_fill_rect(x * cw, y * ch, w * cw, h * ch, 0x2A2E32);
        fb_draw_rect(x * cw, y * ch, w * cw, h * ch, 0x5A626A);
        for (int index = 0; index < np_drop_count(which); index++) {
            int row = y + 1 + index;
            uint32_t bg = (index == selected) ? 0x3DAEE9 : 0x2A2E32;
            uint32_t fg = (index == selected) ? 0xFFFFFF : 0xE6E8EA;
            fb_fill_rect((x + 1) * cw, row * ch, (w - 2) * cw, ch, bg);
            fb_draw_text((x + 2) * cw + 2, row * ch + 4, np_drop_item(which, index), fg, 0, 0);
        }
        vga_set_transparent_bg(1);
        vga_set_color(COLOR_WHITE, COLOR_BLACK);
        for (int row = y; row < y + h; row++) np_fill_row(row, x, x + w - 1);
        vga_set_transparent_bg(0);
        return;
    }
    int right = x + w - 1;
    int bottom = y + h - 1;
    vga_set_color(COLOR_DGRAY, COLOR_DGRAY);
    for (int row = y + 1; row <= bottom + 1; row++) np_fill_row(row, x + 1, right + 1);
    vga_set_color(COLOR_BLACK, COLOR_YELLOW);
    np_fill_row(y, x, right); np_fill_row(bottom, x, right);
    for (int row = y + 1; row < bottom; row++) { np_fill_row(row, x, x); np_fill_row(row, right, right); }
    vga_set_color(COLOR_BLACK, COLOR_WHITE);
    for (int row = y + 1; row < bottom; row++) np_fill_row(row, x + 1, right - 1);
    for (int index = 0; index < np_drop_count(which); index++) {
        int row = y + 2 + index;
        if (index == selected) { vga_set_color(COLOR_WHITE, COLOR_LBLUE); np_fill_row(row, x + 1, right - 1); }
        else vga_set_color(COLOR_BLACK, COLOR_WHITE);
        vga_puts_at(x + 3, row, np_drop_item(which, index));
    }
    vga_set_color(COLOR_BLACK, COLOR_WHITE);
}

/* The "Create a New File" menu entry: prompts for a name, creates the
   file next to the current one and opens it in the notepad. */

static void np_about(void) {
    if (render_active()) {
        int cw=render_cell_width(), ch=render_cell_height();
        fb_fill_rect(0,0,render_screen_width(),render_screen_height(),0x1E1E1E);
        int x=(NP_WINDOW_X+10)*cw, y=(NP_WINDOW_Y+4)*ch, w=50*cw, h=12*ch;
        fb_fill_rect(x+4,y+4,w,h,0x101418);
        fb_fill_rect(x,y,w,h,0xF4F6F8);
        fb_draw_rect(x,y,w,h,0x9AA3AD);
        fb_fill_rect(x,y,w,28,0x2D6CDF);
        fb_draw_text(x+10,y+6,"About Notepad",0xFFFFFF,0,0);
        fb_draw_text(x+20,y+50,"AngelOS Notepad  Version: 0.5",0x1F2326,0,0);
        fb_draw_text(x+20,y+74,"Simple text editor for AngelOS.",0x4A5158,0,0);
        fb_draw_text(x+20,y+104,"Ctrl+S save   ESC exit   TAB menu",0x4A5158,0,0);
        fb_fill_rect(x+w-90,y+h-34,70,24,0x2D6CDF);
        fb_draw_text(x+w-72,y+h-28,"OK",0xFFFFFF,0,0);
        fb_draw_text(x+20,y+h-28,"Press ENTER or ESC to close",0x6A727A,0,0);
        /* keep vga layer transparent */
        vga_set_transparent_bg(1); vga_set_color(COLOR_BLACK,COLOR_WHITE);
        for(int r=0;r<25;r++) for(int c=0;c<80;c++) vga_puts_at(c,r," ");
        vga_set_transparent_bg(0);
    } else {
        vga_set_color(COLOR_BLACK, COLOR_WHITE);
        vga_clear();
        ui_draw_window(NP_WINDOW_X + 10, NP_WINDOW_Y + 4, 50, 12, " About Notepad ");
        vga_set_color(COLOR_BLACK, COLOR_WHITE);
        vga_puts_at(NP_WINDOW_X + 14, NP_WINDOW_Y + 7, "AngelOS Notepad Version: 0.5");
        vga_puts_at(NP_WINDOW_X + 14, NP_WINDOW_Y + 9, "Simple text editor for AngelOS.");
        vga_puts_at(NP_WINDOW_X + 14, NP_WINDOW_Y + 12, "Press ESC to return");
    }
    for (;;) {
        char k = keyboard_getchar();
        if (k == '\n' || k == '\r' || k == ' ' || k == 27 || k == 'o' || k == 'O') break;
    }
}

static int np_prompt_name(char *out, size_t out_size) {
    int len = 0;
    out[0] = 0;
    vga_set_color(COLOR_BLACK, COLOR_LGRAY);
    for (int c = NP_WINDOW_X + 2; c < NP_WINDOW_X + NP_WINDOW_W - 2; c++) vga_puts_at(c, NP_STATUS_ROW, " ");
    vga_puts_at(NP_WINDOW_X + 4, NP_STATUS_ROW, "New file name: ");
    for (;;) {
        char k = keyboard_getchar();
        if (k == '\n' || k == '\r') { out[len] = 0; return len > 0; }
        if (k == 27) { out[0] = 0; return 0; }
        if ((k == '\b' || k == 8) && len > 0) { len--; out[len] = 0; }
        else if (k >= 32 && k <= 126 && len + 1 < (int)out_size) { out[len++] = k; out[len] = 0; }
        for (int c = NP_WINDOW_X + 20; c < NP_WINDOW_X + NP_WINDOW_W - 2; c++) vga_puts_at(c, NP_STATUS_ROW, " ");
        vga_puts_at(NP_WINDOW_X + 20, NP_STATUS_ROW, out);
    }
}

static void np_create_new_file(void) {
    if (np_readonly) {
        np_message = "The CD is read-only: switch to home first";
        return;
    }
    char name[64];
    if (!np_prompt_name(name, sizeof(name))) return;

    char path[FS_MAX_NAME_LEN];
    /* Copy the directory part of np_path (everything up to and
       including the last '/'). */
    size_t prefix_length = 0;
    for (size_t index = strlen(np_path); index > 0; index--) {
        if (np_path[index - 1] == '/') {
            prefix_length = index;
            break;
        }
    }

    if (prefix_length + strlen(name) + 1 > sizeof(path)) {
        np_message = "Name too long for this folder";
        return;
    }
    memcpy(path, np_path, prefix_length);
    strcpy(path + prefix_length, name);

    if (!fs_check()) {
        np_message = "Create failed: AngelFS is not available on C: HDD";
        return;
    }
    if (fs_exists(path)) {
        np_message = "That name already exists";
        return;
    }
    if (!fs_create_file(path, "")) {
        np_message = "Create failed: disk full or invalid name";
        return;
    }

    np_set_path(path);
    np_reset();
    np_load();
    np_message = "New file created";
}

/* Runs a dropdown until the user picks an entry or closes it. */
static void np_drop_activate(int which, int index) {
    if (which == 1) {
        np_about();
        return;
    }
    if (index == 0) {
        np_create_new_file();
        return;
    }
    np_leave = 1;
}

static void np_dropdown(int which) {
    int selected = 0;
    np_bar_active = 1;
    np_bar_focus = which;

    for (;;) {
        np_draw_dropdown(which, selected);

        char key = keyboard_getchar();
        if (key == '\033') {
            np_bar_active = 0;
            return;
        }

        if (key == KEY_LEFT || key == KEY_RIGHT || key == '\t') {
            which ^= 1;
            np_bar_focus = which;
            selected = 0;
            continue;
        }
        if (key == KEY_UP) {
            if (selected > 0) selected--;
            continue;
        }
        if (key == KEY_DOWN) {
            if (selected + 1 < np_drop_count(which)) selected++;
            continue;
        }

        int activate = 0;
        if (key >= '1' && key <= '0' + np_drop_count(which)) {
            selected = key - '1';
            activate = 1;
        } else if (key == '\n' || key == '\r' || key == ' ') {
            activate = 1;
        }

        if (activate) {
            np_bar_active = 0;
            np_drop_activate(which, selected);
            return;
        }
    }
}

static void np_draw(void) {
    vga_set_color(COLOR_BLACK, COLOR_WHITE);
    vga_clear();

    char title[48];
    int title_length = np_append(title, 0, " Notepad - ");
    title_length = np_append(title, title_length, np_path);
    if (np_readonly) title_length = np_append(title, title_length, " (read-only)");
    if (np_modified) title_length = np_append(title, title_length, " *");
    title_length = np_append(title, title_length, " ");
    title[title_length] = 0;
    ui_draw_window(NP_WINDOW_X, NP_WINDOW_Y, NP_WINDOW_W, NP_WINDOW_H, title);

    if (render_active()) {
        int cw = render_cell_width();
        int ch = render_cell_height();
        int x0 = (NP_WINDOW_X + 1) * cw;
        int y0 = (NP_WINDOW_Y + 1) * ch;
        int wpx = (NP_WINDOW_W - 2) * cw;
        int hpx = (NP_WINDOW_H - 2) * ch;
        fb_fill_rect(x0, y0, wpx, hpx, 0xFFFFFF);
        int tx = NP_TEXT_LEFT * cw;
        int ty = NP_TEXT_TOP * ch;
        fb_fill_rect(x0, ty, wpx, NP_TEXT_ROWS * ch, 0xFCFCFC);
        for (int visible = 0; visible < NP_TEXT_ROWS; visible++) {
            int line = np_scroll + visible;
            if (line >= np_line_count) continue;
            char row[NP_LINE_COLS + 1];
            int length = np_length(line);
            if (length > NP_LINE_COLS) length = NP_LINE_COLS;
            memcpy(row, np_lines[line], (size_t)length);
            row[length] = 0;
            fb_draw_text(tx, ty + visible * ch + 4, row, 0x1F2326, 0, 0);
        }
        int cursor_row = np_cursor_line - np_scroll;
        if (cursor_row >= 0 && cursor_row < NP_TEXT_ROWS) {
            int cx = tx + np_cursor_col * cw;
            int cy = ty + cursor_row * ch;
            fb_fill_rect(cx, cy + 2, cw, ch - 4, 0x2D6CDF);
            char cell[2]; int len = np_length(np_cursor_line);
            cell[0] = (np_cursor_col < len) ? np_lines[np_cursor_line][np_cursor_col] : ' ';
            cell[1] = 0;
            fb_draw_text(cx, cy + 4, cell, 0xFFFFFF, 0, 0);
        }
        char status[96]; int p = 0;
        p = np_append(status, p, "Line "); p = np_append_number(status, p, np_cursor_line + 1);
        p = np_append(status, p, "/"); p = np_append_number(status, p, np_line_count);
        p = np_append(status, p, "  Col "); p = np_append_number(status, p, np_cursor_col + 1);
        p = np_append(status, p, "  "); p = np_append(status, p, np_path);
        if (np_saved_flash) p = np_append(status, p, "  [saved]");
        else if (np_modified) p = np_append(status, p, "  [modified]");
        status[p] = 0;
        fb_fill_rect(x0, NP_STATUS_ROW * ch, wpx, ch, 0xEEF1F4);
        fb_draw_text((NP_WINDOW_X + 2) * cw, NP_STATUS_ROW * ch + 4, status, 0x4A5158, 0, 0);
        const char *hint = np_message ? np_message : (np_bar_active ? "LEFT/RIGHT: menu/help   ENTER: open   ESC: back" : (np_readonly ? "Read-only   Arrows: move   ESC: exit" : "Ctrl+S: save   Arrows: move   TAB: menu   ESC: exit"));
        fb_fill_rect(x0, (NP_STATUS_ROW + 1) * ch, wpx, 2 * ch, 0xF7F8FA);
        fb_draw_text((NP_WINDOW_X + 2) * cw, (NP_STATUS_ROW + 1) * ch + 4, hint, np_message ? 0xC0392B : 0x6A727A, 0, 0);
        vga_set_transparent_bg(1);
        vga_set_color(COLOR_BLACK, COLOR_WHITE);
        for (int r = NP_WINDOW_Y + 1; r < NP_WINDOW_Y + NP_WINDOW_H - 1; r++)
            np_fill_row(r, NP_WINDOW_X + 1, NP_WINDOW_X + NP_WINDOW_W - 2);
        vga_set_transparent_bg(0);
        np_draw_bar();
        return;
    }

    char row[NP_LINE_COLS + 1];
    for (int visible = 0; visible < NP_TEXT_ROWS; visible++) {
        int line = np_scroll + visible;
        if (line < np_line_count) {
            int length = np_length(line);
            if (length > NP_LINE_COLS) length = NP_LINE_COLS;
            memcpy(row, np_lines[line], (size_t)length);
            row[length] = 0;
        } else row[0] = 0;
        np_pad_row(row);
        vga_set_color(COLOR_BLACK, COLOR_WHITE);
        vga_puts_at(NP_TEXT_LEFT, NP_TEXT_TOP + visible, row);
    }
    int cursor_row = np_cursor_line - np_scroll;
    if (cursor_row >= 0 && cursor_row < NP_TEXT_ROWS && np_cursor_col >= 0 && np_cursor_col < NP_LINE_COLS) {
        char cell[2]; int length = np_length(np_cursor_line);
        cell[0] = np_cursor_col < length ? np_lines[np_cursor_line][np_cursor_col] : ' '; cell[1] = 0;
        vga_set_color(COLOR_WHITE, COLOR_BLACK);
        vga_puts_at(NP_TEXT_LEFT + np_cursor_col, NP_TEXT_TOP + cursor_row, cell);
    }
    char status[NP_LINE_COLS + 1]; int position = 0;
    position = np_append(status, position, " Line ");
    position = np_append_number(status, position, np_cursor_line + 1);
    position = np_append(status, position, "/");
    position = np_append_number(status, position, np_line_count);
    position = np_append(status, position, "  Col ");
    position = np_append_number(status, position, np_cursor_col + 1);
    status[position] = 0; np_pad_row(status);
    vga_set_color(COLOR_BLACK, COLOR_LGRAY);
    vga_puts_at(NP_TEXT_LEFT, NP_STATUS_ROW, status);
    char row_buffer[NP_LINE_COLS + 1]; int hint_length;
    if (np_message) { hint_length = np_append(row_buffer, 0, np_message); vga_set_color(COLOR_WHITE, COLOR_LRED); }
    else { hint_length = np_append(row_buffer, 0, "Ctrl+S: save   ESC: exit"); vga_set_color(COLOR_BLACK, COLOR_WHITE); }
    row_buffer[hint_length] = 0; np_pad_row(row_buffer);
    vga_puts_at(NP_TEXT_LEFT, NP_HINT_ROW, row_buffer);
    np_draw_bar();
}

static int np_confirm_exit(void) {
    char prompt[NP_LINE_COLS + 1];
    int position = np_append(prompt, 0, "Unsaved changes - S: save   D: discard   ESC: cancel");
    prompt[position] = 0;
    np_pad_row(prompt);
    vga_set_color(COLOR_WHITE, COLOR_LRED);
    vga_puts_at(NP_TEXT_LEFT, NP_HINT_ROW, prompt);

    for (;;) {
        char key = keyboard_getchar();
        if (key == 's' || key == 'S') {
            return np_save() ? 1 : 0;
        }
        if (key == 'd' || key == 'D') return 1;
        if (key == '\033') return 0;
    }
}

static void np_start(void) {
    np_reset();
    np_leave = 0;
    np_message = (const char *)0;
    np_load();
    np_modified = 0;
    np_saved_flash = 0;

    for (;;) {
        if (np_leave) return;
        np_ensure_visible();
        np_draw();

        char key = keyboard_getchar();
        np_message = (const char *)0;

        /* ── menu bar focus: TAB moved us here ── */
        if (np_bar_active) {
            if (key == '\033' || key == '\t') {
                np_bar_active = 0;
                continue;
            }
            if (key == KEY_LEFT || key == KEY_RIGHT) {
                np_bar_focus ^= 1;
                continue;
            }
            if (key == '\n' || key == '\r' || key == ' ' || key == KEY_DOWN) {
                np_dropdown(np_bar_focus);
                if (np_leave) return;
                continue;
            }
            if (key == 'm' || key == 'M') {
                np_dropdown(0);
            } else if (key == 'h' || key == 'H') {
                np_dropdown(1);
            }
            if (np_leave) return;
            continue;
        }

        /* TAB steps onto the menu bar, starting at "menu". */
        if (key == '\t') {
            np_bar_active = 1;
            np_bar_focus = 0;
            continue;
        }

        if (key == '\033') {
            if (np_modified) {
                np_ensure_visible();
                if (np_confirm_exit()) return;
                continue;
            }
            return;
        }

        if (key == KEY_SAVE) {
            if (np_readonly) {
                np_message = "Read-only document: saving is disabled";
                continue;
            }
            if (np_save()) {
                np_modified = 0;
                np_saved_flash = 1;
            } else {
                np_saved_flash = 0;
            }
            continue;
        }

        np_saved_flash = 0;

        if (key == KEY_UP) {
            if (np_cursor_line > 0) {
                np_cursor_line--;
                int length = np_length(np_cursor_line);
                if (np_cursor_col > length) np_cursor_col = length;
            }
        } else if (key == KEY_DOWN) {
            if (np_cursor_line + 1 < np_line_count) {
                np_cursor_line++;
                int length = np_length(np_cursor_line);
                if (np_cursor_col > length) np_cursor_col = length;
            }
        } else if (key == KEY_LEFT) {
            if (np_cursor_col > 0) {
                np_cursor_col--;
            } else if (np_cursor_line > 0) {
                np_cursor_line--;
                np_cursor_col = np_length(np_cursor_line);
            }
        } else if (key == KEY_RIGHT) {
            int length = np_length(np_cursor_line);
            if (np_cursor_col < length) {
                np_cursor_col++;
            } else if (np_cursor_line + 1 < np_line_count) {
                np_cursor_line++;
                np_cursor_col = 0;
            }
        } else if (key == KEY_HOME) {
            np_cursor_col = 0;
        } else if (key == KEY_END) {
            np_cursor_col = np_length(np_cursor_line);
        } else if (np_readonly) {
            /* Arrows and HOME/END work above; every editing key is ignored. */
        } else if (key == KEY_DELETE) {
            np_delete();
        } else if (key == '\b') {
            np_backspace();
        } else if (key == '\n') {
            np_newline();
        } else if ((unsigned char)key >= 0x20 && (unsigned char)key != 0x7f) {
            np_insert(key);
        }
    }
}

static void np_set_path(const char *path) {
    const char *source = (path && path[0]) ? path : NP_DEFAULT_PATH;
    strncpy(np_path, source, FS_MAX_NAME_LEN - 1);
    np_path[FS_MAX_NAME_LEN - 1] = 0;
}

extern "C" void notepad_run(void) {
    np_set_path(NP_DEFAULT_PATH);
    np_start();
}

extern "C" void notepad_run_file(const char *path) {
    np_set_path(path);
    np_start();
}

extern "C" void notepad_view_buffer(const char *label, const char *data,
                                    size_t size) {
    np_set_path(label);
    np_readonly = 1;
    np_buffer = data;
    np_buffer_size = size;
    np_start();
    np_buffer = (const char *)0;
    np_buffer_size = 0;
    np_readonly = 0;
}