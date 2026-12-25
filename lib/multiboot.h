#ifndef MULTIBOOT_H
#define MULTIBOOT_H

#include "types.h"

/* Multiboot2 (GRUB2) boot information.

   GRUB does not implement the Multiboot1 video flags, so the only way to
   get a linear framebuffer is a Multiboot2 header with a framebuffer tag;
   GRUB then sets the VBE mode and hands the kernel a tag list. */

#define MULTIBOOT2_BOOTLOADER_MAGIC 0x36D76289u
#define MULTIBOOT2_HEADER_MAGIC     0xE85250D6u

/* information tag types */
#define MULTIBOOT2_TAG_END              0u
#define MULTIBOOT2_TAG_CMDLINE          1u
#define MULTIBOOT2_TAG_BOOTLOADER_NAME  2u
#define MULTIBOOT2_TAG_MODULE           3u
#define MULTIBOOT2_TAG_BASIC_MEMINFO    4u
#define MULTIBOOT2_TAG_BOOTDEV          5u
#define MULTIBOOT2_TAG_MMAP             6u
#define MULTIBOOT2_TAG_VBE              7u
#define MULTIBOOT2_TAG_FRAMEBUFFER      8u
#define MULTIBOOT2_TAG_ELF_SECTIONS     9u
#define MULTIBOOT2_TAG_APM             10u

#define MULTIBOOT2_MEMORY_AVAILABLE 1u

#define MULTIBOOT_FRAMEBUFFER_TYPE_INDEXED 0u
#define MULTIBOOT_FRAMEBUFFER_TYPE_RGB     1u
#define MULTIBOOT_FRAMEBUFFER_TYPE_EGA     2u

typedef struct multiboot2_tag {
    uint32_t type;
    uint32_t size;
} multiboot2_tag_t;

typedef struct multiboot2_tag_basic_meminfo {
    uint32_t type;
    uint32_t size;
    uint32_t mem_lower;
    uint32_t mem_upper;
} multiboot2_tag_basic_meminfo_t;

typedef struct multiboot2_mmap_entry {
    uint64_t addr;
    uint64_t len;
    uint32_t type;
    uint32_t zero;
} multiboot2_mmap_entry_t;

typedef struct multiboot2_tag_mmap {
    uint32_t type;
    uint32_t size;
    uint32_t entry_size;
    uint32_t entry_version;
    /* multiboot2_mmap_entry_t entries[] follow */
} multiboot2_tag_mmap_t;

typedef struct multiboot2_tag_framebuffer {
    uint32_t type;
    uint32_t size;
    uint64_t framebuffer_addr;
    uint32_t framebuffer_pitch;
    uint32_t framebuffer_width;
    uint32_t framebuffer_height;
    uint8_t  framebuffer_bpp;
    uint8_t  framebuffer_type;
    uint16_t reserved;
    /* RGB channels (present when size >= 38): position first, then the
       mask size - the opposite order of Multiboot1. */
    uint8_t  red_position;
    uint8_t  red_mask_size;
    uint8_t  green_position;
    uint8_t  green_mask_size;
    uint8_t  blue_position;
    uint8_t  blue_mask_size;
} multiboot2_tag_framebuffer_t;

/* Tags start right after the 8 byte info header and are padded to 8 byte
   boundaries; a tag of type 0 terminates the list. */
static inline const multiboot2_tag_t *multiboot2_first_tag(const void *info) {
    return (const multiboot2_tag_t *)((const uint8_t *)info + 8);
}

static inline const multiboot2_tag_t *multiboot2_next_tag(const multiboot2_tag_t *tag) {
    uint32_t step = (tag->size + 7u) & ~7u;
    if (step < 8u) step = 8u;
    return (const multiboot2_tag_t *)((const uint8_t *)tag + step);
}

#endif
