#include "files.hpp"
#include "notepad.hpp"
#include "window.hpp"
#include "../UI/includes/render.hpp"
#include "../drivers/vga.h"
#include "../drivers/keyboard.h"
#include "../fs/inode.h"
#include "../fs/iso9660.h"
#include "../fs/fileassoc.h"
#include "../utils/string.h"

/* ── geometry ────────────────────────────────────────── */
#define FM_WINDOW_X     1
#define FM_WINDOW_Y     1
#define FM_WINDOW_W    78
#define FM_WINDOW_H    23

#define FM_NAME_X       4
#define FM_TYPE_X      46
#define FM_SIZE_X      60

#define FM_LIST_TOP     5
#define FM_LIST_ROWS   14

#define FM_BAR_ROW     2
#define FM_BAR_MENU_X   (FM_WINDOW_X + 2)
#define FM_BAR_HELP_X   (FM_WINDOW_X + 10)
#define FM_DROP_TOP     (FM_BAR_ROW + 1)
#define FM_STATUS_ROW  20
#define FM_PROMPT_ROW  21

#define FM_MAX_ENTRIES 16
#define FM_NAME_LIMIT  12

/* ── state ───────────────────────────────────────────── */
static char fm_dir[FS_MAX_PATH_LEN];
static fs_entry_view_t fm_entries[FM_MAX_ENTRIES];
static int fm_count = 0;
static int fm_selected = 0;
static int fm_scroll = 0;
static const char *fm_message = (const char *)0;
/* 0 = the AngelFS hard disk ("home"), 1 = the boot CD ("CD", read-only). */
static int fm_on_cd = 0;
/* Set by the popup menu's "back to desktop" entry. */
static int fm_leave = 0;
/* Staging buffer for viewing a file that lives on the CD. */
static char fm_view_buffer[8192];
/* Ribbon-style bottom menu bar state: 0 = normal list, 1 = menu tab focused,
   2 = help tab focused, 3 = dropdown open. */
static int fm_bar_active = 0;
/* Which tab has focus when the bar is active: 0 = menu, 1 = help. */
static int fm_bar_focus = 0;

/* Volume label shown in the title and on the menu bar. */
static const char *fm_volume_label(void) {
    return fm_on_cd ? "CD" : "home";
}

/* ── helpers ─────────────────────────────────────────── */
static int fm_append(char *out, int position, const char *text) {
    while (*text) out[position++] = *text++;
    return position;
}

static int fm_append_number(char *out, int position, uint32_t value) {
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

/* Copies the parent of a full path into `parent`. "/" is its own parent. */
static int fm_parent_of(const char *path, char *parent, size_t parent_size) {
    size_t length = strlen(path);
    size_t cut = length;
    while (cut > 0 && path[cut - 1] != '/') cut--;
    if (cut == 0) cut = 1;

    size_t parent_length = cut - 1;
    if (parent_length == 0) parent_length = 1;
    if (parent_length + 1 > parent_size) return 0;

    memcpy(parent, path, parent_length);
    parent[parent_length] = 0;
    return 1;
}

/* Strips the current directory prefix so only the entry name is shown. */
static const char *fm_display_name(const char *full_path) {
    size_t base = strlen(fm_dir);
    if (base == 1 && fm_dir[0] == '/') {
        return full_path[0] == '/' ? full_path + 1 : full_path;
    }
    if (strncmp(full_path, fm_dir, base) == 0 && full_path[base] == '/') {
        return full_path + base + 1;
    }
    return full_path;
}

static int fm_comes_before(const fs_entry_view_t *left, const fs_entry_view_t *right) {
    if (left->is_directory != right->is_directory) return left->is_directory;
    return strcmp(left->name, right->name) < 0;
}

static void fm_refresh(void) {
    fs_entry_view_t collected[FM_MAX_ENTRIES];
    int total = 0;

    if (fm_on_cd) {
        if (iso9660_available()) {
            total = iso9660_list_entries("/", collected, FM_MAX_ENTRIES);
        }
    } else if (fs_check()) {
        int entries = fs_entry_count();
        for (int index = 0; index < entries && total < FM_MAX_ENTRIES; index++) {
            if (!fs_entry_at(index, &collected[total])) continue;
            total++;
        }
    }

    fm_count = 0;
    for (int index = 0; index < total; index++) {
        char parent[FS_MAX_PATH_LEN];
        if (!fm_parent_of(collected[index].name, parent, sizeof(parent))) continue;
        if (strcmp(parent, fm_dir) != 0) continue;
        /* Skip the folder we are already in (shows up as "/"). */
        if (strcmp(collected[index].name, fm_dir) == 0) continue;

        fm_entries[fm_count++] = collected[index];
    }

    for (int index = 1; index < fm_count; index++) {
        fs_entry_view_t key = fm_entries[index];
        int position = index - 1;
        while (position >= 0 && fm_comes_before(&key, &fm_entries[position])) {
            fm_entries[position + 1] = fm_entries[position];
            position--;
        }
        fm_entries[position + 1] = key;
    }

    if (fm_selected >= fm_count) fm_selected = fm_count - 1;
    if (fm_selected < 0) fm_selected = 0;
    if (fm_selected < fm_scroll) fm_scroll = fm_selected;
    if (fm_selected >= fm_scroll + FM_LIST_ROWS) fm_scroll = fm_selected - FM_LIST_ROWS + 1;
    if (fm_scroll < 0) fm_scroll = 0;
}

static int fm_build_path(const char *name, char *path, size_t path_size) {
    size_t dir_length = strlen(fm_dir);
    size_t name_length = strlen(name);
    int needs_separator = !(dir_length == 1 && fm_dir[0] == '/');
    size_t total = dir_length + (needs_separator ? 1u : 0u) + name_length;

    if (total + 1 > path_size) return 0;

    memcpy(path, fm_dir, dir_length);
    size_t position = dir_length;
    if (needs_separator) path[position++] = '/';
    memcpy(path + position, name, name_length);
    position += name_length;
    path[position] = 0;
    return 1;
}

/* ── drawing ─────────────────────────────────────────── */
static void fm_draw_bar(void);

static void fm_fill_row(int row, int from_x, int to_x) {
    char spaces[FM_WINDOW_W + 1];
    int width = to_x - from_x + 1;
    if (width < 0) width = 0;
    if (width > FM_WINDOW_W) width = FM_WINDOW_W;
    for (int index = 0; index < width; index++) spaces[index] = ' ';
    spaces[width] = 0;
    vga_puts_at(from_x, row, spaces);
}

static void fm_draw_sidebar(int cw, int ch) {
    int x = (FM_WINDOW_X + 1) * cw;
    int y = (FM_WINDOW_Y + 3) * ch;
    int w = 14 * cw;
    int h = 16 * ch;
    fb_fill_rect(x, y, w, h, 0xF2F4F6);
    fb_fill_rect(x + w - 2, y, 2, h, 0xD0D6DC);
    fb_draw_text(x + 8, y + 8, "Places", 0x5A6168, 0, 0);
    const char *items[5] = {"Home", "Registry", "Config", "User", "CD-ROM"};
    for (int i = 0; i < 5; i++) {
        int iy = y + (2 + i) * ch;
        int sel = (i == 4) ? fm_on_cd : (!fm_on_cd && ((i==0 && strcmp(fm_dir,"/")==0) || (i==1 && strncmp(fm_dir,"/REGISTRY",9)==0) || (i==2 && strncmp(fm_dir,"/CONFIG",7)==0) || (i==3 && strncmp(fm_dir,"/USER",5)==0)));
        if (sel) fb_fill_rect(x + 4, iy, w - 10, ch, 0xD7EBF7);
        fb_draw_text(x + 14, iy + 4, items[i], sel ? 0x1D6EA5 : 0x2E3438, 0, 0);
    }
}

static void fm_draw(void) {
    vga_set_color(COLOR_BLACK, COLOR_WHITE);
    vga_clear();

    char title[48];
    int length = fm_append(title, 0, " File Manager - ");
    length = fm_append(title, length, fm_volume_label());
    length = fm_append(title, length, " - ");
    length = fm_append(title, length, fm_dir);
    length = fm_append(title, length, " ");
    title[length] = 0;
    ui_draw_window(FM_WINDOW_X, FM_WINDOW_Y, FM_WINDOW_W, FM_WINDOW_H, title);

    if (render_active()) {
        int cw = render_cell_width();
        int ch = render_cell_height();
        /* main content background */
        fb_fill_rect((FM_WINDOW_X + 1) * cw, (FM_WINDOW_Y + 1) * ch,
                     (FM_WINDOW_W - 2) * cw, (FM_WINDOW_H - 2) * ch, 0xFFFFFF);
        fm_draw_sidebar(cw, ch);

        int lx = (FM_WINDOW_X + 16) * cw;
        int ly = (FM_WINDOW_Y + 3) * ch;
        int lw = (FM_WINDOW_W - 18) * cw;
        /* header */
        fb_fill_rect(lx, ly, lw, ch, 0xEEF1F4);
        fb_draw_text(lx + 8, ly + 4, "Name", 0x4A5158, 0, 0);
        fb_draw_text((FM_WINDOW_X + 52) * cw, ly + 4, "Type", 0x4A5158, 0, 0);
        fb_draw_text((FM_WINDOW_X + 64) * cw, ly + 4, "Size", 0x4A5158, 0, 0);
        fb_fill_rect(lx, ly + ch - 1, lw, 1, 0xD0D6DC);

        if (fm_count == 0) {
            fb_draw_text(lx + 8, ly + ch + 8, "(this folder is empty)", 0x7A828A, 0, 0);
        }

        for (int visible = 0; visible < FM_LIST_ROWS; visible++) {
            int index = fm_scroll + visible;
            if (index >= fm_count) break;
            int row = FM_LIST_TOP + visible;
            int ry = row * ch;
            int is_selected = index == fm_selected;
            if (is_selected) fb_fill_rect(lx, ry, lw, ch, 0x3DAEE9);
            uint32_t fg = is_selected ? 0xFFFFFF : 0x2E3438;
            uint32_t dim = is_selected ? 0xD7EBF7 : 0x6A727A;
            fb_draw_text(lx + 8, ry + 4, fm_display_name(fm_entries[index].name), fg, 0, 0);
            fb_draw_text((FM_WINDOW_X + 52) * cw, ry + 4, fm_entries[index].is_directory ? "Folder" : "File", dim, 0, 0);
            if (!fm_entries[index].is_directory) {
                char size[16];
                int pos = fm_append_number(size, 0, fm_entries[index].size);
                pos = fm_append(size, pos, " B");
                size[pos] = 0;
                fb_draw_text((FM_WINDOW_X + 64) * cw, ry + 4, size, dim, 0, 0);
            }
        }

        /* status bar */
        uint32_t total_blocks = 0, free_blocks = 0;
        char status[96];
        int pos = fm_append(status, 0, "Items: ");
        pos = fm_append_number(status, pos, (uint32_t)fm_count);
        pos = fm_append(status, pos, "    Location: ");
        pos = fm_append(status, pos, fm_dir);
        if (fm_on_cd) pos = fm_append(status, pos, "  (read-only)");
        else if (fs_get_space(&total_blocks, &free_blocks)) {
            pos = fm_append(status, pos, "    Free: ");
            pos = fm_append_number(status, pos, free_blocks);
            pos = fm_append(status, pos, "/");
            pos = fm_append_number(status, pos, total_blocks);
        }
        status[pos] = 0;
        fb_fill_rect((FM_WINDOW_X + 1) * cw, FM_STATUS_ROW * ch, (FM_WINDOW_W - 2) * cw, 2 * ch, 0xEEF1F4);
        fb_draw_text((FM_WINDOW_X + 2) * cw, FM_STATUS_ROW * ch + 4, status, 0x5A6168, 0, 0);
        const char *hint = fm_message ? fm_message : (fm_bar_active ? "ENTER: open menu   ESC: back" : "ENTER: open  N: new file  K: new folder  D: delete  BS: up  TAB: menu  ESC: exit");
        fb_draw_text((FM_WINDOW_X + 2) * cw, FM_PROMPT_ROW * ch + 4, hint, fm_message ? 0xC0392B : 0x7A828A, 0, 0);

        /* make vga cells transparent for the whole window interior */
        vga_set_transparent_bg(1);
        vga_set_color(COLOR_BLACK, COLOR_WHITE);
        for (int r = FM_WINDOW_Y + 1; r < FM_WINDOW_Y + FM_WINDOW_H - 1; r++)
            fm_fill_row(r, FM_WINDOW_X + 1, FM_WINDOW_X + FM_WINDOW_W - 2);
        vga_set_transparent_bg(0);

        fm_draw_bar();
        return;
    }

    /* text mode fallback */
    vga_set_color(COLOR_BLACK, COLOR_WHITE);
    vga_puts_at(FM_NAME_X, FM_WINDOW_Y + 3, "Name");
    vga_puts_at(FM_TYPE_X, FM_WINDOW_Y + 3, "Type");
    vga_puts_at(FM_SIZE_X, FM_WINDOW_Y + 3, "Size");
    for (int column = FM_WINDOW_X + 2; column < FM_WINDOW_X + FM_WINDOW_W - 2; column++) {
        vga_puts_at(column, FM_WINDOW_Y + 4, "-");
    }
    if (fm_count == 0) { vga_set_color(COLOR_DGRAY, COLOR_WHITE); vga_puts_at(FM_NAME_X, FM_LIST_TOP, "(this folder is empty)"); }
    for (int visible = 0; visible < FM_LIST_ROWS; visible++) {
        int index = fm_scroll + visible;
        if (index >= fm_count) break;
        int row = FM_LIST_TOP + visible;
        int is_selected = index == fm_selected;
        if (is_selected) { vga_set_color(COLOR_WHITE, COLOR_BLUE); fm_fill_row(row, FM_WINDOW_X + 2, FM_WINDOW_X + FM_WINDOW_W - 3); }
        else vga_set_color(COLOR_BLACK, COLOR_WHITE);
        vga_puts_at(FM_NAME_X, row, fm_display_name(fm_entries[index].name));
        vga_puts_at(FM_TYPE_X, row, fm_entries[index].is_directory ? "<DIR>" : "file");
        if (!fm_entries[index].is_directory) {
            char size[8];
            int p2 = fm_append_number(size, 0, fm_entries[index].size);
            p2 = fm_append(size, p2, " B"); size[p2] = 0;
            vga_puts_at(FM_SIZE_X, row, size);
        }
    }
    vga_set_color(COLOR_BLACK, COLOR_LGRAY);
    fm_fill_row(FM_STATUS_ROW, FM_WINDOW_X + 2, FM_WINDOW_X + FM_WINDOW_W - 3);
    vga_puts_at(FM_NAME_X - 1, FM_STATUS_ROW, fm_dir);
    fm_fill_row(FM_PROMPT_ROW, FM_WINDOW_X + 2, FM_WINDOW_X + FM_WINDOW_W - 3);
    vga_puts_at(FM_NAME_X - 1, FM_PROMPT_ROW, "ENTER open  N/K new  D delete  BS up  TAB menu  ESC exit");
    fm_draw_bar();
}


#define FM_MENU_ITEMS 2
#define FM_HELP_ITEMS 1

static int fm_drop_count(int which) {
    return which == 0 ? FM_MENU_ITEMS : FM_HELP_ITEMS;
}

static const char *fm_drop_item(int which, int index) {
    if (which == 0) {
        if (index == 0) {
            return fm_on_cd ? " Mount and switch to HDD " : " Mount and switch to CD-ROM ";
        }
        return " Back to desktop ";
    }
    return " About File Manager ";
}

/* state: 2 = button is open, 1 = button is armed, 0 = plain text */
static void fm_draw_button(int x, const char *text, int state) {
    if (state == 2) {
        vga_set_color(COLOR_BLACK, COLOR_YELLOW);
    } else if (state == 1) {
        vga_set_color(COLOR_BLACK, COLOR_LGRAY);
    } else {
        vga_set_color(COLOR_BLACK, COLOR_WHITE);
    }
    vga_puts_at(x, FM_BAR_ROW, text);
}

static void fm_draw_bar(void) {
    if (render_active()) {
        int cw = render_cell_width();
        int ch = render_cell_height();
        fb_fill_rect((FM_WINDOW_X + 1) * cw, FM_BAR_ROW * ch,
                     (FM_WINDOW_W - 2) * cw, ch, 0xE6EAEE);
        int tx = FM_BAR_MENU_X * cw;
        uint32_t bg = (fm_bar_active && fm_bar_focus==0) ? 0x3DAEE9 : 0xD0D6DC;
        uint32_t fg = (fm_bar_active && fm_bar_focus==0) ? 0xFFFFFF : 0x1F2326;
        fb_fill_rect(tx, FM_BAR_ROW * ch, 7 * cw, ch, bg);
        fb_draw_text(tx + 4, FM_BAR_ROW * ch + 4, "  File  ", fg, 0, 0);
        int hx = FM_BAR_HELP_X * cw;
        uint32_t bg2 = (fm_bar_active && fm_bar_focus==1) ? 0x3DAEE9 : 0xD0D6DC;
        uint32_t fg2 = (fm_bar_active && fm_bar_focus==1) ? 0xFFFFFF : 0x1F2326;
        fb_fill_rect(hx, FM_BAR_ROW * ch, 7 * cw, ch, bg2);
        fb_draw_text(hx + 4, FM_BAR_ROW * ch + 4, "  Help  ", fg2, 0, 0);
        fb_draw_text((FM_WINDOW_X + 20) * cw, FM_BAR_ROW * ch + 4,
                     "Up  Home  New  Delete  Refresh", 0x5A6168, 0, 0);
        fb_draw_text((FM_WINDOW_X + FM_WINDOW_W - 10) * cw, FM_BAR_ROW * ch + 4,
                     fm_volume_label(), 0x1D6EA5, 0, 0);
        vga_set_transparent_bg(1);
        vga_set_color(COLOR_BLACK, COLOR_WHITE);
        fm_fill_row(FM_BAR_ROW, FM_WINDOW_X + 1, FM_WINDOW_X + FM_WINDOW_W - 2);
        vga_set_transparent_bg(0);
        return;
    }
    vga_set_color(COLOR_BLACK, COLOR_LGRAY);
    fm_fill_row(FM_BAR_ROW, FM_WINDOW_X + 1, FM_WINDOW_X + FM_WINDOW_W - 2);
    fm_draw_button(FM_BAR_MENU_X, " File ", (fm_bar_active && fm_bar_focus==0) ? 2 : 1);
    fm_draw_button(FM_BAR_HELP_X, " Help ", (fm_bar_active && fm_bar_focus==1) ? 2 : 1);
    char vlabel[12];
    int length = fm_append(vlabel, 0, "[ ");
    length = fm_append(vlabel, length, fm_volume_label());
    length = fm_append(vlabel, length, " ]");
    vlabel[length] = 0;
    vga_set_color(COLOR_BLACK, COLOR_CYAN);
    vga_puts_at(FM_WINDOW_X + FM_WINDOW_W - 3 - length + 1, FM_BAR_ROW, vlabel);
}

/* ── dropdown menus ────────────────────────────────────── */
static void fm_drop_box(int which, int *out_x, int *out_y, int *out_w,
                        int *out_h) {
    *out_h = fm_drop_count(which) + 3;
    *out_y = FM_DROP_TOP;
    *out_x = (which == 0) ? FM_BAR_MENU_X : FM_BAR_HELP_X;
    *out_w = (which == 0) ? 46 : 32;
}

static void fm_draw_dropdown(int which, int selected) {
    int x, y, w, h;
    fm_drop_box(which, &x, &y, &w, &h);
    if (render_active()) {
        int cw = render_cell_width();
        int ch = render_cell_height();
        fb_fill_rect((x + 1) * cw, (y + 1) * ch, w * cw, h * ch, 0x14181D);
        fb_fill_rect(x * cw, y * ch, w * cw, h * ch, 0x2A2E32);
        fb_draw_rect(x * cw, y * ch, w * cw, h * ch, 0x5A626A);
        for (int index = 0; index < fm_drop_count(which); index++) {
            int row = y + 1 + index;
            uint32_t bg = (index == selected) ? 0x3DAEE9 : 0x2A2E32;
            uint32_t fg = (index == selected) ? 0xFFFFFF : 0xE6E8EA;
            fb_fill_rect((x + 1) * cw, row * ch, (w - 2) * cw, ch, bg);
            fb_draw_text((x + 2) * cw + 2, row * ch + 4, fm_drop_item(which, index), fg, 0, 0);
        }
        vga_set_transparent_bg(1);
        vga_set_color(COLOR_WHITE, COLOR_BLACK);
        for (int row = y; row < y + h; row++) fm_fill_row(row, x, x + w - 1);
        vga_set_transparent_bg(0);
        return;
    }
    int right = x + w - 1;
    int bottom = y + h - 1;
    vga_set_color(COLOR_DGRAY, COLOR_DGRAY);
    for (int row = y + 1; row <= bottom + 1; row++) fm_fill_row(row, x + 1, right + 1);
    vga_set_color(COLOR_BLACK, COLOR_YELLOW);
    fm_fill_row(y, x, right);
    fm_fill_row(bottom, x, right);
    for (int row = y + 1; row < bottom; row++) { fm_fill_row(row, x, x); fm_fill_row(row, right, right); }
    vga_set_color(COLOR_BLACK, COLOR_WHITE);
    for (int row = y + 1; row < bottom; row++) fm_fill_row(row, x + 1, right - 1);
    for (int index = 0; index < fm_drop_count(which); index++) {
        int row = y + 1 + index;
        if (index == selected) { vga_set_color(COLOR_WHITE, COLOR_LBLUE); fm_fill_row(row, x + 1, right - 1); }
        else vga_set_color(COLOR_BLACK, COLOR_WHITE);
        vga_puts_at(x + 3, row, fm_drop_item(which, index));
    }
    vga_set_color(COLOR_BLACK, COLOR_WHITE);
}

/* ── about dialog ─────────────────────────────────────── */
static void fm_about(void) {
    if (render_active()) {
        int cw=render_cell_width(), ch=render_cell_height();
        fb_fill_rect(0,0,render_screen_width(),render_screen_height(),0x1E1E1E);
        int x=14*cw, y=6*ch, w=52*cw, h=13*ch;
        fb_fill_rect(x+4,y+4,w,h,0x101418);
        fb_fill_rect(x,y,w,h,0xF4F6F8);
        fb_draw_rect(x,y,w,h,0x9AA3AD);
        fb_fill_rect(x,y,w,28,0x2D6CDF);
        fb_draw_text(x+10,y+6,"About File Manager",0xFFFFFF,0,0);
        fb_draw_text(x+20,y+50,"AngelOS File Manager  Version: 0.05",0x1F2326,0,0);
        fb_draw_text(x+20,y+74,"Browse /bin, /config, /registry and /user.",0x4A5158,0,0);
        fb_draw_text(x+20,y+98,"ENTER open  N/K new  D delete  TAB menu",0x4A5158,0,0);
        fb_fill_rect(x+w-90,y+h-34,70,24,0x2D6CDF);
        fb_draw_text(x+w-72,y+h-28,"OK",0xFFFFFF,0,0);
        fb_draw_text(x+20,y+h-28,"Press ENTER or ESC to close",0x6A727A,0,0);
        vga_set_transparent_bg(1); vga_set_color(COLOR_BLACK,COLOR_WHITE);
        for(int r=0;r<25;r++) for(int c=0;c<80;c++) vga_puts_at(c,r," ");
        vga_set_transparent_bg(0);
    } else {
        vga_set_color(COLOR_BLACK, COLOR_WHITE);
        vga_clear();
        ui_draw_window(14, 6, 52, 13, " About File Manager ");
        vga_set_color(COLOR_BLACK, COLOR_WHITE);
        vga_puts_at(18, 8, "AngelOS File Manager Version 0.05");
        vga_puts_at(18, 10, "Browse /bin, /config, /registry and /user.");
        vga_puts_at(34, 17, "[ OK ]");
    }
    for (;;) {
        char key = keyboard_getchar();
        if (key == '\n' || key == '\r' || key == ' ' || key == 'o' || key == 'O' || key == 27) break;
    }
}

static void fm_switch_volume(void) {
    if (fm_on_cd) {
        if (!fs_check()) {
            fm_message = "HDD is not ready";
            return;
        }
        fm_on_cd = 0;
        fm_message = "Switched to home (HDD)";
    } else {
        if (!iso9660_available()) {
            fm_message = "CD-ROM is not ready";
            return;
        }
        fm_on_cd = 1;
        fm_message = "Switched to CD (read-only)";
    }

    strcpy(fm_dir, "/");
    fm_selected = 0;
    fm_scroll = 0;
    fm_refresh();
}

/* Runs a dropdown until the user picks an entry or closes it.  Sets fm_leave
   when the user picks "back to desktop". */
static void fm_drop_activate(int which, int index) {
    if (which == 1) {
        fm_about();
        return;
    }
    if (index == 0) {
        fm_switch_volume();
        return;
    }
    fm_leave = 1;
}

static void fm_dropdown(int which) {
    int selected = 0;
    fm_bar_active = 1;
    fm_bar_focus = which;

    for (;;) {
        fm_draw_dropdown(which, selected);

        char key = keyboard_getchar();
        if (key == '\033') {
            fm_bar_active = 0;
            return;
        }

        if (key == KEY_LEFT || key == KEY_RIGHT || key == '\t') {
            which ^= 1;
            fm_bar_focus = which;
            selected = 0;
            continue;
        }
        if (key == KEY_UP) {
            if (selected > 0) selected--;
            continue;
        }
        if (key == KEY_DOWN) {
            if (selected + 1 < fm_drop_count(which)) selected++;
            continue;
        }

        int activate = 0;
        if (key >= '1' && key <= '0' + fm_drop_count(which)) {
            selected = key - '1';
            activate = 1;
        } else if (key == '\n' || key == '\r' || key == ' ') {
            activate = 1;
        }

        if (activate) {
            fm_bar_active = 0;
            fm_drop_activate(which, selected);
            return;
        }
    }
}

/* Draws a single-line text prompt on the message row. Returns 1 on accept. */
static int fm_prompt_name(const char *label, char *out, size_t out_size) {
    char buffer[FM_NAME_LIMIT + 2];
    int length = 0;
    buffer[0] = 0;

    for (;;) {
        fm_fill_row(FM_PROMPT_ROW, FM_WINDOW_X + 2, FM_WINDOW_X + FM_WINDOW_W - 3);

        vga_set_color(COLOR_WHITE, COLOR_BLUE);
        char line[FM_WINDOW_W + 1];
        int cursor = fm_append(line, 0, label);
        cursor = fm_append(line, cursor, " ");
        cursor = fm_append(line, cursor, buffer);
        cursor = fm_append(line, cursor, "_");
        line[cursor] = 0;
        vga_puts_at(FM_NAME_X - 1, FM_PROMPT_ROW, line);

        char key = keyboard_getchar();
        if (key == '\033') return 0;
        if (key == '\n') {
            if (length == 0) return 0;
            strncpy(out, buffer, out_size - 1);
            out[out_size - 1] = 0;
            return 1;
        }
        if (key == '\b') {
            if (length > 0) buffer[--length] = 0;
        } else if ((unsigned char)key >= 0x20 && (unsigned char)key != 0x7f &&
                   key != '/' && key != '\\' && length < FM_NAME_LIMIT) {
            buffer[length++] = key;
            buffer[length] = 0;
        }
    }
}

static int fm_confirm(const char *question) {
    fm_fill_row(FM_PROMPT_ROW, FM_WINDOW_X + 2, FM_WINDOW_X + FM_WINDOW_W - 3);
    vga_set_color(COLOR_WHITE, COLOR_LRED);
    vga_puts_at(FM_NAME_X - 1, FM_PROMPT_ROW, question);

    for (;;) {
        char key = keyboard_getchar();
        if (key == 'y' || key == 'Y') return 1;
        if (key == 'n' || key == 'N' || key == '\033') return 0;
    }
}

/* ── actions ─────────────────────────────────────────── */
static void fm_open_selected(void) {
    if (fm_count == 0) return;

    const fs_entry_view_t *entry = &fm_entries[fm_selected];
    if (entry->is_directory) {
        strncpy(fm_dir, entry->name, FS_MAX_PATH_LEN - 1);
        fm_dir[FS_MAX_PATH_LEN - 1] = 0;
        fm_selected = 0;
        fm_scroll = 0;
        fm_refresh();
        return;
    }

    if (fm_on_cd) {
        /* The CD has no writable copy: show the file read-only. */
        size_t size = 0;
        if (!iso9660_read_file(entry->name, fm_view_buffer,
                               sizeof(fm_view_buffer), &size)) {
            fm_message = "Could not read that file from the CD";
            return;
        }
        notepad_view_buffer(fm_display_name(entry->name), fm_view_buffer, size);
        fm_refresh();
        return;
    }

    /* File association: ".txt" opens in the notepad, ".rgs" opens in the
       registry editor, anything else defaults to the notepad. */
    fileassoc_program_t program = 0;
    if (fileassoc_lookup(entry->name, &program)) {
        program(entry->name);
    } else {
        notepad_run_file(entry->name);
    }
    fm_refresh();
}

static void fm_go_up(void) {
    char parent[FS_MAX_PATH_LEN];
    if (!fm_parent_of(fm_dir, parent, sizeof(parent))) return;
    if (strcmp(parent, fm_dir) == 0) return;

    strncpy(fm_dir, parent, FS_MAX_PATH_LEN - 1);
    fm_dir[FS_MAX_PATH_LEN - 1] = 0;
    fm_selected = 0;
    fm_scroll = 0;
    fm_refresh();
}

static void fm_create(int as_directory) {
    if (fm_on_cd) {
        fm_message = "The CD is read-only: switch to home first";
        return;
    }

    char name[FM_NAME_LIMIT + 1];
    if (!fm_prompt_name(as_directory ? "New folder name:" : "New file name:",
                        name, sizeof(name))) {
        return;
    }

    char path[FS_MAX_PATH_LEN];
    if (!fm_build_path(name, path, sizeof(path))) {
        fm_message = "Name too long for this folder";
        return;
    }
    if (fs_exists(path)) {
        fm_message = "That name already exists";
        return;
    }

    int created = as_directory ? fs_create_dir(path) : fs_create_file(path, "");
    if (!created) {
        fm_message = "Create failed: disk full or invalid name";
        return;
    }

    fm_refresh();

    if (!as_directory) {
        /* Go straight to editing so a new file is immediately useful. */
        notepad_run_file(path);
        fm_refresh();
    } else {
        fm_message = "Folder created";
    }
}

static void fm_delete_selected(void) {
    if (fm_count == 0) return;
    if (fm_on_cd) {
        fm_message = "The CD is read-only: switch to home first";
        return;
    }

    char question[FM_WINDOW_W + 1];
    int position = fm_append(question, 0, "Delete ");
    position = fm_append(question, position, fm_display_name(fm_entries[fm_selected].name));
    position = fm_append(question, position, " ? [Y/N]");
    question[position] = 0;

    if (!fm_confirm(question)) {
        fm_message = "Delete cancelled";
        return;
    }

    if (fs_remove(fm_entries[fm_selected].name)) {
        fm_message = "Deleted";
        fm_refresh();
    } else {
        fm_message = "Delete failed: folder not empty or filesystem error";
    }
}

static void fm_show_unavailable(void) {
    vga_set_color(COLOR_BLACK, COLOR_WHITE);
    vga_clear();
    ui_draw_window(14, 6, 52, 13, " Files ");
    vga_set_color(COLOR_BLACK, COLOR_WHITE);
    vga_puts_at(17, 9, "AngelFS is not available");
    vga_puts_at(17, 10, "Format the HDD to use the file manager");
    vga_puts_at(17, 14, "Press ESC to return");

    while (keyboard_getchar() != '\033') {
    }
}

/* ── entry point ─────────────────────────────────────── */
extern "C" void files_run(void) {
    fm_on_cd = 0;
    fm_leave = 0;
    fm_bar_active = 0;
    fm_bar_focus = 0;

    if (!fs_check()) {
        /* No hard disk yet: still let the user browse the boot CD. */
        if (!iso9660_available()) {
            fm_show_unavailable();
            return;
        }
        fm_on_cd = 1;
    }

    strcpy(fm_dir, "/");
    fm_selected = 0;
    fm_scroll = 0;
    fm_message = (const char *)0;
    fm_refresh();

    for (;;) {
        fm_draw();

        char key = keyboard_getchar();
        fm_message = (const char *)0;

        /* ── menu bar focus: TAB moved us here ── */
        if (fm_bar_active) {
            if (key == '\033' || key == '\t') {
                fm_bar_active = 0;
                continue;
            }
            if (key == KEY_LEFT || key == KEY_RIGHT) {
                fm_bar_focus ^= 1;
                continue;
            }
            if (key == '\n' || key == '\r' || key == ' ' || key == KEY_DOWN) {
                fm_dropdown(fm_bar_focus);
                if (fm_leave) return;
                continue;
            }
            if (key == 'm' || key == 'M') {
                fm_dropdown(0);
            } else if (key == 'h' || key == 'H') {
                fm_dropdown(1);
            }
            if (fm_leave) return;
            continue;
        }

        if (key == '\033') return;

        /* TAB steps onto the menu bar, starting at "menu". */
        if (key == '\t') {
            fm_bar_active = 1;
            fm_bar_focus = 0;
            continue;
        }

        if (key == 'm' || key == 'M') {
            fm_dropdown(0);
            if (fm_leave) return;
            continue;
        }
        if (key == 'h' || key == 'H') {
            fm_dropdown(1);
            if (fm_leave) return;
            continue;
        }

        if (key == KEY_UP) {
            if (fm_selected > 0) {
                fm_selected--;
                fm_refresh();
            }
        } else if (key == KEY_DOWN) {
            if (fm_selected + 1 < fm_count) {
                fm_selected++;
                fm_refresh();
            }
        } else if (key == '\n') {
            fm_open_selected();
        } else if (key == 'n' || key == 'N') {
            fm_create(0);
        } else if (key == 'k' || key == 'K') {
            fm_create(1);
        } else if (key == 'd' || key == 'D') {
            fm_delete_selected();
        } else if (key == '\b' || key == KEY_LEFT) {
            fm_go_up();
        } else if (key == 'r' || key == 'R') {
            fm_refresh();
            fm_message = "List refreshed";
        }
    }
}
