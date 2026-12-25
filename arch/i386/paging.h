#ifndef ARCH_I386_PAGING_H
#define ARCH_I386_PAGING_H

#include "../../lib/types.h"
#include "../../lib/multiboot.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Identity maps every usable byte the bootloader reported and then switches
   paging on. Physical addresses equal virtual addresses, so nothing has to be
   relocated. Pass NULL to fall back to a small default map. */
void paging_init(const void *mboot);

/* Maps a single 4 KiB page. Both addresses are rounded down to a frame.
   Returns 1 on success, 0 when the page table budget is exhausted. */
int paging_map_page(uint32_t virtual_address, uint32_t physical_address);

int paging_unmap_page(uint32_t virtual_address);
int paging_is_mapped(uint32_t virtual_address);

/* How much identity-mapped memory paging_init() installed, in MiB. */
uint32_t paging_mapped_mb(void);

/* 1 once paging_init() switched CR0.PG on. */
int paging_is_on(void);

/* Writes and reads a word at 16 MiB, which lies outside the 4 MiB the kernel
   used to have mapped. Returns 1 when the memory is reachable. */
int paging_selftest(uint32_t *probed_address);

/* ── user address spaces ─────────────────────────────── */

/* Where a user program's code and stack live. One page table covers the whole
   4 MiB span; the stack sits at the very top so a program cannot grow into it. */
#define PAGING_USER_BASE  0x40000000u
#define PAGING_USER_STACK 0x40400000u

/* Builds a directory that mirrors the kernel's mappings and owns one user
   page table. Returns the physical address, or 0 when the pool is exhausted. */
uint32_t paging_create_user_directory(void);

int paging_map_user_page(uint32_t directory_physical, uint32_t virtual_address,
                         uint32_t physical_address, int writable);

void paging_switch_directory(uint32_t directory_physical);

uint32_t paging_kernel_directory(void);

/* Hands out a zeroed page-aligned frame for user code or stack. */
void *paging_alloc_user_frame(void);

/* آزادسازی فریم و دایرکتوری کاربر */
void paging_free_user_frame(void *frame);
void paging_free_user_directory(uint32_t directory_physical);


#ifdef __cplusplus
}
#endif

#endif
