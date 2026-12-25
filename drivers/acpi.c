#include "acpi.h"
#include "../arch/i386/ports.h"
#include "../arch/i386/paging.h"
#include "../utils/log.h"
#include "../utils/string.h"

typedef struct {
    char     signature[8];
    uint8_t  checksum;
    char     oem[6];
    uint8_t  revision;
    uint32_t rsdt_address;
    /* ACPI 2.0+ */
    uint32_t length;
    uint64_t xsdt_address;
    uint8_t  ext_checksum;
    uint8_t  reserved[3];
} __attribute__((packed)) acpi_rsdp_t;

typedef struct {
    char     signature[4];
    uint32_t length;
    uint8_t  revision;
    uint8_t  checksum;
    char     oem[6];
    char     oem_table[8];
    uint32_t oem_revision;
    uint32_t creator_id;
    uint32_t creator_revision;
} __attribute__((packed)) acpi_sdt_header_t;

typedef struct {
    acpi_sdt_header_t header;
    uint32_t firmware_ctrl;
    uint32_t dsdt;
    uint8_t  reserved1;
    uint8_t  preferred_pm_profile;
    uint16_t sci_int;
    uint32_t smi_cmd;
    uint8_t  acpi_enable;
    uint8_t  acpi_disable;
    uint8_t  s4bios_req;
    uint8_t  pstate_cnt;
    uint32_t pm1a_evt_blk;
    uint32_t pm1b_evt_blk;
    uint32_t pm1a_cnt_blk;
    uint32_t pm1b_cnt_blk;
    uint32_t pm2_cnt_blk;
    uint32_t pm_tmr_blk;
    uint32_t gpe0_blk;
    uint32_t gpe1_blk;
    uint8_t  pm1_evt_len;
    uint8_t  pm1_cnt_len;
    uint8_t  pm2_cnt_len;
    uint8_t  pm_tmr_len;
    uint8_t  gpe0_blk_len;
    uint8_t  gpe1_blk_len;
    uint8_t  gpe1_base;
    uint8_t  cst_cnt;
    uint16_t p_lvl2_lat;
    uint16_t p_lvl3_lat;
    uint16_t flush_size;
    uint16_t flush_stride;
    uint8_t  duty_offset;
    uint8_t  duty_width;
    uint8_t  day_alrm;
    uint8_t  mon_alrm;
    uint8_t  century;
    uint16_t iapc_boot_arch;
    uint8_t  reserved2;
    uint32_t flags;
    /* reset reg + value + more fields exist in later revisions; read defensively */
    uint8_t  reset_reg[12];
    uint8_t  reset_value;
    uint8_t  reserved3[3];
    uint64_t x_firmware_ctrl;
    uint64_t x_dsdt;
} __attribute__((packed)) acpi_fadt_t;

typedef struct {
    uint8_t  address_space;
    uint8_t  bit_width;
    uint8_t  bit_offset;
    uint8_t  access_size;
    uint64_t address;
} __attribute__((packed)) acpi_gas_t;

static acpi_info_t acpi_state;
static int acpi_has_s5 = 0;

static uint8_t checksum8(const void *p, uint32_t len) {
    const uint8_t *b = (const uint8_t *)p;
    uint8_t sum = 0;
    for (uint32_t i = 0; i < len; i++) sum = (uint8_t)(sum + b[i]);
    return sum;
}

static int sig_eq(const char *a, const char *b, uint32_t n) {
    for (uint32_t i = 0; i < n; i++) if (a[i] != b[i]) return 0;
    return 1;
}

static acpi_rsdp_t *scan_rsdp_range(uint32_t start, uint32_t end) {
    for (uint32_t addr = start; addr + sizeof(acpi_rsdp_t) <= end; addr += 16) {
        const char *sig = (const char *)(unsigned long)addr;
        if (!sig_eq(sig, "RSD PTR ", 8)) continue;
        acpi_rsdp_t *rsdp = (acpi_rsdp_t *)(unsigned long)addr;
        uint32_t len = (rsdp->revision >= 2 && rsdp->length >= 20) ? rsdp->length : 20;
        if (checksum8(rsdp, len) == 0) return rsdp;
    }
    return (acpi_rsdp_t *)0;
}

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Warray-bounds"
static acpi_rsdp_t *find_rsdp(void) {
    /* EBDA pointer at BDA 0x40E (segment) */
    uint16_t ebda_seg = *(volatile uint16_t *)(unsigned long)0x40E;
    uint32_t ebda = ((uint32_t)ebda_seg) << 4;
    if (ebda >= 0x80000 && ebda < 0xA0000) {
        acpi_rsdp_t *r = scan_rsdp_range(ebda, ebda + 1024);
        if (r) return r;
    }
    return scan_rsdp_range(0xE0000, 0x100000);
}
#pragma GCC diagnostic pop

static int ensure_mapped(uint32_t addr, uint32_t len) {
    if (addr == 0) return 0;
    uint32_t end = addr + len;
    if (end < addr) return 0;
    for (uint32_t p = addr & 0xFFFFF000u; p < end; p += 0x1000u) {
        /* identity-map if not already mapped; paging_map_page is safe for identity use */
        if (!paging_map_page(p, p)) return 0;
        if (p > 0xFFFFE000u) break;
    }
    return 1;
}

static acpi_sdt_header_t *map_sdt(uint32_t addr) {
    if (addr == 0) return (acpi_sdt_header_t *)0;
    if (!ensure_mapped(addr, sizeof(acpi_sdt_header_t))) return (acpi_sdt_header_t *)0;
    acpi_sdt_header_t *h = (acpi_sdt_header_t *)(unsigned long)addr;
    if (h->length < sizeof(acpi_sdt_header_t) || h->length > 0x100000u) return (acpi_sdt_header_t *)0;
    if (!ensure_mapped(addr, h->length)) return (acpi_sdt_header_t *)0;
    if (checksum8(h, h->length) != 0) return (acpi_sdt_header_t *)0;
    return h;
}

static int parse_s5(const acpi_sdt_header_t *dsdt) {
    if (!dsdt || dsdt->length <= sizeof(acpi_sdt_header_t)) return 0;
    const uint8_t *p = (const uint8_t *)dsdt + sizeof(acpi_sdt_header_t);
    uint32_t len = dsdt->length - sizeof(acpi_sdt_header_t);
    for (uint32_t i = 0; i + 5 <= len; i++) {
        if (!(p[i] == '_' && p[i+1] == 'S' && p[i+2] == '5' && p[i+3] == '_')) continue;
        /* Expect: _S5_ pkglen pkg opcode byte... */
        uint32_t j = i + 4;
        if (j >= len) break;
        if (p[j] != 0x12) continue; /* PackageOp */
        j++;
        /* skip pkg length (1-4 bytes encoded) */
        uint8_t b = p[j++];
        uint8_t count = b >> 6;
        (void)count;
        for (uint8_t k = 0; k < count && j < len; k++) j++;
        if (j >= len) break;
        /* num elements */
        j++; /* skip element count byte */
        if (j >= len) break;
        /* SLP_TYPa */
        if (p[j] == 0x0A) { j++; if (j < len) acpi_state.slp_typa = (uint16_t)(p[j++] & 0x7); }
        else if (p[j] == 0x00) { acpi_state.slp_typa = 0; j++; }
        else { acpi_state.slp_typa = 0; j++; }
        if (j >= len) break;
        /* SLP_TYPb */
        if (p[j] == 0x0A) { j++; if (j < len) acpi_state.slp_typb = (uint16_t)(p[j++] & 0x7); }
        else if (p[j] == 0x00) { acpi_state.slp_typb = 0; j++; }
        else { acpi_state.slp_typb = 0; }
        return 1;
    }
    return 0;
}

static void enable_acpi(void) {
    if (acpi_state.smi_cmd == 0 || acpi_state.acpi_enable == 0) return;
    /* if PM1a control block exists and ACPI not enabled, send enable */
    if (acpi_state.pm1a_control == 0) return;
    uint16_t pm1a = (uint16_t)acpi_state.pm1a_control;
    uint16_t v = inw(pm1a);
    if (v & 1) return; /* SCI_EN already set */
    outb((uint16_t)acpi_state.smi_cmd, acpi_state.acpi_enable);
    for (int i = 0; i < 100000; i++) {
        if (inw(pm1a) & 1) return;
    }
}

void acpi_init(void) {
    memset(&acpi_state, 0, sizeof(acpi_state));
    acpi_state.status = ACPI_STATUS_UNAVAILABLE;

    acpi_rsdp_t *rsdp = find_rsdp();
    if (!rsdp) {
        log_info("ACPI: RSDP not found");
        return;
    }

    acpi_state.rsdp_addr = (uint32_t)(unsigned long)rsdp;
    acpi_state.revision = rsdp->revision;

    uint32_t rsdt_addr = rsdp->rsdt_address;
    acpi_sdt_header_t *rsdt = map_sdt(rsdt_addr);
    if (!rsdt) { log_info("ACPI: RSDT unavailable"); return; }
    if (!sig_eq(rsdt->signature, "RSDT", 4)) {
        log_info("ACPI: RSDT signature bad");
        return;
    }
    acpi_state.rsdt_addr = rsdt_addr;

    uint32_t entries = (rsdt->length - sizeof(acpi_sdt_header_t)) / 4;
    uint32_t *table = (uint32_t *)((uint8_t *)rsdt + sizeof(acpi_sdt_header_t));
    acpi_fadt_t *fadt = (acpi_fadt_t *)0;

    for (uint32_t i = 0; i < entries; i++) {
        uint32_t addr = table[i];
        acpi_sdt_header_t *h = map_sdt(addr);
        if (!h) continue;
        if (sig_eq(h->signature, "FACP", 4)) {
            fadt = (acpi_fadt_t *)h;
            acpi_state.fadt_addr = addr;
            break;
        }
    }

    if (!fadt) {
        log_info("ACPI: FADT not found");
        acpi_state.status = ACPI_STATUS_PRESENT; /* RSDP/RSDT existed */
        return;
    }

    acpi_state.pm1a_control = fadt->pm1a_cnt_blk;
    acpi_state.pm1b_control = fadt->pm1b_cnt_blk;
    acpi_state.smi_cmd = fadt->smi_cmd;
    acpi_state.acpi_enable = fadt->acpi_enable;
    acpi_state.acpi_disable = fadt->acpi_disable;
    acpi_state.boot_arch = fadt->iapc_boot_arch;
    acpi_state.flags = fadt->flags;

    uint32_t dsdt_addr = fadt->dsdt;
    acpi_state.dsdt_addr = dsdt_addr;
    acpi_sdt_header_t *dsdt = map_sdt(dsdt_addr);
    if (dsdt && sig_eq(dsdt->signature, "DSDT", 4)) {
        acpi_has_s5 = parse_s5(dsdt);
    }

    acpi_state.status = ACPI_STATUS_PRESENT;
    log_info("ACPI: initialized");
    if (acpi_has_s5) log_info("ACPI: S5 found");

    enable_acpi();
}

acpi_info_t acpi_get_info(void) { return acpi_state; }
int acpi_is_available(void) { return acpi_state.status == ACPI_STATUS_PRESENT; }
int acpi_can_shutdown(void) { return acpi_is_available() && acpi_state.pm1a_control != 0 && acpi_has_s5; }

int acpi_shutdown(void) {
    if (!acpi_can_shutdown()) return 0;
    enable_acpi();
    uint16_t val_a = (uint16_t)((acpi_state.slp_typa << 10) | (1 << 13)); /* SLP_EN */
    outw((uint16_t)acpi_state.pm1a_control, val_a);
    if (acpi_state.pm1b_control) {
        uint16_t val_b = (uint16_t)((acpi_state.slp_typb << 10) | (1 << 13));
        outw((uint16_t)acpi_state.pm1b_control, val_b);
    }
    return 1;
}

int acpi_reboot(void) {
    if (!acpi_is_available()) return 0;
    /* Try ACPI reset register if present (FADT revision >= 2) */
    acpi_fadt_t *fadt = (acpi_fadt_t *)(unsigned long)acpi_state.fadt_addr;
    if (fadt && acpi_state.fadt_addr >= 0x1000 && acpi_state.fadt_addr < 0x07F00000u) {
        if (fadt->header.revision >= 2 && fadt->header.length >= 129) {
            acpi_gas_t *rr = (acpi_gas_t *)fadt->reset_reg;
            if (rr->address != 0 && (fadt->flags & (1u << 10))) { /* RESET_REG_SUP */
                if (rr->address_space == 1) { /* System I/O */
                    outb((uint16_t)rr->address, fadt->reset_value);
                    return 1;
                }
                if (rr->address_space == 0) { /* System Memory */
                    if ((uint32_t)rr->address < 0x07F00000u) {
                        volatile uint8_t *p = (volatile uint8_t *)(unsigned long)(uint32_t)rr->address;
                        *p = fadt->reset_value;
                        return 1;
                    }
                }
            }
        }
    }
    /* Fallback: keyboard controller reset */
    outb(0x64, 0xFE);
    return 1;
}
