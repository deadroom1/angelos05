bits 32

global syscall_entry
extern syscall_dispatch

section .text

; Calling convention: eax=number, ebx=arg1, ecx=arg2, edx=arg3.
; Return value is placed in eax. Preserve all caller registers.
syscall_entry:
    cli
    cld
    pushad

    ; PUSHAD pushes in this order, so after it the stack looks like
    ; (lowest address first): EDI, ESI, EBP, original ESP, EBX, EDX, ECX, EAX.
    ;
    ; Save the caller's data segments and switch to kernel data selectors.
    ; The syscall runs with the user page directory loaded, so kernel globals
    ; are only reachable while DS/ES/FS/GS use the kernel selector.
    xor eax, eax
    mov ax, ds
    push eax
    mov ax, es
    push eax
    mov ax, fs
    push eax
    mov ax, gs
    push eax

    mov ax, 0x10              ; KERNEL_DATA_SELECTOR
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax

    ; Stack layout now (offsets from ESP):
    ;   0  GS   4  FS   8  ES   12 DS
    ;  16 EDI  20 ESI  24 EBP  28 original ESP
    ;  32 EBX (arg1)  36 EDX (arg3)  40 ECX (arg2)  44 EAX (number / result)
    mov eax, [esp + 44]       ; syscall number
    mov ebx, [esp + 32]       ; arg1
    mov ecx, [esp + 40]       ; arg2
    mov edx, [esp + 36]       ; arg3

    ; Push arguments for syscall_dispatch in reverse order (cdecl)
    push edx                  ; arg3
    push ecx                  ; arg2
    push ebx                  ; arg1
    push eax                  ; number

    call syscall_dispatch
    add esp, 16               ; clean up arguments

    ; Store return value back into the saved EAX slot so popad restores it
    mov [esp + 44], eax

    ; Restore the ring 3 data segments before returning to the caller.
    pop gs
    pop fs
    pop es
    pop ds
    popad
    iretd
