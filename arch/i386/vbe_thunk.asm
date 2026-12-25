BITS 32
global vbe_realmode_enter
global vbe_pm_resume_point
extern vbe_rm_gdtr
extern vbe_saved_cr0
extern vbe_saved_cr3
extern vbe_resume_esp
extern vbe_resume_eip
extern vbe_after_rm

vbe_realmode_enter:
    lgdt [vbe_rm_gdtr]
    jmp 0x18:to_real

BITS 16
to_real:
    mov ax, 0x20
    mov ds, ax
    mov es, ax
    mov ss, ax
    mov fs, ax
    mov gs, ax
    mov eax, cr0
    and eax, 0x7FFFFFFE      ; clear PG and PE
    mov cr0, eax
    xor eax, eax
    mov cr3, eax
    jmp 0x0000:0x7000

BITS 32
vbe_pm_resume_point:
    mov ax, 0x10
    mov ds, ax
    mov es, ax
    mov ss, ax
    mov fs, ax
    mov gs, ax
    mov eax, [vbe_saved_cr3]
    mov cr3, eax
    mov eax, [vbe_saved_cr0]
    mov cr0, eax
    mov esp, [vbe_resume_esp]
    mov eax, [vbe_resume_eip]
    jmp eax
