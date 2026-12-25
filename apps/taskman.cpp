#include "taskman.hpp"
#include "window.hpp"
#include "../drivers/vga.h"
#include "../drivers/keyboard.h"
#include "../kernel/task.h"
#include "../arch/i386/timer.h"
#include "../arch/i386/paging.h"
#include "../memory/mm.h"
#include "../utils/string.h"
#include "../UI/includes/render.hpp"

#define TM_WINDOW_X   2
#define TM_WINDOW_Y   1
#define TM_WINDOW_W  76
#define TM_WINDOW_H  22

#define TM_COL_ID      4
#define TM_COL_NAME   10
#define TM_COL_STATE  24
#define TM_COL_TICKS  36
#define TM_COL_SHARE  48
#define TM_COL_SWITCH 58

#define TM_BAR_ROW      (TM_WINDOW_Y + 1) /* ribbon under title */
#define TM_BAR_MENU_X   (TM_WINDOW_X + 2)
#define TM_BAR_HELP_X   (TM_WINDOW_X + 11)
#define TM_BAR_FILE_X   (TM_WINDOW_X + 2)
#define TM_DROP_TOP     (TM_BAR_ROW + 1)

static int tm_selected = 0;
/* 0 = normal list, 1 = menu bar focus */
static int tm_bar_active = 0;
/* 0 = menu, 1 = help */
static int tm_bar_focus = 0;
static int tm_leave = 0;

static int tm_append(char *out, int position, const char *text) {
    while (*text) out[position++] = *text++;
    return position;
}

static int tm_number(char *out, int position, uint32_t value) {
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

static uint32_t tm_total_ticks(void) {
    uint32_t total = 0;
    for (int i = 0; i < task_slot_count(); i++) {
        const task_t *t = task_at(i);
        if (t) total += t->ticks;
    }
    return total;
}

static void tm_clear_row(int row) {
    vga_set_color(COLOR_BLACK, COLOR_WHITE);
    for (int x = TM_WINDOW_X + 1; x < TM_WINDOW_X + TM_WINDOW_W - 1; x++) {
        vga_puts_at(x, row, " ");
    }
}

static void tm_fill_row(int row, int from_x, int to_x) {
    char spaces[80];
    int width = to_x - from_x + 1;
    if (width < 0) width = 0;
    if (width > 78) width = 78;
    for (int i = 0; i < width; i++) spaces[i] = ' ';
    spaces[width] = 0;
    vga_puts_at(from_x, row, spaces);
}

static void tm_draw_button(int x, const char *text, int state) {
    if (state == 2) vga_set_color(COLOR_BLACK, COLOR_YELLOW);
    else if (state == 1) vga_set_color(COLOR_BLACK, COLOR_LGRAY);
    else vga_set_color(COLOR_BLACK, COLOR_WHITE);
    vga_puts_at(x, TM_BAR_ROW, text);
}

static void tm_draw_bar(void) {
    if (render_active()) {
        int cw = render_cell_width();
        int ch = render_cell_height();
        fb_fill_rect((TM_WINDOW_X + 1) * cw, TM_BAR_ROW * ch,
                     (TM_WINDOW_W - 2) * cw, ch, 0xD8DDE3);
        fb_draw_text((TM_WINDOW_X + 2) * cw + 2, TM_BAR_ROW * ch + 4,
                     "File   View   Help", 0x1F2326, 0, 0);
        /* active tab highlight */
        int tx = (tm_bar_focus == 0 ? TM_BAR_MENU_X : TM_BAR_HELP_X) * cw;
        int tw = (tm_bar_focus == 0 ? 6 : 6) * cw;
        uint32_t bg = tm_bar_active ? 0x3DAEE9 : 0xC4CAD1;
        uint32_t fg = tm_bar_active ? 0xFFFFFF : 0x1F2326;
        fb_fill_rect(tx, TM_BAR_ROW * ch, tw, ch, bg);
        const char *label = tm_bar_focus == 0 ? " File " : " Help ";
        fb_draw_text(tx + 4, TM_BAR_ROW * ch + 4, label, fg, 0, 0);
        vga_set_transparent_bg(1);
        vga_set_color(COLOR_BLACK, COLOR_WHITE);
        tm_fill_row(TM_BAR_ROW, TM_WINDOW_X + 1, TM_WINDOW_X + TM_WINDOW_W - 2);
        vga_set_transparent_bg(0);
        return;
    }
    vga_set_color(COLOR_BLACK, COLOR_LGRAY);
    tm_fill_row(TM_BAR_ROW, TM_WINDOW_X + 1, TM_WINDOW_X + TM_WINDOW_W - 2);
    tm_draw_button(TM_BAR_MENU_X, " File ",
                   tm_bar_focus == 0 ? (tm_bar_active ? 2 : 1) : 0);
    tm_draw_button(TM_BAR_HELP_X, " Help ",
                   tm_bar_focus == 1 ? (tm_bar_active ? 2 : 1) : 0);
}

static int tm_drop_count(int which) {
    return which == 0 ? 2 : 1;
}

static const char *tm_drop_item(int which, int index) {
    if (which == 0) {
        if (index == 0) return " Refresh now ";
        return " Back to desktop ";
    }
    return " About Task Manager ";
}

static void tm_drop_box(int which, int *out_x, int *out_y, int *out_w, int *out_h) {
    *out_h = tm_drop_count(which) + 3;
    *out_y = TM_DROP_TOP;
    *out_x = (which == 0) ? TM_BAR_MENU_X : TM_BAR_HELP_X;
    *out_w = (which == 0) ? 28 : 30;
}

static void tm_draw_dropdown(int which, int selected) {
    int x, y, w, h;
    tm_drop_box(which, &x, &y, &w, &h);
    if (render_active()) {
        int cw = render_cell_width();
        int ch = render_cell_height();
        fb_fill_rect((x + 1) * cw, (y + 1) * ch, w * cw, h * ch, 0x14181D);
        fb_fill_rect(x * cw, y * ch, w * cw, h * ch, 0x2A2E32);
        fb_draw_rect(x * cw, y * ch, w * cw, h * ch, 0x5A626A);
        for (int index = 0; index < tm_drop_count(which); index++) {
            int row = y + 1 + index;
            uint32_t bg = (index == selected) ? 0x3DAEE9 : 0x2A2E32;
            uint32_t fg = (index == selected) ? 0xFFFFFF : 0xE6E8EA;
            fb_fill_rect((x + 1) * cw, row * ch, (w - 2) * cw, ch, bg);
            fb_draw_text((x + 2) * cw + 2, row * ch + 4, tm_drop_item(which, index), fg, 0, 0);
        }
        vga_set_transparent_bg(1);
        vga_set_color(COLOR_WHITE, COLOR_BLACK);
        for (int row = y; row < y + h; row++) tm_fill_row(row, x, x + w - 1);
        vga_set_transparent_bg(0);
        return;
    }
    int right = x + w - 1;
    int bottom = y + h - 1;
    vga_set_color(COLOR_DGRAY, COLOR_DGRAY);
    for (int row = y + 1; row <= bottom + 1; row++) tm_fill_row(row, x + 1, right + 1);
    vga_set_color(COLOR_BLACK, COLOR_YELLOW);
    tm_fill_row(y, x, right); tm_fill_row(bottom, x, right);
    for (int row = y + 1; row < bottom; row++) { tm_fill_row(row, x, x); tm_fill_row(row, right, right); }
    vga_set_color(COLOR_BLACK, COLOR_WHITE);
    for (int row = y + 1; row < bottom; row++) tm_fill_row(row, x + 1, right - 1);
    for (int index = 0; index < tm_drop_count(which); index++) {
        int row = y + 1 + index;
        if (index == selected) { vga_set_color(COLOR_WHITE, COLOR_LBLUE); tm_fill_row(row, x + 1, right - 1); }
        else vga_set_color(COLOR_BLACK, COLOR_WHITE);
        vga_puts_at(x + 3, row, tm_drop_item(which, index));
    }
    vga_set_color(COLOR_BLACK, COLOR_WHITE);
}

static void tm_about(void) {
    if (render_active()) {
        int cw=render_cell_width(), ch=render_cell_height();
        fb_fill_rect(0,0,render_screen_width(),render_screen_height(),0x1E1E1E);
        int x=14*cw, y=6*ch, w=52*cw, h=13*ch;
        fb_fill_rect(x+4,y+4,w,h,0x101418);
        fb_fill_rect(x,y,w,h,0xF4F6F8);
        fb_draw_rect(x,y,w,h,0x9AA3AD);
        fb_fill_rect(x,y,w,28,0x2D6CDF);
        fb_draw_text(x+10,y+6,"About Task Manager",0xFFFFFF,0,0);
        fb_draw_text(x+20,y+50,"AngelOS Task Manager  Version: 0.05",0x1F2326,0,0);
        fb_draw_text(x+20,y+74,"Shows live tasks and memory usage.",0x4A5158,0,0);
        fb_draw_text(x+20,y+98,"UP/DOWN select  R refresh  TAB menu",0x4A5158,0,0);
        fb_fill_rect(x+w-90,y+h-34,70,24,0x2D6CDF);
        fb_draw_text(x+w-72,y+h-28,"OK",0xFFFFFF,0,0);
        fb_draw_text(x+20,y+h-28,"Press ENTER or ESC to close",0x6A727A,0,0);
        vga_set_transparent_bg(1); vga_set_color(COLOR_BLACK,COLOR_WHITE);
        for(int r=0;r<25;r++) for(int c=0;c<80;c++) vga_puts_at(c,r," ");
        vga_set_transparent_bg(0);
    } else {
        vga_set_color(COLOR_BLACK, COLOR_WHITE);
        vga_clear();
        ui_draw_window(14, 6, 52, 13, " About Task Manager ");
        vga_set_color(COLOR_BLACK, COLOR_WHITE);
        vga_puts_at(18, 8, "AngelOS Task Manager Version 0.05");
        vga_puts_at(18, 10, "Shows live tasks and memory usage.");
        vga_puts_at(34, 17, "[ OK ]");
    }
    for (;;) {
        char key = keyboard_getchar();
        if (key == '\n' || key == '\r' || key == ' ' || key == 'o' || key == 'O' || key == 27) break;
    }
}

static void tm_draw(void) {
    vga_set_color(COLOR_BLACK, COLOR_WHITE);
    vga_clear();
    ui_draw_window(TM_WINDOW_X, TM_WINDOW_Y, TM_WINDOW_W, TM_WINDOW_H, " Task Manager ");

    char line[96];
    int p = 0;
    uint32_t uptime = timer_ticks() / 100u;
    uint32_t memk = (uint32_t)mm_available() / 1024u;
    uint32_t mb = paging_mapped_mb();
    p = tm_append(line, 0, "Uptime: ");
    p = tm_number(line, p, uptime);
    p = tm_append(line, p, "s   Tasks: ");
    p = tm_number(line, p, (uint32_t)task_live_count());
    p = tm_append(line, p, "/");
    p = tm_number(line, p, (uint32_t)task_slot_count());
    p = tm_append(line, p, "   Heap free: ");
    p = tm_number(line, p, memk);
    p = tm_append(line, p, " KB   Mapped: ");
    p = tm_number(line, p, mb);
    p = tm_append(line, p, " MB");
    line[p] = 0;

    const task_t *visible[16];
    int count = 0;
    for (int index = 0; index < task_slot_count() && count < 16; index++) {
        const task_t *task = task_at(index);
        if (task) visible[count++] = task;
    }
    if (tm_selected >= count) tm_selected = count > 0 ? count - 1 : 0;
    if (tm_selected < 0) tm_selected = 0;
    uint32_t total = tm_total_ticks();
    if (total == 0) total = 1;

    if (render_active()) {
        int cw = render_cell_width();
        int ch = render_cell_height();
        int x0 = (TM_WINDOW_X + 1) * cw;
        int y0 = (TM_WINDOW_Y + 1) * ch;
        int wpx = (TM_WINDOW_W - 2) * cw;
        fb_fill_rect(x0, y0, wpx, (TM_WINDOW_H - 2) * ch, 0xFFFFFF);
        fb_fill_rect(x0, (TM_WINDOW_Y + 2) * ch, wpx, ch, 0xEEF6FB);
        fb_draw_text((TM_WINDOW_X + 2) * cw, (TM_WINDOW_Y + 2) * ch + 4, line, 0x1D6EA5, 0, 0);
        int hy = (TM_WINDOW_Y + 4) * ch;
        fb_fill_rect(x0, hy, wpx, ch, 0xF2F4F6);
        fb_draw_text(TM_COL_ID * cw, hy + 4, "ID", 0x4A5158, 0, 0);
        fb_draw_text(TM_COL_NAME * cw, hy + 4, "Name", 0x4A5158, 0, 0);
        fb_draw_text(TM_COL_STATE * cw, hy + 4, "State", 0x4A5158, 0, 0);
        fb_draw_text(TM_COL_TICKS * cw, hy + 4, "Ticks", 0x4A5158, 0, 0);
        fb_draw_text(TM_COL_SHARE * cw, hy + 4, "CPU%", 0x4A5158, 0, 0);
        fb_draw_text(TM_COL_SWITCH * cw, hy + 4, "Switches", 0x4A5158, 0, 0);
        fb_fill_rect(x0, hy + ch - 1, wpx, 1, 0xD0D6DC);

        int row = TM_WINDOW_Y + 5;
        for (int i = 0; i < count && row < TM_WINDOW_Y + TM_WINDOW_H - 4; i++) {
            const task_t *task = visible[i];
            int is_current = (task == task_current());
            int is_sel = (i == tm_selected);
            int ry = row * ch;
            if (is_sel) fb_fill_rect(x0, ry, wpx, ch, 0x3DAEE9);
            else if (is_current) fb_fill_rect(x0, ry, wpx, ch, 0xEAF7EE);
            uint32_t fg = is_sel ? 0xFFFFFF : (is_current ? 0x1E7A43 : 0x2E3438);
            char field[24];
            p = tm_number(field, 0, task->id); field[p] = 0;
            fb_draw_text(TM_COL_ID * cw, ry + 4, field, fg, 0, 0);
            char namebuf[16];
            int ni=0; while (task->name[ni] && ni < 15) { namebuf[ni]=task->name[ni]; ni++; } namebuf[ni]=0;
            fb_draw_text(TM_COL_NAME * cw, ry + 4, namebuf, fg, 0, 0);
            fb_draw_text(TM_COL_STATE * cw, ry + 4, task_state_name(task->state), fg, 0, 0);
            p = tm_number(field, 0, task->ticks); field[p] = 0;
            fb_draw_text(TM_COL_TICKS * cw, ry + 4, field, fg, 0, 0);
            uint32_t share = (task->ticks * 100u) / total;
            p = tm_number(field, 0, share); field[p++] = '%'; field[p] = 0;
            fb_draw_text(TM_COL_SHARE * cw, ry + 4, field, fg, 0, 0);
            p = tm_number(field, 0, task->switches); field[p] = 0;
            fb_draw_text(TM_COL_SWITCH * cw, ry + 4, field, fg, 0, 0);
            if (is_current) fb_draw_text((TM_COL_ID - 2) * cw, ry + 4, ">", is_sel ? 0xFFFFFF : 0x1E7A43, 0, 0);
            row++;
        }

        fb_fill_rect(x0, (TM_WINDOW_Y + TM_WINDOW_H - 4) * ch, wpx, 2 * ch, 0xEEF1F4);
        if (count > 0) {
            const task_t *sel = visible[tm_selected];
            char detail[96];
            p = tm_append(detail, 0, "Selected: ");
            p = tm_append(detail, p, sel->name);
            p = tm_append(detail, p, "  id=");
            p = tm_number(detail, p, sel->id);
            p = tm_append(detail, p, "  state=");
            p = tm_append(detail, p, task_state_name(sel->state));
            p = tm_append(detail, p, "  dir=");
            p = tm_number(detail, p, sel->directory);
            detail[p] = 0;
            fb_draw_text((TM_WINDOW_X + 2) * cw, (TM_WINDOW_Y + TM_WINDOW_H - 4) * ch + 4, detail, 0x2E3438, 0, 0);
        }
        const char *hint = tm_bar_active
            ? "LEFT/RIGHT: menu/help   ENTER: open   ESC: back to list"
            : "UP/DOWN: select   R: refresh   TAB: menu bar   ESC: back";
        fb_draw_text((TM_WINDOW_X + 2) * cw, (TM_WINDOW_Y + TM_WINDOW_H - 3) * ch + 4, hint, 0x6A727A, 0, 0);

        vga_set_transparent_bg(1);
        vga_set_color(COLOR_BLACK, COLOR_WHITE);
        for (int r = TM_WINDOW_Y + 1; r < TM_WINDOW_Y + TM_WINDOW_H - 1; r++) tm_fill_row(r, TM_WINDOW_X + 1, TM_WINDOW_X + TM_WINDOW_W - 2);
        vga_set_transparent_bg(0);
        tm_draw_bar();
        return;
    }

    vga_set_color(COLOR_BLACK, COLOR_LCYAN);
    vga_puts_at(TM_WINDOW_X + 2, TM_WINDOW_Y + 3, line);
    vga_set_color(COLOR_YELLOW, COLOR_BLACK);
    vga_puts_at(TM_COL_ID, TM_WINDOW_Y + 5, "ID");
    vga_puts_at(TM_COL_NAME, TM_WINDOW_Y + 5, "Name");
    vga_puts_at(TM_COL_STATE, TM_WINDOW_Y + 5, "State");
    vga_puts_at(TM_COL_TICKS, TM_WINDOW_Y + 5, "Ticks");
    vga_puts_at(TM_COL_SHARE, TM_WINDOW_Y + 5, "CPU%");
    vga_puts_at(TM_COL_SWITCH, TM_WINDOW_Y + 5, "Switches");
    int row = TM_WINDOW_Y + 7;
    for (int i = 0; i < count && row < TM_WINDOW_Y + TM_WINDOW_H - 5; i++) {
        const task_t *task = visible[i];
        int is_current = (task == task_current());
        int is_sel = (i == tm_selected);
        if (is_sel) vga_set_color(COLOR_WHITE, COLOR_BLUE);
        else if (is_current) vga_set_color(COLOR_LGREEN, COLOR_BLACK);
        else vga_set_color(COLOR_BLACK, COLOR_WHITE);
        for (int x = TM_WINDOW_X + 2; x < TM_WINDOW_X + TM_WINDOW_W - 2; x++) vga_puts_at(x, row, " ");
        char field[24];
        p = tm_number(field, 0, task->id); field[p] = 0;
        vga_puts_at(TM_COL_ID, row, field);
        char namebuf[16]; strncpy(namebuf, task->name, sizeof(namebuf)-1); namebuf[sizeof(namebuf)-1] = 0;
        vga_puts_at(TM_COL_NAME, row, namebuf);
        vga_puts_at(TM_COL_STATE, row, task_state_name(task->state));
        p = tm_number(field, 0, task->ticks); field[p] = 0;
        vga_puts_at(TM_COL_TICKS, row, field);
        uint32_t share = (task->ticks * 100u) / total;
        p = tm_number(field, 0, share); field[p++] = '%'; field[p] = 0;
        vga_puts_at(TM_COL_SHARE, row, field);
        p = tm_number(field, 0, task->switches); field[p] = 0;
        vga_puts_at(TM_COL_SWITCH, row, field);
        if (is_current) vga_puts_at(TM_COL_ID - 2, row, "*");
        row++;
    }
    const char *hint = tm_bar_active ? "LEFT/RIGHT: menu/help   ENTER: open   ESC: back to list" : "UP/DOWN: select   R: refresh   TAB: menu bar   ESC: back";
    vga_set_color(COLOR_BLACK, COLOR_LGRAY);
    vga_puts_at(TM_WINDOW_X + 3, TM_WINDOW_Y + TM_WINDOW_H - 3, hint);
    tm_draw_bar();
}

static void tm_dropdown(int which) {
    int selected = 0;
    tm_bar_active = 1;
    tm_bar_focus = which;
    for (;;) {
        tm_draw();
        tm_draw_dropdown(which, selected);
        char key = keyboard_getchar();
        if (key == '\033') { tm_bar_active = 0; return; }
        if (key == KEY_LEFT || key == KEY_RIGHT || key == '\t') {
            which ^= 1; tm_bar_focus = which; selected = 0; continue;
        }
        if (key == KEY_UP) { if (selected > 0) selected--; continue; }
        if (key == KEY_DOWN) { if (selected + 1 < tm_drop_count(which)) selected++; continue; }

        int activate = 0;
        if (key >= '1' && key <= '0' + tm_drop_count(which)) { selected = key - '1'; activate = 1; }
        else if (key == '\n' || key == '\r' || key == ' ') activate = 1;

        if (activate) {
            tm_bar_active = 0;
            if (which == 1) { tm_about(); return; }
            if (selected == 0) { return; /* refresh - just redraw */ }
            tm_leave = 1;
            return;
        }
    }
}

extern "C" void taskman_run(void) {
    tm_selected = 0;
    tm_bar_active = 0;
    tm_bar_focus = 0;
    tm_leave = 0;
    for (;;) {
        if (tm_leave) return;
        tm_draw();
        /* Push the frame out before sleeping: during timer_sleep nobody
           polls the keyboard, so without this the screen would sit in the
           pre-present state (window chrome without its text) the whole
           250 ms and screenshots catch it that way. */
        render_present_if_dirty();
        timer_sleep(250);

        while (keyboard_has_char()) {
            char key = keyboard_getchar();
            if (key == '\033') {
                if (tm_bar_active) { tm_bar_active = 0; continue; }
                return;
            }
            if (tm_bar_active) {
                if (key == KEY_LEFT || key == KEY_RIGHT) { tm_bar_focus ^= 1; continue; }
                if (key == '\n' || key == '\r' || key == ' ' || key == KEY_DOWN) {
                    tm_dropdown(tm_bar_focus);
                    if (tm_leave) return;
                    continue;
                }
                if (key == 'm' || key == 'M') { tm_dropdown(0); if (tm_leave) return; continue; }
                if (key == 'h' || key == 'H') { tm_dropdown(1); if (tm_leave) return; continue; }
                continue;
            }
            if (key == '\t') { tm_bar_active = 1; tm_bar_focus = 0; continue; }
            if (key == KEY_UP) {
                if (tm_selected > 0) tm_selected--;
            } else if (key == KEY_DOWN) {
                tm_selected++;
            } else if (key == 'r' || key == 'R') {
                /* immediate refresh */
            }
        }
    }
}
