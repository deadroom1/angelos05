#include "setting.hpp"
#include "../../drivers/vga.h"
#include "../../drivers/keyboard.h"
#include "../../fs/inode.h"
#include "../../utils/string.h"
#include "../../UI/includes/render.hpp"
#include "../../UI/includes/window.hpp"

static const char SETTINGS_PATH_ANGEL[] = "/SETTINGS.CFG";
static const char SETTINGS_PATH_FAT32[] = "/config/SETTINGS.CFG";

static const char *settings_path(void) {
    if (fs_get_type() == FS_TYPE_FAT32) return SETTINGS_PATH_FAT32;
    return SETTINGS_PATH_ANGEL;
}

typedef struct {
    const char *name;
    uint8_t foreground;
    uint8_t background;
} settings_theme_t;

static const settings_theme_t theme_table[SETTINGS_THEME_COUNT] = {
    {"Classic", (uint8_t)COLOR_WHITE,  (uint8_t)COLOR_BLACK},
    {"Amber",   (uint8_t)COLOR_YELLOW, (uint8_t)COLOR_BLACK},
    {"Green",   (uint8_t)COLOR_LGREEN, (uint8_t)COLOR_BLACK},
    {"Ice",     (uint8_t)COLOR_LCYAN,  (uint8_t)COLOR_BLUE},
};

static angelos_settings_t current_settings;

extern "C" const angelos_settings_t *settings_get(void) {
    return &current_settings;
}

static const char *res_names[SETTINGS_RES_COUNT] = {
    "1024x768 (native)",
    "800x600 (demo)",
    "1280x720 (demo)"
};

extern "C" void settings_defaults(void) {
    current_settings.theme = 0;
    current_settings.show_clock = 1;
    current_settings.show_help_bar = 1;
    current_settings.resolution = 1; /* default 800x600 */
}

extern "C" void settings_theme_colors(uint8_t theme, uint8_t *foreground, uint8_t *background) {
    if (theme >= SETTINGS_THEME_COUNT) theme = 0;
    if (foreground) *foreground = theme_table[theme].foreground;
    if (background) *background = theme_table[theme].background;
}

static int line_starts_with_key(const char *line, const char *key) {
    size_t length = strlen(key);
    return strncmp(line, key, length) == 0 && line[length] == '=';
}

static int parse_value(const char *text, int fallback) {
    int value = 0;
    int seen = 0;
    while (*text >= '0' && *text <= '9') {
        value = value * 10 + (*text - '0');
        text++;
        seen = 1;
    }
    return seen ? value : fallback;
}

extern "C" void settings_load(void) {
    settings_defaults();

    if (!fs_check()) return;

    static char buffer[160];
    size_t size = 0;
    const char *path = settings_path();
    if (!fs_read_file(path, buffer, sizeof(buffer), &size)) {
        const char *fallback = (fs_get_type() == FS_TYPE_FAT32) ? SETTINGS_PATH_ANGEL : SETTINGS_PATH_FAT32;
        if (!fs_read_file(fallback, buffer, sizeof(buffer), &size)) return;
    }

    size_t position = 0;
    while (position < size) {
        char line[32];
        size_t length = 0;
        while (position < size && buffer[position] != '\n' && length < sizeof(line) - 1) {
            line[length++] = buffer[position++];
        }
        while (position < size && buffer[position] != '\n') position++;
        if (position < size) position++;
        line[length] = 0;

        if (line_starts_with_key(line, "theme")) {
            int value = parse_value(line + 6, 0);
            if (value >= 0 && value < SETTINGS_THEME_COUNT) current_settings.theme = (uint8_t)value;
        } else if (line_starts_with_key(line, "clock")) {
            current_settings.show_clock = parse_value(line + 6, 1) ? 1 : 0;
        } else if (line_starts_with_key(line, "help")) {
            current_settings.show_help_bar = parse_value(line + 5, 1) ? 1 : 0;
        } else if (line_starts_with_key(line, "resolution")) {
            int value = parse_value(line + 11, 0);
            if (value >= 0 && value < SETTINGS_RES_COUNT) current_settings.resolution = (uint8_t)value;
        }
    }

    uint8_t fg, bg;
    settings_theme_colors(current_settings.theme, &fg, &bg);
    vga_set_default_colors((vga_color_t)fg, (vga_color_t)bg);
    render_apply_resolution(current_settings.resolution);
}

static int append_text(char *out, int pos, const char *text) {
    while (*text) out[pos++] = *text++;
    return pos;
}
static int append_num(char *out, int pos, int value) {
    char d[12]; int n=0; if (value==0) d[n++]='0'; while(value>0){d[n++]=(char)('0'+value%10); value/=10;} while(n>0) out[pos++]=d[--n]; return pos;
}

extern "C" int settings_save(void) {
    char text[64]; int p=0;
    p = append_text(text, p, "theme="); p = append_num(text, p, current_settings.theme); text[p++]='\n';
    p = append_text(text, p, "clock="); p = append_num(text, p, current_settings.show_clock); text[p++]='\n';
    p = append_text(text, p, "help=");  p = append_num(text, p, current_settings.show_help_bar);  text[p++]='\n';
    p = append_text(text, p, "resolution="); p = append_num(text, p, current_settings.resolution); text[p++]='\n';
    text[p] = 0;
    const char *path = settings_path();
    int ok = fs_write_file(path, text, (size_t)p);
    if (!ok) {
        const char *fallback = (fs_get_type() == FS_TYPE_FAT32) ? SETTINGS_PATH_ANGEL : SETTINGS_PATH_FAT32;
        ok = fs_write_file(fallback, text, (size_t)p);
    }
    return ok;
}

/* ---------------- GUI (framebuffer) ---------------- */
#define SW_X 8
#define SW_Y 2
#define SW_W 64
#define SW_H 20

static void sw_fill_row_text(int row, int x0, int x1, uint8_t fg, uint8_t bg) {
    vga_set_color((vga_color_t)fg, (vga_color_t)bg);
    for (int x=x0; x<=x1; x++) vga_puts_at(x, row, " ");
}

static void sw_begin_frame(void) {
    /* Framebuffer path: keep VGA text layer transparent/clean so it doesn't
       overlay the GUI. Single clear (no per-cell VGA drawing). */
    if (!render_active()) return;
    vga_set_transparent_bg(1);
    vga_clear();
    vga_set_transparent_bg(0);
}

static void sw_draw_frame(const char *title, int ribbon_active, int ribbon_focus) {
    if (render_active()) {
        int cw=render_cell_width(), ch=render_cell_height();
        fb_fill_rect(0,0,render_screen_width(),render_screen_height(),0x202428);
        int x=SW_X*cw, y=SW_Y*ch, w=SW_W*cw, h=SW_H*ch;
        fb_fill_rect(x+4,y+4,w,h,0x101418);
        fb_fill_rect(x,y,w,h,0xF4F6F8);
        fb_draw_rect(x,y,w,h,0x9AA3AD);
        /* title bar */
        fb_fill_rect(x,y,w,28,0x2D6CDF);
        fb_draw_text(x+10,y+6,title,0xFFFFFF,0,0);
        /* ribbon/menu bar */
        fb_fill_rect(x+1,y+28,w-2,24,0xE6EAEE);
        uint32_t fbg = (ribbon_active && ribbon_focus==0) ? 0x3DAEE9 : 0xD0D6DC;
        uint32_t ffg = (ribbon_active && ribbon_focus==0) ? 0xFFFFFF : 0x1F2326;
        fb_fill_rect(x+8,y+30,52,20,fbg);
        fb_draw_text(x+16,y+34,"File",ffg,0,0);
        uint32_t hbg = (ribbon_active && ribbon_focus==1) ? 0x3DAEE9 : 0xD0D6DC;
        uint32_t hfg = (ribbon_active && ribbon_focus==1) ? 0xFFFFFF : 0x1F2326;
        fb_fill_rect(x+68,y+30,52,20,hbg);
        fb_draw_text(x+76,y+34,"Help",hfg,0,0);
        /* content */
        fb_fill_rect(x+1,y+52,w-2,h-53,0xFFFFFF);
        fb_draw_text((SW_X+3)*cw, (SW_Y+3)*ch+8, "System settings", 0x1F2326, 0, 0);
        fb_fill_rect((SW_X+3)*cw, (SW_Y+3)*ch+24, (SW_W-6)*cw, 1, 0xD8DDE3);
        sw_begin_frame();
        return;
    }
    vga_set_color(COLOR_BLACK, COLOR_WHITE);
    vga_clear();
    ui_draw_window(SW_X, SW_Y, SW_W, SW_H, title);
    vga_set_color(COLOR_BLACK, COLOR_WHITE);
    vga_puts_at(SW_X+3, SW_Y+2, "System settings");
}

static void sw_draw_row(int row, int selected, const char *label, const char *value, int checkbox, int checked) {
    int yrow = SW_Y + 4 + row;
    if (render_active()) {
        int cw=render_cell_width(), ch=render_cell_height();
        int x=(SW_X+2)*cw, yy=yrow*ch, w=(SW_W-4)*cw;
        uint32_t bg = selected ? 0x3DAEE9 : 0xFFFFFF;
        uint32_t fg = selected ? 0xFFFFFF : 0x1F2326;
        uint32_t sub = selected ? 0xD7EBF7 : 0x6A727A;
        fb_fill_rect(x, yy, w, ch, bg);
        fb_draw_text(x+10, yy+4, selected ? ">" : " ", fg, 0, 0);
        if (checkbox) {
            fb_draw_rect(x+30, yy+4, 14, 14, selected ? 0xFFFFFF : 0x5A626A);
            if (checked) fb_fill_rect(x+33, yy+7, 8, 8, selected ? 0xFFFFFF : 0x2D6CDF);
            fb_draw_text(x+56, yy+4, label, fg, 0, 0);
            fb_draw_text(x+w-90, yy+4, checked ? "On" : "Off", sub, 0, 0);
        } else {
            fb_draw_text(x+30, yy+4, label, fg, 0, 0);
            if (value) fb_draw_text(x+300, yy+4, value, fg, 0, 0);
        }
        return;
    }
    uint8_t fg = selected ? COLOR_WHITE : COLOR_BLACK;
    uint8_t bg = selected ? COLOR_BLUE : COLOR_WHITE;
    sw_fill_row_text(yrow, SW_X+2, SW_X+SW_W-3, fg, bg);
    vga_set_color((vga_color_t)fg, (vga_color_t)bg);
    vga_puts_at(SW_X+4, yrow, selected ? "> " : "  ");
    if (checkbox) {
        vga_puts_at(SW_X+6, yrow, checked ? "[x] " : "[ ] ");
        vga_puts_at(SW_X+10, yrow, label);
    } else {
        vga_puts_at(SW_X+6, yrow, label);
        if (value) vga_puts_at(SW_X+34, yrow, value);
    }
}

static void sw_draw(int selected, int ribbon_active, int ribbon_focus, const char *note) {
    sw_draw_frame(" Settings ", ribbon_active, ribbon_focus);

    char themeval[32]; int p=0; const char *tn = theme_table[current_settings.theme].name;
    while (*tn && p < 20) themeval[p++] = *tn++;
    themeval[p++]=' '; themeval[p++]=' '; themeval[p++]='>'; themeval[p]=0;

    sw_draw_row(0, selected==0 && !ribbon_active, "Theme", themeval, 0, 0);
    sw_draw_row(1, selected==1 && !ribbon_active, "Resolution", res_names[current_settings.resolution], 0, 0);
    sw_draw_row(2, selected==2 && !ribbon_active, "Show clock", 0, 1, current_settings.show_clock);
    sw_draw_row(3, selected==3 && !ribbon_active, "Show help bar", 0, 1, current_settings.show_help_bar);
    sw_draw_row(4, selected==4 && !ribbon_active, "Save settings", "[ Enter ]", 0, 0);
    sw_draw_row(5, selected==5 && !ribbon_active, "Restore defaults", "[ Enter ]", 0, 0);
    sw_draw_row(6, selected==6 && !ribbon_active, "About AngelOS", "[ Enter ]", 0, 0);

    if (render_active()) {
        int cw=render_cell_width(), ch=render_cell_height();
        fb_draw_text((SW_X+3)*cw, (SW_Y+13)*ch+4, "Theme/Resolution open submenus. Checkboxes toggle on/off.", 0x6A727A, 0, 0);
        fb_draw_text((SW_X+3)*cw, (SW_Y+14)*ch+4, "Saved to /SETTINGS.CFG (auto on exit)", 0x6A727A, 0, 0);
        const char *hint = ribbon_active ? "ENTER: open menu   TAB/DOWN: back   ESC: exit" : (note ? note : "Arrows: select   Enter: change/open   TAB: menu   ESC: back");
        fb_fill_rect((SW_X+1)*cw, (SW_Y+SW_H-2)*ch, (SW_W-2)*cw, ch, 0xEEF1F4);
        fb_draw_text((SW_X+3)*cw, (SW_Y+SW_H-2)*ch+4, hint, 0x4A5158, 0, 0);
    } else {
        vga_set_color(COLOR_DGRAY, COLOR_WHITE);
        vga_puts_at(SW_X+3, SW_Y+14, "Saved to /SETTINGS.CFG (auto on exit)");
        vga_set_color(COLOR_BLACK, COLOR_WHITE);
        vga_puts_at(SW_X+3, SW_Y+17, note ? note : "Arrows: select   Enter: change/open   TAB: menu   ESC: back");
    }
}

static void sw_draw_resolution_menu(int sel) {
    if (render_active()) {
        int cw=render_cell_width(), ch=render_cell_height();
        int x=(SW_X+34)*cw, y=(SW_Y+5)*ch, w=24*cw, h=(SETTINGS_RES_COUNT+2)*ch;
        fb_fill_rect(x+4,y+4,w,h,0x101418);
        fb_fill_rect(x,y,w,h,0xF4F6F8);
        fb_draw_rect(x,y,w,h,0x9AA3AD);
        fb_fill_rect(x,y,w,ch,0xE6EAEE);
        fb_draw_text(x+10,y+4,"Resolution",0x1F2326,0,0);
        for (int i=0;i<SETTINGS_RES_COUNT;i++) {
            int yy = y + (i+1)*ch;
            int isSel = (i==sel);
            int isCur = (i==current_settings.resolution);
            if (isSel) fb_fill_rect(x+2, yy, w-4, ch, 0x3DAEE9);
            uint32_t fg = isSel ? 0xFFFFFF : 0x1F2326;
            fb_draw_rect(x+10, yy+4, 12, 12, isSel ? 0xFFFFFF : 0x6A727A);
            if (isCur) fb_fill_rect(x+13, yy+7, 6, 6, isSel ? 0xFFFFFF : 0x2D6CDF);
            fb_draw_text(x+30, yy+4, res_names[i], fg, 0, 0);
        }
        return;
    }
    int x = SW_X+34, y = SW_Y+5;
    for (int i=0;i<SETTINGS_RES_COUNT+2;i++) sw_fill_row_text(y+i, x, x+24, COLOR_BLACK, COLOR_WHITE);
    vga_set_color(COLOR_BLACK, COLOR_LGRAY);
    vga_puts_at(x+2, y, " Resolution ");
    for (int i=0;i<SETTINGS_RES_COUNT;i++) {
        int yy=y+1+i; int isSel=(i==sel);
        uint8_t fg=isSel?COLOR_WHITE:COLOR_BLACK, bgc=isSel?COLOR_BLUE:COLOR_WHITE;
        sw_fill_row_text(yy, x+1, x+23, fg, bgc);
        vga_set_color((vga_color_t)fg,(vga_color_t)bgc);
        vga_puts_at(x+2, yy, (i==current_settings.resolution)?"(*)":"( )");
        vga_puts_at(x+6, yy, res_names[i]);
    }
}

static int sw_resolution_submenu(void) {
    int sel = current_settings.resolution;
    for (;;) {
        sw_draw(1, 0, 0, 0);
        sw_draw_resolution_menu(sel);
        char key = keyboard_getchar();
        if (key == 27 || key == KEY_LEFT) return 0;
        if (key == KEY_UP) sel = (sel + SETTINGS_RES_COUNT - 1) % SETTINGS_RES_COUNT;
        else if (key == KEY_DOWN || key == '\t') sel = (sel + 1) % SETTINGS_RES_COUNT;
        else if (key == '\n' || key == '\r' || key == ' ' || key == KEY_RIGHT) {
            current_settings.resolution = (uint8_t)sel;
            render_apply_resolution(current_settings.resolution);
            return 1;
        }
    }
}

static void sw_draw_theme_menu(int sel) {
    if (render_active()) {
        int cw=render_cell_width(), ch=render_cell_height();
        int x=(SW_X+36)*cw, y=(SW_Y+4)*ch, w=18*cw, h=(SETTINGS_THEME_COUNT+2)*ch;
        fb_fill_rect(x+4,y+4,w,h,0x101418);
        fb_fill_rect(x,y,w,h,0xF4F6F8);
        fb_draw_rect(x,y,w,h,0x9AA3AD);
        fb_fill_rect(x,y,w,ch,0xE6EAEE);
        fb_draw_text(x+10,y+4,"Theme",0x1F2326,0,0);
        for (int i=0;i<SETTINGS_THEME_COUNT;i++) {
            int yy = y + (i+1)*ch;
            int isSel = (i==sel);
            int isCur = (i==current_settings.theme);
            if (isSel) fb_fill_rect(x+2, yy, w-4, ch, 0x3DAEE9);
            uint32_t fg = isSel ? 0xFFFFFF : 0x1F2326;
            /* radio indicator */
            fb_draw_rect(x+10, yy+4, 12, 12, isSel ? 0xFFFFFF : 0x6A727A);
            if (isCur) fb_fill_rect(x+13, yy+7, 6, 6, isSel ? 0xFFFFFF : 0x2D6CDF);
            fb_draw_text(x+30, yy+4, theme_table[i].name, fg, 0, 0);
        }
        return;
    }
    int x = SW_X+34, y = SW_Y+4;
    for (int i=0;i<SETTINGS_THEME_COUNT+2;i++) sw_fill_row_text(y+i, x, x+18, COLOR_BLACK, COLOR_WHITE);
    vga_set_color(COLOR_BLACK, COLOR_LGRAY);
    vga_puts_at(x+2, y, " Theme ");
    for (int i=0;i<SETTINGS_THEME_COUNT;i++) {
        int yy=y+1+i; int isSel=(i==sel);
        uint8_t fg=isSel?COLOR_WHITE:COLOR_BLACK, bgc=isSel?COLOR_BLUE:COLOR_WHITE;
        sw_fill_row_text(yy, x+1, x+17, fg, bgc);
        vga_set_color((vga_color_t)fg,(vga_color_t)bgc);
        vga_puts_at(x+2, yy, (i==current_settings.theme)?"(*)":"( )");
        vga_puts_at(x+6, yy, theme_table[i].name);
    }
}

static int sw_theme_submenu(void) {
    int sel = current_settings.theme;
    for (;;) {
        sw_draw(0, 0, 0, 0);
        char themeval[32]; int p=0; const char *tn = theme_table[current_settings.theme].name;
        while (*tn && p < 20) themeval[p++] = *tn++;
        themeval[p++]=' '; themeval[p++]=' '; themeval[p++]='>'; themeval[p]=0;
        sw_draw_row(0, 1, "Theme", themeval, 0, 0);
        sw_draw_theme_menu(sel);
        char key = keyboard_getchar();
        if (key == 27 || key == KEY_LEFT) return 0;
        if (key == KEY_UP) sel = (sel + SETTINGS_THEME_COUNT - 1) % SETTINGS_THEME_COUNT;
        else if (key == KEY_DOWN || key == '\t') sel = (sel + 1) % SETTINGS_THEME_COUNT;
        else if (key == '\n' || key == '\r' || key == ' ' || key == KEY_RIGHT) {
            current_settings.theme = (uint8_t)sel;
            uint8_t fg,bg; settings_theme_colors(current_settings.theme,&fg,&bg);
            vga_set_default_colors((vga_color_t)fg,(vga_color_t)bg);
            return 1;
        }
    }
}

static void sw_about(void) {
    if (render_active()) {
        int cw=render_cell_width(), ch=render_cell_height();
        fb_fill_rect(0,0,render_screen_width(),render_screen_height(),0x1E1E1E);
        int x=(SW_X+6)*cw, y=(SW_Y+2)*ch, w=52*cw, h=14*ch;
        fb_fill_rect(x+4,y+4,w,h,0x101418);
        fb_fill_rect(x,y,w,h,0xF4F6F8);
        fb_draw_rect(x,y,w,h,0x9AA3AD);
        fb_fill_rect(x,y,w,28,0x2D6CDF);
        fb_draw_text(x+10,y+6,"About AngelOS",0xFFFFFF,0,0);
        fb_draw_text(x+20,y+50,"AngelOS 0.05 (AG-0.05)",0x1F2326,0,0);
        fb_draw_text(x+20,y+74,"Kernel: Metro-OS v1.0 D34DR00M-2",0x4A5158,0,0);
        fb_draw_text(x+20,y+98,"Filesystem: AngelFS v6 / FAT32",0x4A5158,0,0);
        fb_draw_text(x+20,y+130,"Settings are stored in /SETTINGS.CFG",0x6A727A,0,0);
        fb_fill_rect(x+w-90,y+h-34,70,24,0x2D6CDF);
        fb_draw_text(x+w-72,y+h-28,"OK",0xFFFFFF,0,0);
        vga_set_transparent_bg(1); vga_set_color(COLOR_BLACK,COLOR_WHITE);
        for(int r=0;r<25;r++) for(int c=0;c<80;c++) vga_puts_at(c,r," ");
        vga_set_transparent_bg(0);
    } else {
        vga_set_color(COLOR_BLACK,COLOR_WHITE); vga_clear();
        ui_draw_window(SW_X+4, SW_Y+2, 56, 14, " About AngelOS ");
        vga_set_color(COLOR_BLACK,COLOR_WHITE);
        vga_puts_at(SW_X+8, SW_Y+5, "AngelOS 0.05 (AG-0.05)");
        vga_puts_at(SW_X+8, SW_Y+7, "Kernel: Metro-OS v1.0 D34DR00M-2");
        vga_puts_at(SW_X+8, SW_Y+9, "Filesystem: AngelFS v6 / FAT32");
        vga_puts_at(SW_X+8, SW_Y+13, "Press ESC to return");
    }
    for(;;){ char k=keyboard_getchar(); if(k==27||k=='\n'||k=='\r'||k==' ') break; }
}

static int sw_file_menu(const char **note) {
    int sel=0;
    for(;;){
        sw_draw(0,1,0,0);
        if (render_active()) {
            int cw=render_cell_width(), ch=render_cell_height();
            int x=(SW_X+2)*cw, y=(SW_Y+3)*ch+4, w=22*cw, h=3*ch;
            fb_fill_rect(x+4,y+4,w,h,0x101418);
            fb_fill_rect(x,y,w,h,0xF4F6F8);
            fb_draw_rect(x,y,w,h,0x9AA3AD);
            for(int i=0;i<2;i++){
                int yy=y+4+i*ch; uint32_t bg=(i==sel)?0x3DAEE9:0xF4F6F8; uint32_t fg=(i==sel)?0xFFFFFF:0x1F2326;
                fb_fill_rect(x+2,yy,w-4,ch,bg);
                fb_draw_text(x+10,yy+4, i==0?"Save settings":"Exit", fg,0,0);
            }
        } else {
            int x=SW_X+3, y=SW_Y+3;
            for(int i=0;i<4;i++) sw_fill_row_text(y+i,x,x+22,COLOR_BLACK,COLOR_WHITE);
            for(int i=0;i<2;i++){ uint8_t fg=(i==sel)?COLOR_WHITE:COLOR_BLACK; uint8_t bgc=(i==sel)?COLOR_BLUE:COLOR_WHITE;
                sw_fill_row_text(y+1+i,x+1,x+21,fg,bgc); vga_set_color((vga_color_t)fg,(vga_color_t)bgc); vga_puts_at(x+2,y+1+i,i==0?" Save settings ":" Exit "); }
        }
        char key=keyboard_getchar();
        if(key==27){ return 0; }
        if(key==KEY_UP||key==KEY_DOWN||key=='\t') sel = 1-sel;
        if(key=='\n'||key=='\r'||key==' ') {
            if(sel==0){ *note = settings_save()?"Settings saved":"Save failed"; return 0; }
            return 1;
        }
    }
}

static void sw_help_menu(void) {
    int sel=0;
    for(;;){
        sw_draw(0,1,1,0);
        if (render_active()) {
            int cw=render_cell_width(), ch=render_cell_height();
            int x=(SW_X+9)*cw, y=(SW_Y+3)*ch+4, w=22*cw, h=2*ch;
            fb_fill_rect(x+4,y+4,w,h,0x101418);
            fb_fill_rect(x,y,w,h,0xF4F6F8);
            fb_draw_rect(x,y,w,h,0x9AA3AD);
            uint32_t bg=0x3DAEE9, fg=0xFFFFFF;
            fb_fill_rect(x+2,y+4,w-4,ch,bg);
            fb_draw_text(x+10,y+8,"About AngelOS", fg,0,0);
            (void)sel;
        } else {
            int x=SW_X+10, y=SW_Y+3;
            for(int i=0;i<3;i++) sw_fill_row_text(y+i,x,x+22,COLOR_BLACK,COLOR_WHITE);
            sw_fill_row_text(y+1,x+1,x+21,COLOR_WHITE,COLOR_BLUE);
            vga_set_color(COLOR_WHITE,COLOR_BLUE); vga_puts_at(x+2,y+1," About AngelOS ");
        }
        char key=keyboard_getchar();
        if(key==27) return;
        if(key=='\n'||key=='\r'||key==' ') { sw_about(); return; }
    }
}

extern "C" void settings_open_gui(void) {
    settings_load();
    int selected=0; int ribbon_active=0; int ribbon_focus=0; const char *note=0; int dirty=0;
    for(;;){
        sw_draw(selected, ribbon_active, ribbon_focus, note);
        note=0;
        char key=keyboard_getchar();
        if(key==27){
            if(ribbon_active){ ribbon_active=0; continue; }
            if(dirty) settings_save();
            break;
        }
        if(ribbon_active){
            if(key==KEY_LEFT || key==KEY_RIGHT){ ribbon_focus = 1-ribbon_focus; continue; }
            if(key==KEY_DOWN||key=='\t'){ ribbon_active=0; continue; }
            if(key=='\n'||key=='\r'||key==' '){
                if (ribbon_focus==0) {
                    int want_exit=sw_file_menu(&note); ribbon_active=0; if(want_exit){ if(dirty) settings_save(); break; }
                } else {
                    sw_help_menu(); ribbon_active=0;
                }
                continue;
            }
            continue;
        }
        if(key==KEY_UP){ if(selected==0){ ribbon_active=1; ribbon_focus=0; } else selected--; }
        else if(key==KEY_DOWN){ selected=(selected+1)%7; }
        else if(key=='\t'){ ribbon_active=1; ribbon_focus=0; }
        else if(key=='\n'||key=='\r'||key==' '){
            if(selected==0){ if(sw_theme_submenu()) dirty=1; }
            else if(selected==1){ if(sw_resolution_submenu()) dirty=1; }
            else if(selected==2){ current_settings.show_clock = current_settings.show_clock?0:1; dirty=1; }
            else if(selected==3){ current_settings.show_help_bar = current_settings.show_help_bar?0:1; dirty=1; }
            else if(selected==4){ note = settings_save()?"Settings saved":"Save failed"; dirty=0; }
            else if(selected==5){ settings_defaults(); uint8_t fg,bg; settings_theme_colors(current_settings.theme,&fg,&bg); vga_set_default_colors((vga_color_t)fg,(vga_color_t)bg); render_apply_resolution(current_settings.resolution); dirty=1; note="Defaults restored"; }
            else { sw_about(); }
        } else if(key==KEY_LEFT||key==KEY_RIGHT){
            if(selected==0){ if(sw_theme_submenu()) dirty=1; }
            else if(selected==1){ if(sw_resolution_submenu()) dirty=1; }
            else if(selected==2){ current_settings.show_clock=!current_settings.show_clock; dirty=1; }
            else if(selected==3){ current_settings.show_help_bar=!current_settings.show_help_bar; dirty=1; }
        }
    }
    settings_load();
}
