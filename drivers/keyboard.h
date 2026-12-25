#ifndef KEYBOARD_H
#define KEYBOARD_H

#include "types.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Non-ASCII keys report values outside the printable range so callers can
   tell them apart from typed characters. */
#define KEY_UP     '\021'
#define KEY_DOWN   '\022'
#define KEY_LEFT   '\023'
#define KEY_RIGHT  '\024'
#define KEY_HOME   '\026'
#define KEY_END    '\027'
#define KEY_DELETE '\030'
#define KEY_SAVE   '\031'   /* Ctrl+S */

void keyboard_init(void);
int keyboard_has_char(void);
char keyboard_getchar(void);

#ifdef __cplusplus
}
#endif

#endif
