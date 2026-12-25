#include "keyboard.h"
#include "../interrupts/irq.h"
#include "acpi.h"
#include "../arch/i386/ports.h"
#include "../UI/includes/render.hpp"

#define KB_DATA    0x60
#define KB_STATUS  0x64

static int shift_pressed = 0;
static int ctrl_pressed = 0;
static int alt_pressed = 0;
static int extended_scancode = 0;
static char key_queue[128];
static uint8_t queue_head = 0;
static uint8_t queue_tail = 0;

static const char scancode_map[] = {
    0,   0,  '1','2','3','4','5','6','7','8','9','0','-','=', '\b',
    '\t','q','w','e','r','t','y','u','i','o','p','[',']','\n',
    0,  'a','s','d','f','g','h','j','k','l',';','\'','`',
    0,  '\\','z','x','c','v','b','n','m',',','.','/', 0,
    '*', 0, ' '
};


static void queue_key(char key) {
    /* head/tail are uint8_t, so they must be masked to the 128-byte ring.
       Without the mask the "full" test only triggers at 255 entries and the
       write runs off the end of key_queue, corrupting whatever follows it. */
    uint8_t next = (uint8_t)((queue_head + 1u) & 127u);
    if (next == queue_tail) return;
    key_queue[queue_head] = key;
    queue_head = next;
}

static void keyboard_reboot(void) {
    /* Try ACPI reboot, then keyboard controller reset, then triple-fault style halt loop. */
    acpi_reboot();
    outb(0x64, 0xFE);
    for (;;) { __asm__ volatile("hlt"); }
}

static void keyboard_irq_handler(void) {
    uint8_t sc = inb(KB_DATA);

    if (sc == 0xE0) {
        extended_scancode = 1;
        return;
    }
    if (extended_scancode) {
        extended_scancode = 0;
        if (sc & 0x80) return;
        if (sc == 0x48) queue_key(KEY_UP);
        else if (sc == 0x50) queue_key(KEY_DOWN);
        else if (sc == 0x4B) queue_key(KEY_LEFT);
        else if (sc == 0x4D) queue_key(KEY_RIGHT);
        else if (sc == 0x47) queue_key(KEY_HOME);
        else if (sc == 0x4F) queue_key(KEY_END);
        else if (sc == 0x53) {
            if (ctrl_pressed && alt_pressed) {
                keyboard_reboot();
                return;
            }
            queue_key(KEY_DELETE);
        }
        return;
    }

    if (sc == 0x2A || sc == 0x36) {
        shift_pressed = 1;
        return;
    }
    if (sc == 0xAA || sc == 0xB6) {
        shift_pressed = 0;
        return;
    }
    if (sc == 0x1D) {
        ctrl_pressed = 1;
        return;
    }
    if (sc == 0x9D) {
        ctrl_pressed = 0;
        return;
    }
    if (sc == 0x38) {
        alt_pressed = 1;
        return;
    }
    if (sc == 0xB8) {
        alt_pressed = 0;
        return;
    }
    if (sc & 0x80) return;
    if (sc == 0x01) {
        queue_key('\033');
        return;
    }

    if (sc < sizeof(scancode_map)) {
        char key = scancode_map[sc];
        if (ctrl_pressed) {
            /* Only Ctrl+S is meaningful; other combinations are swallowed so
               they never reach a text field. */
            if (key == 's' || key == 'S') queue_key(KEY_SAVE);
            return;
        }
        if (shift_pressed) {
            if (key >= 'a' && key <= 'z') key = (char)(key - 'a' + 'A');
            else {
                switch (key) {
                    case '1': key = '!'; break; case '2': key = '@'; break;
                    case '3': key = '#'; break; case '4': key = '$'; break;
                    case '5': key = '%'; break; case '6': key = '^'; break;
                    case '7': key = '&'; break; case '8': key = '*'; break;
                    case '9': key = '('; break; case '0': key = ')'; break;
                    case '-': key = '_'; break; case '=': key = '+'; break;
                    case '[': key = '{'; break; case ']': key = '}'; break;
                    case ';': key = ':'; break; case '\'': key = '"'; break;
                    case ',': key = '<'; break; case '.': key = '>'; break;
                    case '/': key = '?'; break; case '`': key = '~'; break;
                    case '\\': key = '|'; break; default: break;
                }
            }
        }
        if (key) queue_key(key);
    }
}

void keyboard_init(void) {
    shift_pressed = 0;
    ctrl_pressed = 0;
    alt_pressed = 0;
    extended_scancode = 0;
    queue_head = 0;
    queue_tail = 0;
    irq_install_handler(1, keyboard_irq_handler);
}

int keyboard_has_char(void) {
    /* Anything that redraws and then polls for a key gets its frame on
       screen here - this is the render trigger for the whole UI. */
    render_present_if_dirty();
    return queue_head != queue_tail;
}

char keyboard_getchar(void) {
    while (queue_head == queue_tail) {
        render_present_if_dirty();
        /* STI before HLT: if the caller had interrupts off, a plain HLT would
           never wake up again.  STI delays interrupt recognition until after
           the next instruction, so sti;hlt is race free. */
        __asm__ volatile("sti; hlt");
    }
    char key = key_queue[queue_tail];
    queue_tail = (uint8_t)((queue_tail + 1u) & 127u);
    return key;
}
