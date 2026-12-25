/* Settings, as a ring 3 program.
 * Progress is logged to serial so launch and persistence issues are visible.
 */

#include "libgui.h"
#include "../fs/vfs.h"

#define SETTINGS_PATH "/SETTINGS.CFG"
#define THEME_COUNT   4
#define ITEM_COUNT    6

#define WINDOW_X     8
#define WINDOW_Y      2
#define WINDOW_W     64
#define WINDOW_H     20
#define FIRST_ROW    (WINDOW_Y + 5)
#define RIBBON_ROW   (WINDOW_Y + 1)

/* SYS_DEBUG is syscall number 6 in syscall.h */
static void dbg(const char *msg) {
    int len = 0;
    while (msg[len]) len++;
    gui_call3(6, (unsigned int)msg, (unsigned int)len, 0);
}

static const char *theme_names[THEME_COUNT] = {
    "Classic", "Amber", "Green", "Ice"
};

static const char *item_labels[ITEM_COUNT] = {
    "Theme",
    "Show clock",
    "Show help bar",
    "Save settings",
    "Restore defaults",
    "About AngelOS",
};

static int settings_theme;
static int settings_clock;
static int settings_help;
static int settings_dirty;
static char file_buffer[128];

/* -- helpers -- */
static int parse_number(const char *text) {
    int value = 0;
    int seen = 0;
    while (*text >= '0' && *text <= '9') {
        value = value * 10 + (*text - '0');
        text++;
        seen = 1;
    }
    return seen ? value : 0;
}

static int line_matches(const char *line, const char *key) {
    unsigned int length = gui_strlen(key);
    for (unsigned int index = 0; index < length; index++) {
        if (line[index] != key[index]) return 0;
    }
    return line[length] == '=';
}

static void defaults(void) {
    settings_theme = 0;
    settings_clock = 1;
    settings_help = 1;
}

static void fill_row(int x, int y, int w, int fg, int bg) {
    gui_fill(x, y, w, 1, fg, bg);
}

/* -- persistence -- */
static void load_settings(void) {
    dbg("[settings] load_settings start\n");
    defaults();

    int fd = gui_open(SETTINGS_PATH, VFS_READ);
    if (fd < 0) {
        dbg("[settings] open failed, using defaults\n");
        return;
    }

    int got = gui_read(fd, file_buffer, sizeof(file_buffer) - 1);
    gui_close(fd);
    if (got <= 0) {
        dbg("[settings] read failed or empty\n");
        file_buffer[0] = 0;
        return;
    }
    file_buffer[got] = 0;
    dbg("[settings] file read ok\n");

    int position = 0;
    while (position < got) {
        char line[32];
        int length = 0;

        while (position < got && file_buffer[position] != '\n' && length < 31) {
            line[length++] = file_buffer[position++];
        }
        while (position < got && file_buffer[position] != '\n') position++;
        if (position < got) position++;
        line[length] = 0;

        if (line_matches(line, "theme")) {
            int value = parse_number(line + 6);
            if (value >= 0 && value < THEME_COUNT) settings_theme = value;
        } else if (line_matches(line, "clock")) {
            settings_clock = parse_number(line + 6) ? 1 : 0;
        } else if (line_matches(line, "help")) {
            settings_help = parse_number(line + 5) ? 1 : 0;
        }
    }
    dbg("[settings] load_settings done\n");
}

static int append(char *out, int position, const char *text) {
    while (*text) out[position++] = *text++;
    return position;
}

static int append_number(char *out, int position, int value) {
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

static int save_settings(void) {
    dbg("[settings] save_settings start\n");
    char text[64];
    int position = 0;

    position = append(text, position, "theme=");
    position = append_number(text, position, settings_theme);
    text[position++] = '\n';
    position = append(text, position, "clock=");
    position = append_number(text, position, settings_clock);
    text[position++] = '\n';
    position = append(text, position, "help=");
    position = append_number(text, position, settings_help);
    text[position++] = '\n';

    int fd = gui_open(SETTINGS_PATH, VFS_WRITE | VFS_CREATE | VFS_TRUNCATE);
    if (fd < 0) {
        dbg("[settings] save open failed\n");
        return 0;
    }

    int written = gui_write_file(fd, text, (unsigned int)position);
    gui_close(fd);
    dbg("[settings] save_settings done\n");
    if (written == position) settings_dirty = 0;
    return written == position;
}

/* -- drawing -- */
static void draw_ribbon(int active) {
    fill_row(WINDOW_X + 1, RIBBON_ROW, WINDOW_W - 2, GUI_BLACK, GUI_LGRAY);
    if (active) {
        gui_text(WINDOW_X + 3, RIBBON_ROW, " File ", GUI_WHITE, GUI_BLUE);
        gui_text(WINDOW_X + 10, RIBBON_ROW, " Help ", GUI_BLACK, GUI_LGRAY);
    } else {
        gui_text(WINDOW_X + 3, RIBBON_ROW, " File ", GUI_BLACK, GUI_LGRAY);
        gui_text(WINDOW_X + 10, RIBBON_ROW, " Help ", GUI_BLACK, GUI_LGRAY);
    }
}

static void draw_checkbox_row(int row, int selected, const char *label, int checked) {
    int fg = selected ? GUI_WHITE : GUI_BLACK;
    int bg = selected ? GUI_BLUE : GUI_WHITE;
    fill_row(WINDOW_X + 2, row, WINDOW_W - 4, fg, bg);
    gui_text(WINDOW_X + 4, row, selected ? "> " : "  ", fg, bg);
    gui_text(WINDOW_X + 6, row, checked ? "[x] " : "[ ] ", fg, bg);
    gui_text(WINDOW_X + 10, row, label, fg, bg);
}

static void draw_action_row(int row, int selected, const char *label, const char *value) {
    int fg = selected ? GUI_WHITE : GUI_BLACK;
    int bg = selected ? GUI_BLUE : GUI_WHITE;
    fill_row(WINDOW_X + 2, row, WINDOW_W - 4, fg, bg);
    gui_text(WINDOW_X + 4, row, selected ? "> " : "  ", fg, bg);
    gui_text(WINDOW_X + 6, row, label, fg, bg);
    if (value) gui_text(WINDOW_X + 34, row, value, fg, bg);
}

static void draw(int selected, const char *note, int ribbon_active) {
    gui_clear(GUI_BLACK, GUI_WHITE);
    gui_window(WINDOW_X, WINDOW_Y, WINDOW_W, WINDOW_H, " Settings ");

    draw_ribbon(ribbon_active);

    gui_text(WINDOW_X + 3, WINDOW_Y + 2, "System settings", GUI_BLACK, GUI_WHITE);
    gui_text(WINDOW_X + 3, WINDOW_Y + 3,
             "----------------------------------------------------------", GUI_BLACK, GUI_LGRAY);

    for (int index = 0; index < ITEM_COUNT; index++) {
        int row = FIRST_ROW + index;
        if (index == 0) {
            char value[32];
            int p = 0;
            const char *name = theme_names[settings_theme];
            while (*name && p < 20) value[p++] = *name++;
            value[p++] = ' ';
            value[p++] = ' ';
            value[p++] = '>';
            value[p] = 0;
            draw_action_row(row, index == selected && !ribbon_active, item_labels[index], value);
        } else if (index == 1) {
            draw_checkbox_row(row, index == selected && !ribbon_active, item_labels[index], settings_clock);
        } else if (index == 2) {
            draw_checkbox_row(row, index == selected && !ribbon_active, item_labels[index], settings_help);
        } else if (index == 3) {
            draw_action_row(row, index == selected && !ribbon_active, item_labels[index], "[ Enter ]");
        } else if (index == 4) {
            draw_action_row(row, index == selected && !ribbon_active, item_labels[index], "[ Enter ]");
        } else {
            draw_action_row(row, index == selected && !ribbon_active, item_labels[index], "[ Enter ]");
        }
    }

    fill_row(WINDOW_X + 2, WINDOW_Y + 13, WINDOW_W - 4, GUI_BLACK, GUI_WHITE);
    gui_text(WINDOW_X + 4, WINDOW_Y + 13, "Saved to /SETTINGS.CFG (auto on exit)",
             GUI_DGRAY, GUI_WHITE);

    fill_row(WINDOW_X + 2, WINDOW_Y + 16, WINDOW_W - 4, GUI_BLACK, GUI_WHITE);
    if (ribbon_active) {
        gui_text(WINDOW_X + 4, WINDOW_Y + 16,
                 "ENTER: open menu   TAB/DOWN: back to list   ESC: exit",
                 GUI_BLACK, GUI_WHITE);
    } else {
        gui_text(WINDOW_X + 4, WINDOW_Y + 16,
                 note ? note : "Arrows: select   Enter: change/open   ESC: back",
                 GUI_BLACK, GUI_WHITE);
    }
}

static void draw_theme_submenu(int selected_theme) {
    int x = WINDOW_X + 34;
    int y = FIRST_ROW;
    int w = 18;
    int h = THEME_COUNT + 2;

    /* shadow */
    fill_row(x + 1, y + h, w, GUI_BLACK, GUI_DGRAY);
    for (int r = y + 1; r <= y + h; r++) {
        gui_text(x + w, r, " ", GUI_BLACK, GUI_DGRAY);
    }

    fill_row(x, y, w, GUI_BLACK, GUI_LGRAY);
    fill_row(x, y + h - 1, w, GUI_BLACK, GUI_LGRAY);
    for (int r = y + 1; r < y + h - 1; r++) {
        fill_row(x, r, w, GUI_BLACK, GUI_WHITE);
        gui_text(x, r, " ", GUI_BLACK, GUI_LGRAY);
        gui_text(x + w - 1, r, " ", GUI_BLACK, GUI_LGRAY);
    }
    gui_text(x + 2, y, " Theme ", GUI_BLACK, GUI_LGRAY);

    for (int i = 0; i < THEME_COUNT; i++) {
        int row = y + 1 + i;
        int fg = (i == selected_theme) ? GUI_WHITE : GUI_BLACK;
        int bg = (i == selected_theme) ? GUI_BLUE : GUI_WHITE;
        fill_row(x + 1, row, w - 2, fg, bg);
        gui_text(x + 2, row, (i == settings_theme) ? "(*)" : "( )", fg, bg);
        gui_text(x + 6, row, theme_names[i], fg, bg);
    }
}

static int theme_submenu(void) {
    int sel = settings_theme;
    for (;;) {
        /* redraw base and overlay submenu */
        draw(0, 0, 0);
        /* keep selection highlight on Theme row while submenu is open */
        draw_action_row(FIRST_ROW, 1, item_labels[0], theme_names[settings_theme]);
        draw_theme_submenu(sel);

        int key = gui_key_read();
        if (key == KEY_ESC || key == KEY_LEFT) return 0;
        if (key == KEY_UP) {
            sel = (sel + THEME_COUNT - 1) % THEME_COUNT;
        } else if (key == KEY_DOWN || key == KEY_TAB) {
            sel = (sel + 1) % THEME_COUNT;
        } else if (key == KEY_ENTER || key == ' ' || key == KEY_RIGHT) {
            settings_theme = sel;
            settings_dirty = 1;
            return 1;
        }
    }
}

static void draw_file_menu(int selected) {
    int x = WINDOW_X + 3;
    int y = RIBBON_ROW + 1;
    int w = 20;
    int h = 4;
    fill_row(x + 1, y + h, w, GUI_BLACK, GUI_DGRAY);
    for (int r = y; r < y + h; r++) {
        fill_row(x, r, w, GUI_BLACK, GUI_WHITE);
        gui_text(x, r, " ", GUI_BLACK, GUI_LGRAY);
        gui_text(x + w - 1, r, " ", GUI_BLACK, GUI_LGRAY);
    }
    fill_row(x, y, w, GUI_BLACK, GUI_LGRAY);
    fill_row(x, y + h - 1, w, GUI_BLACK, GUI_LGRAY);

    const char *items[2] = {" Save settings ", " Exit "};
    for (int i = 0; i < 2; i++) {
        int fg = (i == selected) ? GUI_WHITE : GUI_BLACK;
        int bg = (i == selected) ? GUI_BLUE : GUI_WHITE;
        fill_row(x + 1, y + 1 + i, w - 2, fg, bg);
        gui_text(x + 2, y + 1 + i, items[i], fg, bg);
    }
}

static int file_menu(const char **note_out) {
    int sel = 0;
    for (;;) {
        draw(0, 0, 1);
        draw_file_menu(sel);
        int key = gui_key_read();
        if (key == KEY_ESC) return 0;
        if (key == KEY_UP) sel = (sel + 1) % 2;
        if (key == KEY_DOWN || key == KEY_TAB) sel = (sel + 1) % 2;
        if (key == KEY_ENTER || key == ' ') {
            if (sel == 0) {
                *note_out = save_settings() ? "Settings saved" : "Save failed";
                return 0;
            }
            return 1; /* exit */
        }
    }
}

static void show_about(void) {
    dbg("[about] start\n");
    gui_clear(GUI_BLACK, GUI_WHITE);
    gui_window(WINDOW_X, WINDOW_Y, WINDOW_W, WINDOW_H, " About AngelOS ");

    int left = WINDOW_X + 6;
    gui_text(left, WINDOW_Y + 4, "AngelOS", GUI_BLACK, GUI_WHITE);
    gui_text(left, WINDOW_Y + 5, "Build ID", GUI_BLACK, GUI_WHITE);
    gui_text(left + 14, WINDOW_Y + 5, "AG-0.05", GUI_BLACK, GUI_WHITE);
    gui_text(left, WINDOW_Y + 6, "Kernel ID", GUI_BLACK, GUI_WHITE);
    gui_text(left + 14, WINDOW_Y + 6, "D34DR00M-2", GUI_BLACK, GUI_WHITE);
    gui_text(left, WINDOW_Y + 7, "Filesystem", GUI_BLACK, GUI_WHITE);
    gui_text(left + 14, WINDOW_Y + 7, "AngelFS v6 / FAT32", GUI_BLACK, GUI_WHITE);
    gui_text(left, WINDOW_Y + 9, "This window is a ring 3 program.", GUI_BLACK, GUI_WHITE);
    gui_text(left, WINDOW_Y + 10, "It edits /SETTINGS.CFG through file", GUI_BLACK, GUI_WHITE);
    gui_text(left, WINDOW_Y + 11, "descriptors, not kernel calls.", GUI_BLACK, GUI_WHITE);
    gui_text(left, WINDOW_Y + 16, "Press ESC to return", GUI_BLACK, GUI_WHITE);

    while (gui_key_read() != KEY_ESC) {
    }
    dbg("[about] done\n");
}

/* -- entry point -- */
int main(int argc, char **argv) {
    (void)argv;
    (void)argc;

    dbg("[settings] main start\n");
    load_settings();
    dbg("[settings] entering loop\n");

    int selected = 0;
    int ribbon_active = 0;
    const char *note = 0;

    for (;;) {
        draw(selected, note, ribbon_active);
        note = 0;

        int key = gui_key_read();
        if (key == KEY_ESC) {
            if (ribbon_active) { ribbon_active = 0; continue; }
            if (settings_dirty) save_settings();
            break;
        }

        if (ribbon_active) {
            if (key == KEY_DOWN || key == KEY_TAB) {
                ribbon_active = 0;
            } else if (key == KEY_ENTER || key == ' ') {
                int want_exit = file_menu(&note);
                ribbon_active = 0;
                if (want_exit) {
                    if (settings_dirty) save_settings();
                    break;
                }
            }
            continue;
        }

        if (key == KEY_UP) {
            if (selected == 0) ribbon_active = 1;
            else selected = (selected + ITEM_COUNT - 1) % ITEM_COUNT;
        } else if (key == KEY_DOWN) {
            selected = (selected + 1) % ITEM_COUNT;
        } else if (key == KEY_TAB) {
            ribbon_active = 1;
        } else if (key == KEY_ENTER || key == ' ') {
            if (selected == 0) {
                theme_submenu();
            } else if (selected == 1) {
                settings_clock = settings_clock ? 0 : 1;
                settings_dirty = 1;
            } else if (selected == 2) {
                settings_help = settings_help ? 0 : 1;
                settings_dirty = 1;
            } else if (selected == 3) {
                note = save_settings() ? "Settings saved" : "Save failed";
            } else if (selected == 4) {
                defaults();
                settings_dirty = 1;
                note = "Defaults restored";
            } else {
                show_about();
            }
        } else if (key == KEY_LEFT || key == KEY_RIGHT) {
            if (selected == 0) {
                theme_submenu();
            } else if (selected == 1) {
                settings_clock = settings_clock ? 0 : 1;
                settings_dirty = 1;
            } else if (selected == 2) {
                settings_help = settings_help ? 0 : 1;
                settings_dirty = 1;
            }
        }
    }
    dbg("[settings] main exit\n");
    return 0;
}
