bits 32
section .text
global rsod_sound_beep

rsod_sound_beep:
    push ebp
    mov ebp, esp

    ; Configure PIT channel 2 for square wave mode
    mov al, 0xB6
    out 0x43, al

    ; Set divisor for ~600 Hz
    mov bx, 1988
    mov al, bl
    out 0x42, al
    mov al, bh
    out 0x42, al

    ; Enable speaker output
    in al, 0x61
    or al, 0x03
    out 0x61, al

    ; Long delay
    mov ecx, 420000
.rsod_delay:
    loop .rsod_delay

    ; Disable speaker output
    in al, 0x61
    and al, 0xFC
    out 0x61, al

    pop ebp
    ret
