BITS 32

; Multiboot2 header (GRUB2). GRUB does not implement the Multiboot1 video
; flags, so the VBE framebuffer can only be requested through a Multiboot2
; header tag.
section .multiboot
align 8
header_start:
    dd 0xE85250D6                  ; magic
    dd 0                           ; architecture: 32-bit i386
    dd header_end - header_start   ; header length
    dd -(0xE85250D6 + (header_end - header_start)) ; checksum

    ; preferred graphics mode (optional tag)
    dw 5                           ; tag: framebuffer
    dw 1                           ; flags: optional
    dd 20                          ; size
    dd 800                         ; width
    dd 600                         ; height
    dd 32                          ; depth
    dd 0                           ; padding: tags are 8-byte aligned

    dw 0                           ; tag: end
    dw 0
    dd 8
header_end:

section .bss
align 16
stack_bottom:
    resb 16384
stack_top:

section .text
global _start
extern kernel_main

_start:
    cli
    mov esp, stack_top

    ; Clear EFLAGS to a known state (helps real-hardware/PCem consistency)
    push dword 0
    popfd

    ; cdecl: kernel_main(uint32_t magic, void *mboot)
    push ebx                   ; multiboot info pointer
    push eax                   ; multiboot magic
    call kernel_main

.hang:
    cli
    hlt
    jmp .hang
