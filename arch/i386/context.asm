bits 32

section .text
global context_switch

; void context_switch(uint32_t *previous_esp, uint32_t next_esp)
context_switch:
    pushfd
    push ebp
    push ebx
    push esi
    push edi

    mov eax, [esp + 24]        ; previous_esp
    mov [eax], esp             ; ذخیره استک تسک قبلی

    mov edx, [esp + 28]        ; next_esp را در edx می‌ریزیم تا با تغییر esp از دست نرود
    mov esp, edx               ; تغییر استک به تسک جدید

    pop edi
    pop esi
    pop ebx
    pop ebp
    popfd
    ret