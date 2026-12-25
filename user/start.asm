bits 32

; Entry stub for ring 3 programs.
;
; The kernel starts a program with this stack layout:
;     esp -> [argc][argv0][argv1]...[NULL][argument strings]
; so argc/argv are handed to main() and its return value becomes the exit code.

global _start
extern main

section .entry

SYS_EXIT equ 7

_start:
    mov eax, [esp]          ; argc
    lea ebx, [esp + 4]      ; argv
    push ebx
    push eax
    call main
    add esp, 8

    mov ebx, eax            ; exit code
    mov eax, SYS_EXIT
    int 0x80

.hang:
    jmp .hang               ; SYS_EXIT never returns
