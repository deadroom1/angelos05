#include "fpu.h"
#include "cpu.h"

#define CR0_MP (1u << 1)   /* monitor coprocessor: wait for FNINIT etc.  */
#define CR0_EM (1u << 2)   /* emulate: x87 opcodes raise #NM             */
#define CR0_TS (1u << 3)   /* task switched: x87 opcodes raise #NM       */
#define CR0_NE (1u << 5)   /* native x87 errors (#MF) instead of IRQ13   */

static int fpu_available = 0;

static uint32_t read_cr0(void) {
    uint32_t value;
    __asm__ volatile ("mov %%cr0, %0" : "=r"(value));
    return value;
}

static void write_cr0(uint32_t value) {
    __asm__ volatile ("mov %0, %%cr0" : : "r"(value) : "memory");
}

void fpu_init(void) {
    uint32_t cr0 = read_cr0();

    if (!cpu_has_fpu()) {
        /* No x87 unit: make sure any stray x87 opcode faults with #NM
           instead of wedging the CPU on an unimplemented instruction. */
        cr0 |= CR0_EM | CR0_TS;
        cr0 &= ~CR0_MP;
        write_cr0(cr0);
        fpu_available = 0;
        return;
    }

    cr0 |= CR0_MP | CR0_NE;
    cr0 &= ~(CR0_EM | CR0_TS);
    write_cr0(cr0);

    /* FNINIT: control word 0x037F - all exceptions masked, 64-bit
       precision, round to nearest.  Set it explicitly as well so the
       state does not depend on whatever the BIOS left behind. */
    __asm__ volatile ("fninit");
    uint16_t control_word = 0x037F;
    __asm__ volatile ("fldcw %0" : : "m"(control_word));

    fpu_available = 1;
}

int fpu_present(void) {
    return fpu_available;
}
