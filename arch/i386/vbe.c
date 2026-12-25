#include "vbe.h"
#include "ports.h"
#include "../drivers/serial.h"

/*
 * Real-mode VBE BIOS thunk.
 * Works on real hardware (and QEMU) by temporarily leaving protected/paged mode.
 * BGA is preferred when available (handled in render.c); this is the fallback.
 */

typedef struct {
    uint16_t ax, bx, cx, dx, si, di, es, ds;
} __attribute__((packed)) rm_regs_t;

#define RM_REGS   ((volatile rm_regs_t *)0x00007E00u)
#define RM_CODE16 ((volatile uint8_t *)0x00007000u)
#define RM_STUB32 ((volatile uint8_t *)0x00007D00u)
#define VBE_INFO  ((volatile uint8_t *)0x00000500u)
#define VBE_MODE  ((volatile uint8_t *)0x00000600u)

extern void vbe_realmode_enter(void);
extern void vbe_pm_resume_point(void);
extern struct { uint16_t limit; uint32_t base; } __attribute__((packed)) gdt_ptr;

struct { uint16_t limit; uint32_t base; } __attribute__((packed)) vbe_rm_gdtr;
uint32_t vbe_saved_cr0;
uint32_t vbe_saved_cr3;
uint32_t vbe_resume_esp;
uint32_t vbe_resume_eip;

static uint64_t vbe_rm_gdt[5];

static void set_gdt_entry(int i, uint32_t base, uint32_t limit, uint8_t access, uint8_t flags) {
    uint64_t e = 0;
    e |= (limit & 0xFFFFull);
    e |= ((uint64_t)(base & 0xFFFFFFu)) << 16;
    e |= ((uint64_t)access) << 40;
    e |= ((uint64_t)((limit >> 16) & 0xFu)) << 48;
    e |= ((uint64_t)(flags & 0xFu)) << 52;
    e |= ((uint64_t)((base >> 24) & 0xFFu)) << 56;
    vbe_rm_gdt[i] = e;
}

/* 16-bit blob at 0x7000: loads regs from 0x7E00, int 10h, stores regs, enters PM, jmps to 0x7D00 */
static const uint8_t blob16[] = {
    0xFA,                         /* cli */
    0x31,0xC0,                    /* xor ax,ax */
    0x8E,0xD8,                    /* mov ds,ax */
    0x8E,0xD0,                    /* mov ss,ax */
    0xBC,0x00,0x7B,              /* mov sp,0x7B00 */
    0xBD,0x00,0x7E,              /* mov bp,0x7E00 */
    0x8B,0x46,0x00,              /* mov ax,[bp+0] */
    0x8B,0x5E,0x02,              /* mov bx,[bp+2] */
    0x8B,0x4E,0x04,              /* mov cx,[bp+4] */
    0x8B,0x56,0x06,              /* mov dx,[bp+6] */
    0x8B,0x76,0x08,              /* mov si,[bp+8] */
    0x8B,0x7E,0x0A,              /* mov di,[bp+10] */
    0xFF,0x76,0x0C,              /* push word [bp+12] */
    0x07,                         /* pop es */
    0xCD,0x10,                    /* int 0x10 */
    0xBD,0x00,0x7E,              /* mov bp,0x7E00 */
    0x89,0x46,0x00,              /* mov [bp+0],ax */
    0x89,0x5E,0x02,              /* mov [bp+2],bx */
    0x89,0x4E,0x04,              /* mov [bp+4],cx */
    0x89,0x56,0x06,              /* mov [bp+6],dx */
    0x89,0x76,0x08,              /* mov [bp+8],si */
    0x89,0x7E,0x0A,              /* mov [bp+10],di */
    0x8C,0xC0,                    /* mov ax,es */
    0x89,0x46,0x0C,              /* mov [bp+12],ax */
    /* back to protected mode */
    0x0F,0x20,0xC0,              /* mov eax,cr0 */
    0x66,0x83,0xC8,0x01,         /* or eax,1 */
    0x0F,0x22,0xC0,              /* mov cr0,eax */
    0x66,0xEA,                    /* ljmp 0x08:0x00007D00 */
    0x00,0x7D,0x00,0x00,
    0x08,0x00
};

/* 32-bit stub at 0x7D00: jump to vbe_pm_resume_point (patched) */
static const uint8_t stub32[] = {
    0xEA,                         /* jmp far */
    0x00,0x00,0x00,0x00,         /* offset patched */
    0x08,0x00
};

static void bios_int10(rm_regs_t *r) {
    /* setup rm GDT */
    vbe_rm_gdt[0] = 0;
    set_gdt_entry(1, 0, 0xFFFFF, 0x9A, 0xC); /* 32 code */
    set_gdt_entry(2, 0, 0xFFFFF, 0x92, 0xC); /* 32 data */
    set_gdt_entry(3, 0, 0x0FFFF, 0x9A, 0x0); /* 16 code */
    set_gdt_entry(4, 0, 0x0FFFF, 0x92, 0x0); /* 16 data */
    vbe_rm_gdtr.limit = sizeof(vbe_rm_gdt) - 1;
    vbe_rm_gdtr.base = (uint32_t)&vbe_rm_gdt[0];

    /* copy blobs */
    for (uint32_t i = 0; i < sizeof(blob16); i++) RM_CODE16[i] = blob16[i];
    for (uint32_t i = 0; i < sizeof(stub32); i++) RM_STUB32[i] = stub32[i];

    /* patch stub to vbe_pm_resume_point */
    uint32_t resume = (uint32_t)&vbe_pm_resume_point;
    RM_STUB32[1] = (uint8_t)(resume & 0xFF);
    RM_STUB32[2] = (uint8_t)((resume >> 8) & 0xFF);
    RM_STUB32[3] = (uint8_t)((resume >> 16) & 0xFF);
    RM_STUB32[4] = (uint8_t)((resume >> 24) & 0xFF);

    RM_REGS->ax = r->ax; RM_REGS->bx = r->bx; RM_REGS->cx = r->cx; RM_REGS->dx = r->dx;
    RM_REGS->si = r->si; RM_REGS->di = r->di; RM_REGS->es = r->es; RM_REGS->ds = r->ds;

    __asm__ volatile("mov %%cr0, %0" : "=r"(vbe_saved_cr0));
    __asm__ volatile("mov %%cr3, %0" : "=r"(vbe_saved_cr3));
    __asm__ volatile("mov %%esp, %0" : "=r"(vbe_resume_esp));
    vbe_resume_eip = (uint32_t)&&after;

    __asm__ volatile("cli");
    vbe_realmode_enter();
after:
    /* reload kernel GDT */
    __asm__ volatile("lgdt %0" :: "m"(gdt_ptr));
    __asm__ volatile("sti");

    r->ax = RM_REGS->ax; r->bx = RM_REGS->bx; r->cx = RM_REGS->cx; r->dx = RM_REGS->dx;
    r->si = RM_REGS->si; r->di = RM_REGS->di; r->es = RM_REGS->es; r->ds = RM_REGS->ds;
}

static uint16_t rd16(uint32_t addr) { return *(volatile uint16_t*)addr; }
static uint32_t rd32(uint32_t addr) { return *(volatile uint32_t*)addr; }
static void wr8(uint32_t addr, uint8_t v) { *(volatile uint8_t*)addr = v; }
static uint8_t rd8(uint32_t addr) { return *(volatile uint8_t*)addr; }

int vbe_hw_set_mode(uint16_t width, uint16_t height, uint16_t bpp, uint32_t *out_phys, uint32_t *out_pitch) {
    rm_regs_t r;
    for (int i=0;i<512;i++) wr8(0x500+i,0);
    /* "VBE2" signature */
    wr8(0x500,'V'); wr8(0x501,'B'); wr8(0x502,'E'); wr8(0x503,'2');
    r.ax=0x4F00; r.bx=0; r.cx=0; r.dx=0; r.si=0; r.di=0x0500; r.es=0x0000; r.ds=0;
    bios_int10(&r);
    if (r.ax != 0x004F) {
        serial_puts("[vbe] 4F00 failed\n");
        return 0;
    }
    uint32_t modes_ptr = rd32(0x50E);
    uint32_t modes_addr = ((modes_ptr >> 16) << 4) + (modes_ptr & 0xFFFF);

    /* scan modes */
    for (int i=0; i < 256; i++) {
        uint16_t mode = rd16(modes_addr + (uint32_t)i*2);
        if (mode == 0xFFFF) break;
        for (int j=0;j<256;j++) wr8(0x600+j,0);
        r.ax=0x4F01; r.bx=0; r.cx=mode; r.dx=0; r.si=0; r.di=0x0600; r.es=0; r.ds=0;
        bios_int10(&r);
        if (r.ax != 0x004F) continue;
        uint16_t attrs = rd16(0x600);
        if (!(attrs & 0x1) || !(attrs & 0x10) || !(attrs & 0x80)) continue;
        uint16_t pitch = rd16(0x610);
        uint16_t w = rd16(0x612);
        uint16_t h = rd16(0x614);
        uint8_t bbp = rd8(0x619);
        uint8_t mem_model = rd8(0x61B);
        uint32_t phys = rd32(0x628);
        if (w == width && h == height && bbp == bpp && mem_model == 6 && phys) {
            r.ax=0x4F02; r.bx=(uint16_t)(mode | 0x4000); r.cx=0; r.dx=0; r.si=0; r.di=0; r.es=0; r.ds=0;
            bios_int10(&r);
            if (r.ax != 0x004F) continue;
            if (out_phys) *out_phys = phys;
            if (out_pitch) *out_pitch = pitch;
            serial_puts("[vbe] mode set\n");
            return 1;
        }
    }
    serial_puts("[vbe] no matching mode\n");
    return 0;
}
