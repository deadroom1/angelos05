bits 32
section .text
global boot_sound_beep

boot_sound_beep:
    push ebp
    mov ebp, esp

    ; Configure PIT channel 2 for square wave mode
    mov al, 0xB6
    out 0x43, al

    ; Set divisor for ~1200 Hz
    mov bx, 994
    mov al, bl
    out 0x42, al
    mov al, bh
    out 0x42, al

    ; Enable speaker output
    in al, 0x61
    or al, 0x03
    out 0x61, al

    ; Short delay
    mov ecx, 90000
.beep_delay:
    loop .beep_delay

    ; Disable speaker output
    in al, 0x61
    and al, 0xFC
    out 0x61, al

    pop ebp
    ret
