#include "libgui.h"

int main(int argc, char **argv) {
    (void)argc;
    (void)argv;

    // simple window settings
    gui_clear(GUI_BLUE, GUI_WHITE);
    gui_window(10, 5, 60, 25, " Test Settings ");
    gui_text(15, 8, "HEllo From Settings!", GUI_BLACK, GUI_WHITE);
    gui_text(15, 10, "Press ESC to exit!", GUI_BLACK, GUI_WHITE);
    
    while (gui_key_read() != KEY_ESC) {
    }
    return 0;
}