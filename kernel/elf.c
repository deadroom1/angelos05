#include "elf.h"
#include "../arch/i386/paging.h"
#include "../drivers/serial.h"
#include "../utils/string.h"

#define ELF_HEADER_BYTES   52u
#define ELF_PHDR_BYTES     32u
#define ELF_MAX_SEGMENTS   8u

#define EI_CLASS_32        1u
#define EI_DATA_LSB        1u
#define ET_EXEC            2u
#define EM_386             3u
#define PT_LOAD            1u
#define PF_WRITE           0x2u

#define PAGE_BYTES         4096u
#define PAGE_MASK          0xFFFFF000u

typedef struct {
    uint8_t  ident[16];
    uint16_t type;
    uint16_t machine;
    uint32_t version;
    uint32_t entry;
    uint32_t program_offset;
    uint32_t section_offset;
    uint32_t flags;
    uint16_t header_size;
    uint16_t program_entry_size;
    uint16_t program_count;
    uint16_t section_entry_size;
    uint16_t section_count;
    uint16_t section_names;
} elf32_header_t;

typedef struct {
    uint32_t type;
    uint32_t offset;
    uint32_t virtual_address;
    uint32_t physical_address;
    uint32_t file_size;
    uint32_t memory_size;
    uint32_t flags;
    uint32_t align;
} elf32_program_header_t;

static const uint32_t user_window_start = PAGING_USER_BASE;
static const uint32_t user_window_end = PAGING_USER_BASE + (1024u * PAGE_BYTES);

static int header_is_sane(const elf32_header_t *header, size_t image_size) {
    if (image_size < ELF_HEADER_BYTES) return 0;
    if (header->ident[0] != 0x7F || header->ident[1] != 'E' ||
        header->ident[2] != 'L' || header->ident[3] != 'F') return 0;
    if (header->ident[4] != EI_CLASS_32 || header->ident[5] != EI_DATA_LSB) return 0;
    if (header->type != ET_EXEC || header->machine != EM_386) return 0;
    if (header->program_entry_size != ELF_PHDR_BYTES) return 0;
    if (header->program_count == 0 || header->program_count > ELF_MAX_SEGMENTS) return 0;
    if (header->program_offset > image_size) return 0;
    if ((size_t)header->program_offset +
        (size_t)header->program_count * ELF_PHDR_BYTES > image_size) return 0;
    if (header->entry < user_window_start || header->entry >= user_window_end) return 0;
    return 1;
}

/* Maps one segment's bytes into the user directory.
   If a page is already mapped (e.g. overlapping segments), it reuses
   the existing frame instead of allocating a new one, so earlier
   segment data is preserved. */
static int map_segment(const uint8_t *image, size_t image_size,
                       const elf32_program_header_t *segment, uint32_t directory) {
    if (segment->memory_size == 0) return 1;
    if (segment->file_size > segment->memory_size) return 0;
    if (segment->file_size > image_size) return 0;
    if ((size_t)segment->offset + segment->file_size > image_size) return 0;

    uint32_t start = segment->virtual_address;
    uint32_t end = start + segment->memory_size;
    if (end < start) return 0;                       /* overflow */
    if (start < user_window_start || end > user_window_end) return 0;

    uint32_t copied_end = start + segment->file_size;
    int writable = (segment->flags & PF_WRITE) != 0;

    for (uint32_t page = start & PAGE_MASK; page < end; page += PAGE_BYTES) {
        /* بررسی کنید که آیا این صفحه قبلاً map شده است */
        uint32_t existing_frame = 0;
        int already_mapped = 0;
        
        /* با استفاده از paging_is_mapped و صفحه‌بندی دایرکتوری، ببینیم آیا این آدرس قبلاً map شده */
        {
            uint32_t directory_index = page / (PAGE_BYTES * 1024u);
            if (directory_index < 1024u) {
                uint32_t *dir_ptr = (uint32_t *)directory;
                if (dir_ptr[directory_index] & 0x1u) {
                    uint32_t *table = (uint32_t *)(dir_ptr[directory_index] & PAGE_MASK);
                    uint32_t table_index = (page / PAGE_BYTES) % 1024u;
                    if (table[table_index] & 0x1u) {
                        existing_frame = table[table_index] & PAGE_MASK;
                        already_mapped = 1;
                    }
                }
            }
        }

        void *frame;
        if (already_mapped) {
            frame = (void *)existing_frame;
        } else {
            frame = paging_alloc_user_frame();
            if (!frame) return 0;
        }

        uint32_t begin = page > start ? page : start;
        uint32_t finish = (page + PAGE_BYTES) < copied_end ? (page + PAGE_BYTES)
                                                           : copied_end;
        if (finish > begin) {
            memcpy((uint8_t *)frame + (begin - page),
                   image + segment->offset + (begin - start),
                   (size_t)(finish - begin));
        }

        if (!already_mapped) {
            if (!paging_map_user_page(directory, page, (uint32_t)frame, writable)) {
                return 0;
            }
        }
    }
    return 1;
}

uint32_t elf_load(const uint8_t *image, size_t image_size, uint32_t directory) {
    if (!image || !directory) return 0;

    const elf32_header_t *header = (const elf32_header_t *)image;
    if (!header_is_sane(header, image_size)) {
        serial_puts("[exec] not a loadable i386 ELF\n");
        return 0;
    }

    int loaded = 0;
    for (uint16_t index = 0; index < header->program_count; index++) {
        uint32_t offset = header->program_offset + (uint32_t)index * ELF_PHDR_BYTES;
        const elf32_program_header_t *segment =
            (const elf32_program_header_t *)(image + offset);

        if (segment->type != PT_LOAD) continue;
        if (!map_segment(image, image_size, segment, directory)) {
            serial_puts("[exec] segment rejected\n");
            return 0;
        }
        loaded++;
    }

    if (loaded == 0) {
        serial_puts("[exec] ELF has no loadable segments\n");
        return 0;
    }
    return header->entry;
}