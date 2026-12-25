#include "cpu.h"
#include "gdt.h"
#include "tss.h"
#include "../../utils/string.h"

/* ── CPUID detection (Pentium and newer) ───────────────────────────
 * Filled in by cpu_detect(); the static defaults describe a machine
 * with no CPUID at all (486 or older). */

static int cpuid_present = 0;
static char vendor[13] = {0};
static char brand[49] = {0};
static uint8_t family = 0;
static uint8_t model = 0;
static uint32_t features_edx = 0;

static void cpuid_query(uint32_t leaf, uint32_t *eax, uint32_t *ebx,
                        uint32_t *ecx, uint32_t *edx) {
    __asm__ volatile ("cpuid"
                      : "=a"(*eax), "=b"(*ebx), "=c"(*ecx), "=d"(*edx)
                      : "a"(leaf), "c"(0));
}

static void put_chars(char *dst, uint32_t value) {
    for (int i = 0; i < 4; i++) dst[i] = (char)((value >> (i * 8)) & 0xFF);
}

void cpu_detect(void) {
    cpuid_present = 0;
    vendor[0] = 0;
    brand[0] = 0;
    family = 0;
    model = 0;
    features_edx = 0;

    /* CPUID exists exactly when EFLAGS bit 21 (ID) can be toggled. */
    uint32_t original, modified;
    __asm__ volatile (
        "pushfl\n\t"
        "popl %0\n\t"
        "movl %0, %1\n\t"
        "xorl $0x200000, %1\n\t"
        "pushl %1\n\t"
        "popfl\n\t"
        "pushfl\n\t"
        "popl %1\n\t"
        : "=&r"(original), "=&r"(modified)
        :
        : "memory"
    );
    if (((original ^ modified) & 0x200000) == 0) return;

    uint32_t eax, ebx, ecx, edx;

    /* Leaf 0: highest basic leaf + vendor string (EBX EDX ECX). */
    cpuid_query(0, &eax, &ebx, &ecx, &edx);
    uint32_t max_leaf = eax;
    put_chars(vendor + 0, ebx);
    put_chars(vendor + 4, edx);
    put_chars(vendor + 8, ecx);
    vendor[12] = '\0';

    if (max_leaf >= 1) {
        cpuid_query(1, &eax, &ebx, &ecx, &edx);
        family = (uint8_t)((eax >> 8) & 0xF);
        model = (uint8_t)((eax >> 4) & 0xF);
        if (family == 0xF) {
            /* Family 15 and up encode the real family in the extended field. */
            family = (uint8_t)(family + ((eax >> 20) & 0xF));
        }
        features_edx = edx;
    }
    cpuid_present = 1;

    /* Brand string: extended leaves 0x80000002..4 (Pentium Pro and newer).
       On a Pentium the highest extended leaf is below that and we skip it. */
    cpuid_query(0x80000000, &eax, &ebx, &ecx, &edx);
    if (eax >= 0x80000004) {
        cpuid_query(0x80000002, &eax, &ebx, &ecx, &edx);
        put_chars(brand + 0, eax);
        put_chars(brand + 4, ebx);
        put_chars(brand + 8, ecx);
        put_chars(brand + 12, edx);
        cpuid_query(0x80000003, &eax, &ebx, &ecx, &edx);
        put_chars(brand + 16, eax);
        put_chars(brand + 20, ebx);
        put_chars(brand + 24, ecx);
        put_chars(brand + 28, edx);
        cpuid_query(0x80000004, &eax, &ebx, &ecx, &edx);
        put_chars(brand + 32, eax);
        put_chars(brand + 36, ebx);
        put_chars(brand + 40, ecx);
        put_chars(brand + 44, edx);
        brand[48] = '\0';

        /* Brand strings are space padded on the left. */
        int start = 0;
        while (brand[start] == ' ') start++;
        if (start > 0) {
            for (int i = 0; brand[start + i]; i++) brand[i] = brand[start + i];
            brand[strlen(brand)] = 0;
        }
    }
}

int cpu_has_cpuid(void) {
    return cpuid_present;
}

int cpu_vendor_supported(void) {
    /* Older CPUs (e.g. 486 on PCem) do not support CPUID. Allow boot. */
    if (!cpuid_present) return 1;

    if (strcmp(vendor, "GenuineIntel") == 0) return 1;
    if (strcmp(vendor, "AuthenticAMD") == 0) return 1;
    if (strcmp(vendor, "CyrixInstead") == 0) return 1;
    if (strcmp(vendor, "GenuineTMx86") == 0) return 1;
    if (strcmp(vendor, "VIA VIA VIA ") == 0) return 1;
    /* Unknown vendor: allow boot for emulator/hardware compatibility. */
    return 1;
}

int cpu_has_fpu(void) {
    return (features_edx & (1u << 0)) != 0;
}

int cpu_has_tsc(void) {
    return (features_edx & (1u << 4)) != 0;
}

uint8_t cpu_family(void) {
    return family;
}

uint8_t cpu_model(void) {
    return model;
}

uint32_t cpu_feature_edx(void) {
    return features_edx;
}

const char *cpu_vendor(void) {
    return vendor;
}

const char *cpu_brand(void) {
    return brand;
}

void cpu_init(void) {
    gdt_init();
    tss_init();
}

void cpu_halt(void) {
    __asm__ volatile ("cli; hlt");
}
