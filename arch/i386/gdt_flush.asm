bits 32

global gdt_flush
global tss_flush
extern gdt_ptr

section .text

gdt_flush:
    mov eax, [esp+4]
    lgdt [eax]
    mov ax, 0x10
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax
    mov ss, ax
    jmp 0x08:.flush
.flush:
    ret

; Loads the Task Register with the TSS selector. Without this the CPU has no
; kernel stack to switch to when a ring 3 task traps into the kernel.
tss_flush:
    mov ax, 0x28
    ltr ax
    ret
