#ifndef APPS_SETTING_HPP
#define APPS_SETTING_HPP

#include "../../lib/types.h"

#ifdef __cplusplus
extern "C" {
#endif

#define SETTINGS_THEME_COUNT 4
#define SETTINGS_RES_COUNT   3

typedef struct {
    uint8_t theme;          /* < SETTINGS_THEME_COUNT */
    uint8_t show_clock;     /* draw the clock on the desktop status bar */
    uint8_t show_help_bar;  /* draw the desktop key hints */
    uint8_t resolution;     /* 0=1024x768(native), 1=800x600(demo), 2=1280x720(demo) */
} angelos_settings_t;

/* Live settings. The desktop reads this struct every time it repaints. */
const angelos_settings_t *settings_get(void);

/* Returns the desktop foreground and background colors for a theme. */
void settings_theme_colors(uint8_t theme, uint8_t *foreground, uint8_t *background);

void settings_defaults(void);

/* Reads /SETTINGS.CFG when AngelFS is available; falls back to defaults. */
void settings_load(void);

/* Writes /SETTINGS.CFG. Returns 1 on success. */
int settings_save(void);

/* Opens the framebuffer GUI settings window. */
void settings_open_gui(void);

#ifdef __cplusplus
}
#endif

#endif
