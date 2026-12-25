#ifndef ACPI_H
#define ACPI_H

#include "../lib/types.h"

typedef enum {
    ACPI_STATUS_NONE = 0,
    ACPI_STATUS_PRESENT,
    ACPI_STATUS_UNAVAILABLE
} acpi_status_t;

typedef struct {
    acpi_status_t status;
    uint32_t revision;
    uint32_t rsdp_addr;
    uint32_t rsdt_addr;
    uint32_t fadt_addr;
    uint32_t dsdt_addr;
    uint32_t pm1a_control;
    uint32_t pm1b_control;
    uint32_t smi_cmd;
    uint8_t  acpi_enable;
    uint8_t  acpi_disable;
    uint16_t slp_typa;
    uint16_t slp_typb;
    uint16_t boot_arch;
    uint32_t flags;
} acpi_info_t;

void acpi_init(void);
acpi_info_t acpi_get_info(void);
int acpi_is_available(void);
int acpi_can_shutdown(void);
int acpi_shutdown(void);
int acpi_reboot(void);

#endif
