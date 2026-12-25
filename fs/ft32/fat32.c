#include "fat32.h"
#include "../../drivers/ata.h"
#include "../../utils/string.h"
#include "../../utils/log.h"
#include "../../arch/i386/ports.h"

#pragma pack(push,1)
typedef struct {
    uint8_t  jmp[3];
    char     oem[8];
    uint16_t bytes_per_sector;
    uint8_t  sectors_per_cluster;
    uint16_t reserved_sectors;
    uint8_t  fat_count;
    uint16_t root_entry_count;
    uint16_t total_sectors16;
    uint8_t  media;
    uint16_t fat_size16;
    uint16_t sectors_per_track;
    uint16_t head_count;
    uint32_t hidden_sectors;
    uint32_t total_sectors32;
    uint32_t fat_size32;
    uint16_t ext_flags;
    uint16_t fs_version;
    uint32_t root_cluster;
    uint16_t fs_info;
    uint16_t backup_boot;
    uint8_t  reserved[12];
    uint8_t  drive_number;
    uint8_t  reserved1;
    uint8_t  boot_sig;
    uint32_t volume_id;
    char     volume_label[11];
    char     fs_type[8];
} fat32_bpb_t;

typedef struct {
    char name[11];
    uint8_t attr;
    uint8_t ntres;
    uint8_t crt_time_tenth;
    uint16_t crt_time;
    uint16_t crt_date;
    uint16_t last_acc_date;
    uint16_t fst_clus_hi;
    uint16_t wrt_time;
    uint16_t wrt_date;
    uint16_t fst_clus_lo;
    uint32_t file_size;
} fat_dirent_t;
#pragma pack(pop)

#define ATTR_READ_ONLY 0x01
#define ATTR_HIDDEN    0x02
#define ATTR_SYSTEM    0x04
#define ATTR_VOLUME_ID 0x08
#define ATTR_DIRECTORY 0x10
#define ATTR_LFN       0x0F

/* Long file name support: up to 20 slots x 13 UTF-16 chars per spec,
 * we assemble at most FAT32_MAX_NAME ASCII chars of it. */
#define FAT32_MAX_NAME      63
#define FAT32_MAX_LFN_SLOTS 20

static fat32_bpb_t bpb;
static uint32_t fat_begin_lba;
static uint32_t cluster_begin_lba;
static uint32_t bytes_per_sector;
static uint32_t sectors_per_cluster;
static uint32_t root_dir_cluster;
static uint32_t total_clusters;
static int ready = 0;
static uint8_t sector_buf[512];
static uint8_t cluster_buf[8192];
static uint32_t fat_cache_sector = 0xFFFFFFFF;
static uint8_t fat_sector_buf[512];
/* Free-cluster count is cached and dropped whenever the FAT changes. */
static uint32_t free_cached = 0;
static int free_valid = 0;
/* Round-robin starting point so repeated allocations do not rescan. */
static uint32_t alloc_hint = 2;

static int streq(const char *a, const char *b) { return strcmp(a,b)==0; }

static int read_sector(uint32_t lba, void *buf) { return ata_read28(lba, 1, buf); }
static int write_sector(uint32_t lba, const void *buf) { return ata_write28(lba, 1, buf); }

static uint32_t cluster_to_lba(uint32_t cluster) {
    return cluster_begin_lba + (cluster - 2) * sectors_per_cluster;
}

static uint32_t cluster_entries(void) {
    return (sectors_per_cluster * bytes_per_sector) / 32;
}

static int read_cluster(uint32_t cluster, void *buf) {
    uint32_t lba = cluster_to_lba(cluster);
    uint8_t *p = (uint8_t*)buf;
    for (uint32_t i = 0; i < sectors_per_cluster; i++) {
        if (!read_sector(lba + i, p + i * bytes_per_sector)) return 0;
    }
    return 1;
}

static int write_cluster(uint32_t cluster, const void *buf) {
    uint32_t lba = cluster_to_lba(cluster);
    const uint8_t *p = (const uint8_t*)buf;
    for (uint32_t i = 0; i < sectors_per_cluster; i++) {
        if (!write_sector(lba + i, p + i * bytes_per_sector)) return 0;
    }
    return 1;
}

static uint32_t fat_get(uint32_t cluster) {
    uint32_t offset = cluster * 4;
    uint32_t sec = fat_begin_lba + (offset / bytes_per_sector);
    uint32_t idx = offset % bytes_per_sector;
    if (fat_cache_sector != sec) {
        if (!read_sector(sec, fat_sector_buf)) return 0x0FFFFFF7;
        fat_cache_sector = sec;
    }
    uint32_t val = *(uint32_t*)(fat_sector_buf + idx);
    return val & 0x0FFFFFFF;
}

static int fat_set(uint32_t cluster, uint32_t value) {
    uint32_t offset = cluster * 4;
    uint32_t sec = fat_begin_lba + (offset / bytes_per_sector);
    uint32_t idx = offset % bytes_per_sector;
    uint8_t buf[512];
    if (!read_sector(sec, buf)) return 0;
    uint32_t *p = (uint32_t*)(buf + idx);
    *p = (*p & 0xF0000000) | (value & 0x0FFFFFFF);
    for (uint8_t f = 0; f < bpb.fat_count; f++) {
        if (!write_sector(sec + (uint32_t)f * bpb.fat_size32, buf)) return 0;
    }
    if (fat_cache_sector == sec) memcpy(fat_sector_buf, buf, 512);
    free_valid = 0;
    return 1;
}

static uint32_t alloc_cluster(void) {
    if (!ready || total_clusters == 0) return 0;
    uint32_t span = total_clusters;
    uint32_t start = alloc_hint;
    if (start < 2 || start >= span + 2) start = 2;
    for (uint32_t n = 0; n < span; n++) {
        uint32_t c = start + n;
        if (c >= span + 2) c -= span;
        if (fat_get(c) == 0) {
            if (!fat_set(c, 0x0FFFFFF8)) return 0;
            memset(cluster_buf, 0, sectors_per_cluster * bytes_per_sector);
            if (!write_cluster(c, cluster_buf)) { fat_set(c, 0); return 0; }
            alloc_hint = (c + 1 >= span + 2) ? 2 : c + 1;
            return c;
        }
    }
    return 0;
}

static void free_chain(uint32_t cluster) {
    while (cluster >= 2 && cluster < 0x0FFFFFF8) {
        uint32_t next = fat_get(cluster);
        fat_set(cluster, 0);
        if (next >= 0x0FFFFFF8 || next < 2) break;
        cluster = next;
    }
}

/* ── name helpers ─────────────────────────────────────── */

static void name_to_83(const char *name, char out[11]) {
    memset(out, ' ', 11);
    int i = 0, j = 0;
    const char *base = name;
    for (const char *p = name; *p; p++) if (*p == '/') base = p + 1;
    while (base[i] && base[i] != '.' && j < 8) {
        char c = base[i++]; if (c >= 'a' && c <= 'z') c -= 32; out[j++] = c;
    }
    while (base[i] && base[i] != '.') i++;
    if (base[i] == '.') {
        i++; j = 8;
        while (base[i] && j < 11) { char c = base[i++]; if (c >= 'a' && c <= 'z') c -= 32; out[j++] = c; }
    }
}

static void fatname_to_str(const char in[11], char *out, size_t outsz) {
    size_t p = 0;
    for (int i = 0; i < 8 && in[i] != ' '; i++) if (p + 1 < outsz) out[p++] = in[i];
    int hasExt = 0; for (int i = 8; i < 11; i++) if (in[i] != ' ') hasExt = 1;
    if (hasExt) {
        if (p + 1 < outsz) out[p++] = '.';
        for (int i = 8; i < 11 && in[i] != ' '; i++) if (p + 1 < outsz) out[p++] = in[i];
    }
    if (p == 0 && outsz) { out[p++] = '?'; }
    out[p] = 0;
}

static char ci_lower(char c) {
    if (c >= 'A' && c <= 'Z') return (char)(c + 32);
    return c;
}

/* Case-insensitive ASCII equality. */
static int ci_eq(const char *a, const char *b) {
    while (*a && *b) {
        if (ci_lower(*a) != ci_lower(*b)) return 0;
        a++; b++;
    }
    return *a == *b;
}

/* Case-insensitive: first n chars of `prefix` match `s`, and `s` is longer. */
static int ci_prefix(const char *s, const char *prefix, size_t n) {
    for (size_t i = 0; i < n; i++) {
        if (!s[i] || ci_lower(s[i]) != ci_lower(prefix[i])) return 0;
    }
    return s[n] != 0;
}

static int bytes_eq(const char *a, const char *b, int n) {
    for (int i = 0; i < n; i++) if (a[i] != b[i]) return 0;
    return 1;
}

/* ── RTC timestamps ───────────────────────────────────── */

static uint8_t rtc_read(uint8_t reg) {
    outb(0x70, reg);
    return inb(0x71);
}

static uint8_t rtc_bcd(uint8_t v) { return (uint8_t)((v >> 4) * 10 + (v & 0xF)); }

/* Current time packed into FAT date/time fields. */
static void fat32_now(uint16_t *time, uint16_t *date, uint8_t *tenth) {
    uint8_t s = 0, m = 0, h = 12, day = 1, mo = 1, yr = 0;
    int guard = 0;
    while ((rtc_read(0x0A) & 0x80) && guard++ < 100000) { }
    s = rtc_read(0x00);
    m = rtc_read(0x02);
    h = rtc_read(0x04);
    day = rtc_read(0x07);
    mo = rtc_read(0x08);
    yr = rtc_read(0x09);
    uint8_t regb = rtc_read(0x0B);
    if (!(regb & 0x04)) {
        s = rtc_bcd(s); m = rtc_bcd(m); h = rtc_bcd(h);
        day = rtc_bcd(day); mo = rtc_bcd(mo); yr = rtc_bcd(yr);
    }
    if (s > 59) s = 0;
    if (m > 59) m = 0;
    if (h > 23) h = 0;
    if (mo < 1 || mo > 12) { mo = 1; day = 1; }
    if (day < 1 || day > 31) day = 1;
    int year = (yr >= 80) ? (1900 + yr) : (2000 + yr);
    if (year < 1980) year = 1980;
    if (year > 2107) year = 2107;
    if (time) *time = (uint16_t)(((uint16_t)h << 11) | ((uint16_t)m << 5) | (s >> 1));
    if (date) *date = (uint16_t)(((uint16_t)(year - 1980) << 9) | ((uint16_t)mo << 5) | day);
    if (tenth) *tenth = (uint8_t)(((s & 1) * 100) + (s % 10) * 10);
}

static void dirent_stamp_now(fat_dirent_t *de) {
    uint16_t t, d; uint8_t cs;
    fat32_now(&t, &d, &cs);
    de->crt_time = t; de->crt_date = d;
    de->wrt_time = t; de->wrt_date = d;
    de->last_acc_date = d;
    de->crt_time_tenth = cs;
}

/* ── LFN slot state machine ───────────────────────────── */
/* Directory order is [id=N|0x40 (name tail)] ... [id=1 (name head)] [short],
 * matching Linux fat_parse_long / vfat_build_slots. */

typedef struct {
    int active;          /* collecting a sequence */
    int next_id;         /* expected next slot id, counting down to 0 */
    uint8_t checksum;    /* required short-name alias checksum */
    char name[FAT32_MAX_NAME + 1];
} lfn_state_t;

static void lfn_reset(lfn_state_t *s) {
    s->active = 0;
    s->next_id = 0;
    s->checksum = 0;
    s->name[0] = 0;
}

static uint8_t short_checksum(const uint8_t name[11]) {
    uint8_t sum = name[0];
    for (int i = 1; i < 11; i++) {
        sum = (uint8_t)(((sum & 1) ? 0x80 : 0) + (sum >> 1) + name[i]);
    }
    return sum;
}

/* Byte offset of UTF-16 char k inside an LFN slot. */
static const uint8_t lfn_char_off[13] = {
    1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30
};

static void lfn_put_chars(lfn_state_t *s, const uint8_t *e, int slot_index) {
    int base = slot_index * 13;
    if (base >= FAT32_MAX_NAME) return;
    for (int k = 0; k < 13; k++) {
        int pos = base + k;
        if (pos >= FAT32_MAX_NAME) break;
        uint8_t lo = e[lfn_char_off[k]];
        uint8_t hi = e[lfn_char_off[k] + 1];
        if (lo == 0 && hi == 0) {
            s->name[pos] = 0;            /* terminator: keep the rest zeroed */
        } else if (hi == 0 && lo >= 0x20 && lo < 0x7F) {
            s->name[pos] = (char)lo;
        } else {
            s->name[pos] = '_';          /* non-ASCII / control: placeholder */
        }
    }
    s->name[FAT32_MAX_NAME] = 0;
}

/* Feed one raw 32-byte directory entry.
 * Returns: -1 end of directory, 0 short entry (*lfn_ok set when the
 * preceding LFN sequence validates), 1 LFN slot consumed, 2 free/deleted,
 * 3 volume label. */
static int lfn_feed(lfn_state_t *s, const uint8_t *e, int *lfn_ok) {
    *lfn_ok = 0;
    if (e[0] == 0x00) { lfn_reset(s); return -1; }
    if (e[0] == 0xE5) { lfn_reset(s); return 2; }
    if (e[11] == ATTR_LFN) {
        uint8_t id = e[0];
        if (id & 0x40) {
            int n = id & ~0x40;
            if (n >= 1 && n <= FAT32_MAX_LFN_SLOTS) {
                lfn_reset(s);
                s->active = 1;
                s->next_id = n - 1;
                s->checksum = e[12];
                lfn_put_chars(s, e, n - 1);
            } else {
                lfn_reset(s);
            }
        } else if (s->active && id >= 1 && id == s->next_id &&
                   e[12] == s->checksum) {
            lfn_put_chars(s, e, id - 1);
            s->next_id = id - 1;
        } else {
            lfn_reset(s);
        }
        return 1;
    }
    if (e[11] & ATTR_VOLUME_ID) { lfn_reset(s); return 3; }
    /* short entry: validate the collected sequence against its alias.
     * Keep s->name alive — callers read it right after we return. */
    if (s->active && s->next_id == 0 && short_checksum(e) == s->checksum) {
        *lfn_ok = 1;
    }
    s->active = 0;
    s->next_id = 0;
    s->checksum = 0;
    return 0;
}

/* ── directory lookup ─────────────────────────────────── */

/* One located directory entry plus its LFN context. */
typedef struct {
    fat_dirent_t de;
    uint32_t cluster;      /* cluster holding the short entry */
    uint32_t index;        /* entry index inside that cluster */
    uint32_t lfn_cluster;  /* first LFN slot cluster (0 = none) */
    uint32_t lfn_index;    /* first LFN slot index */
    int has_lfn;
    char lfn[FAT32_MAX_NAME + 1];
} dir_match_t;

static void entry_pos(uint32_t cluster, uint32_t index,
                      uint32_t *sec, uint32_t *off) {
    *sec = cluster_to_lba(cluster) + (index * 32) / bytes_per_sector;
    *off = (index * 32) % bytes_per_sector;
}

static void match_fill(dir_match_t *m, uint32_t cluster, uint32_t index,
                       const fat_dirent_t *de, const lfn_state_t *s,
                       int lfn_ok, uint32_t lfn_cluster, uint32_t lfn_index) {
    m->de = *de;
    m->cluster = cluster;
    m->index = index;
    m->has_lfn = lfn_ok;
    m->lfn_cluster = lfn_ok ? lfn_cluster : 0;
    m->lfn_index = lfn_ok ? lfn_index : 0;
    m->lfn[0] = 0;
    if (lfn_ok) {
        strncpy(m->lfn, s->name, FAT32_MAX_NAME);
        m->lfn[FAT32_MAX_NAME] = 0;
    }
}

/* Find `name` inside a directory chain.
 *
 * Match priority:
 *   1. exact long name (case-insensitive)
 *   2. exact rendering of the stored 8.3 entry
 *   3. long-name prefix (covers names truncated by 16-byte OS views)
 *   4. 8.3 alias derived from the requested name (legacy lossy entries)
 *
 * With strict=1 only (1) and (2) count, so creating a name that merely
 * shares an 8.3 truncation with an older file is not mistaken for a hit.
 * Returns the cluster of the short entry, or 0 when not found. */
static uint32_t find_in_dir(uint32_t dir_cluster, const char *name,
                            dir_match_t *out, int strict) {
    char want[11];
    name_to_83(name, want);
    lfn_state_t lfs;
    lfn_reset(&lfs);
    dir_match_t prefix_hit, want_hit;
    int has_prefix = 0, has_want = 0;
    uint32_t lfn_cluster = 0, lfn_index = 0;

    uint32_t cluster = dir_cluster;
    while (cluster >= 2 && cluster < 0x0FFFFFF8) {
        if (!read_cluster(cluster, cluster_buf)) return 0;
        uint32_t entries = cluster_entries();
        for (uint32_t i = 0; i < entries; i++) {
            uint8_t *raw = cluster_buf + i * 32;
            int lfn_ok = 0;
            int kind = lfn_feed(&lfs, raw, &lfn_ok);
            if (kind == -1) goto done;
            if (kind == 1) {
                if (raw[0] & 0x40) {   /* remember sequence start */
                    lfn_cluster = cluster;
                    lfn_index = i;
                }
                continue;
            }
            if (kind != 0) continue;

            fat_dirent_t *de = (fat_dirent_t*)raw;
            char rendered[16];
            fatname_to_str(de->name, rendered, sizeof(rendered));

            /* 1. exact long name */
            if (lfn_ok && ci_eq(lfs.name, name)) {
                match_fill(out, cluster, i, de, &lfs, 1,
                           lfn_cluster, lfn_index);
                return cluster;
            }
            /* 2. exact 8.3 rendering */
            if (ci_eq(rendered, name)) {
                match_fill(out, cluster, i, de, &lfs, lfn_ok,
                           lfn_cluster, lfn_index);
                return cluster;
            }
            /* mode 2 (carrier check): also accept a legacy lossy 8.3
             * entry when the requested name itself fits in 8.3 */
            if (strict == 2) {
                if (!lfn_ok && strlen(name) <= 11 &&
                    bytes_eq(de->name, want, 11)) {
                    match_fill(out, cluster, i, de, &lfs, 0, 0, 0);
                    return cluster;
                }
                continue;
            }
            if (strict) continue;
            /* 3. long-name prefix for truncated views */
            size_t nlen = strlen(name);
            if (!has_prefix && lfn_ok && nlen >= 8 &&
                ci_prefix(lfs.name, name, nlen)) {
                match_fill(&prefix_hit, cluster, i, de, &lfs, 1,
                           lfn_cluster, lfn_index);
                has_prefix = 1;
            }
            /* 4. legacy 8.3 alias of the requested name */
            if (!has_want && bytes_eq(de->name, want, 11)) {
                match_fill(&want_hit, cluster, i, de, &lfs, lfn_ok,
                           lfn_cluster, lfn_index);
                has_want = 1;
            }
        }
        uint32_t next = fat_get(cluster);
        if (next >= 0x0FFFFFF8 || next < 2) break;
        cluster = next;
    }
done:
    if (has_prefix) { *out = prefix_hit; return out->cluster; }
    if (has_want)   { *out = want_hit;   return out->cluster; }
    return 0;
}

static int is_root_path(const char *path) {
    return !path || streq(path, "/") || streq(path, "");
}

static const char *skip_slash(const char *path) {
    while (path && *path == '/') path++;
    return path;
}

static uint32_t resolve_parent_dir(const char *path, char *leaf, size_t leaf_sz) {
    /* returns dir cluster of parent, copies leaf name */
    const char *p = skip_slash(path);
    if (!*p) { if (leaf_sz) leaf[0]=0; return root_dir_cluster; }
    char comp[FAT32_MAX_NAME + 1];
    uint32_t dir = root_dir_cluster;
    while (*p) {
        size_t i=0;
        while (p[i] && p[i] != '/') {
            if (i >= FAT32_MAX_NAME) return 0;   /* component too long */
            comp[i]=p[i]; i++;
        }
        comp[i]=0;
        while (p[i] == '/') i++;
        if (p[i] == 0) {
            /* leaf */
            if (strlen(comp) + 1 > leaf_sz) return 0;
            strcpy(leaf, comp);
            return dir;
        }
        /* intermediate */
        dir_match_t m;
        uint32_t found = find_in_dir(dir, comp, &m, 0);
        if (!found || !(m.de.attr & ATTR_DIRECTORY)) return 0;
        dir = ((uint32_t)m.de.fst_clus_hi << 16) | m.de.fst_clus_lo;
        if (dir == 0) dir = root_dir_cluster;
        p += i;
    }
    if (leaf_sz) leaf[0]=0;
    return dir;
}

static uint32_t resolve_path(const char *path, dir_match_t *out) {
    if (is_root_path(path)) {
        if (out) {
            memset(out, 0, sizeof(*out));
            out->de.attr = ATTR_DIRECTORY;
            out->de.fst_clus_hi=(uint16_t)(root_dir_cluster>>16);
            out->de.fst_clus_lo=(uint16_t)root_dir_cluster;
        }
        return root_dir_cluster;
    }
    const char *p = skip_slash(path);
    uint32_t dir = root_dir_cluster;
    char comp[FAT32_MAX_NAME + 1];
    dir_match_t m;
    while (*p) {
        size_t i=0;
        while (p[i] && p[i] != '/') {
            if (i >= FAT32_MAX_NAME) return 0;
            comp[i]=p[i]; i++;
        }
        comp[i]=0; while (p[i]=='/') i++;
        uint32_t found = find_in_dir(dir, comp, &m, 0);
        if (!found) return 0;
        if (p[i] == 0) { if (out) *out = m; return dir; }
        if (!(m.de.attr & ATTR_DIRECTORY)) return 0;
        dir = ((uint32_t)m.de.fst_clus_hi << 16) | m.de.fst_clus_lo;
        if (dir == 0) dir = root_dir_cluster;
        p += i;
    }
    return 0;
}

/* ── directory slot allocation ────────────────────────── */

/* Find `need` consecutive free (0x00/0xE5) entries inside one cluster.
 * Falls back to the end-of-directory tail (extending the chain from there
 * when the tail is too short), then to appending a fresh cluster. */
static int dir_find_slots(uint32_t dir_cluster, uint32_t need,
                          uint32_t *out_cluster, uint32_t *out_index) {
    uint32_t cluster = dir_cluster;
    uint32_t last = dir_cluster;
    uint32_t eod_cluster = 0, eod_index = 0;
    int have_eod = 0;
    while (cluster >= 2 && cluster < 0x0FFFFFF8) {
        last = cluster;
        if (!read_cluster(cluster, cluster_buf)) return 0;
        uint32_t entries = cluster_entries();
        uint32_t run = 0;
        for (uint32_t i = 0; i < entries; i++) {
            uint8_t b0 = cluster_buf[i * 32];
            if (b0 == 0x00 || b0 == 0xE5) {
                if (!have_eod && b0 == 0x00) {
                    have_eod = 1; eod_cluster = cluster; eod_index = i;
                }
                run++;
                if (run >= need) {
                    *out_cluster = cluster;
                    *out_index = i + 1 - need;
                    return 1;
                }
            } else {
                run = 0;
            }
        }
        uint32_t next = fat_get(cluster);
        if (next >= 0x0FFFFFF8 || next < 2) break;
        cluster = next;
    }
    if (have_eod) {
        *out_cluster = eod_cluster;
        *out_index = eod_index;
        return 1;
    }
    /* directory is completely full: writer appends a new cluster */
    *out_cluster = last;
    *out_index = cluster_entries();
    return 1;
}

/* Write `count` raw 32-byte entries starting at (cluster,index), growing
 * the directory chain when the position runs past the end. */
static int dir_write_seq(uint32_t cluster, uint32_t index,
                         const uint8_t *seq, uint32_t count) {
    uint32_t epc = cluster_entries();
    while (count > 0) {
        if (index >= epc) {
            uint32_t next = fat_get(cluster);
            if (next < 2 || next >= 0x0FFFFFF8) {
                uint32_t nc = alloc_cluster();
                if (!nc) return 0;
                fat_set(cluster, nc);
                fat_set(nc, 0x0FFFFFF8);
                next = nc;
            }
            cluster = next;
            index = 0;
            continue;
        }
        uint32_t sec, off;
        entry_pos(cluster, index, &sec, &off);
        if (!read_sector(sec, sector_buf)) return 0;
        uint32_t in_sector = (bytes_per_sector - off) / 32;
        uint32_t n = count < in_sector ? count : in_sector;
        memcpy(sector_buf + off, seq, n * 32);
        if (!write_sector(sec, sector_buf)) return 0;
        seq += n * 32;
        count -= n;
        index += n;
    }
    return 1;
}

/* Write a single short directory entry at an absolute sector/offset. */
static int dir_write_entry(uint32_t sector, uint32_t offset, const fat_dirent_t *de) {
    if (!read_sector(sector, sector_buf)) return 0;
    memcpy(sector_buf + offset, de, sizeof(*de));
    return write_sector(sector, sector_buf);
}

/* Is this exact 8.3 alias already used by a live entry? */
static int short_in_dir(uint32_t dir_cluster, const char want[11]) {
    uint32_t cluster = dir_cluster;
    while (cluster >= 2 && cluster < 0x0FFFFFF8) {
        if (!read_cluster(cluster, cluster_buf)) return 0;
        uint32_t entries = cluster_entries();
        for (uint32_t i = 0; i < entries; i++) {
            uint8_t *raw = cluster_buf + i * 32;
            if (raw[0] == 0x00) return 0;
            if (raw[0] == 0xE5) continue;
            if (raw[11] == ATTR_LFN || (raw[11] & ATTR_VOLUME_ID)) continue;
            if (bytes_eq((const char*)raw, want, 11)) return 1;
        }
        uint32_t next = fat_get(cluster);
        if (next >= 0x0FFFFFF8 || next < 2) break;
        cluster = next;
    }
    return 0;
}

/* Build a unique ~N alias when the plain 8.3 truncation is taken. */
static int make_unique_alias(uint32_t parent, const char want[11], char out[11]) {
    char ext[4];
    int has_ext = 0;
    for (int i = 8; i < 11; i++) {
        ext[i - 8] = want[i] == ' ' ? 0 : want[i];
        if (ext[i - 8]) has_ext = 1;
    }
    ext[3] = 0;
    for (int n = 1; n <= 9; n++) {
        char cand[11];
        memset(cand, ' ', 11);
        for (int i = 0; i < 6; i++) cand[i] = want[i] == ' ' ? '_' : want[i];
        cand[6] = '~';
        cand[7] = (char)('0' + n);
        if (has_ext) {
            for (int i = 0; i < 3 && ext[i]; i++) cand[8 + i] = ext[i];
        }
        if (!short_in_dir(parent, cand)) {
            memcpy(out, cand, 11);
            return 1;
        }
    }
    return 0;
}

/* Create a file (attr=0x20) or directory (attr=ATTR_DIRECTORY).
 * Writes LFN slots whenever the name is not already a faithful 8.3
 * rendering, and stamps RTC timestamps. */
static int create_entry(const char *path, uint8_t attr) {
    if (!ready) return 0;
    char leaf[FAT32_MAX_NAME + 1];
    uint32_t parent = resolve_parent_dir(path, leaf, sizeof(leaf));
    if (parent < 2 || leaf[0] == 0) return 0;
    size_t leaf_len = strlen(leaf);
    if (leaf_len > FAT32_MAX_NAME) return 0;

    /* Carrier check: refuse when this very name already exists (exact long
     * name, exact 8.3 rendering, or a legacy lossy entry for short names). */
    dir_match_t probe;
    if (find_in_dir(parent, leaf, &probe, 2)) return 0;

    fat_dirent_t de;
    memset(&de, 0, sizeof(de));
    name_to_83(leaf, de.name);
    de.attr = attr;
    dirent_stamp_now(&de);

    char rendered[16];
    fatname_to_str(de.name, rendered, sizeof(rendered));
    int need_lfn = !streq(leaf, rendered);
    if (need_lfn && short_in_dir(parent, de.name)) {
        if (!make_unique_alias(parent, de.name, de.name)) return 0;
    }

    /* On-disk order: LFN slots (name tail first) then the short entry. */
    static uint8_t seq[(FAT32_MAX_LFN_SLOTS + 1) * 32];
    uint32_t seq_count = 0;
    if (need_lfn) {
        int slots = (int)((leaf_len + 1 + 12) / 13);   /* NUL terminator counted */
        if (slots < 1) slots = 1;
        if (slots > FAT32_MAX_LFN_SLOTS) return 0;
        uint8_t ck = short_checksum((const uint8_t*)de.name);
        for (int id = slots; id >= 1; id--) {
            uint8_t *e = seq + seq_count * 32;
            memset(e, 0, 32);
            e[0] = (uint8_t)(id | (id == slots ? 0x40 : 0));
            e[11] = ATTR_LFN;
            e[12] = ck;
            int base = (id - 1) * 13;
            for (int k = 0; k < 13; k++) {
                int pos = base + k;
                uint16_t u = 0;
                if (pos < (int)leaf_len) {
                    u = (uint8_t)leaf[pos];
                    if (u < 0x20 || u >= 0x7F) u = '_';
                }
                seq[lfn_char_off[k]] = (uint8_t)(u & 0xFF);
                seq[lfn_char_off[k] + 1] = (uint8_t)(u >> 8);
            }
            seq_count++;
        }
    }
    memcpy(seq + seq_count * 32, &de, 32);
    seq_count++;

    uint32_t sc = 0, si = 0;
    if (!dir_find_slots(parent, seq_count, &sc, &si)) return 0;

    if (attr & ATTR_DIRECTORY) {
        uint32_t c = alloc_cluster();
        if (!c) return 0;
        de.fst_clus_hi = (uint16_t)(c >> 16);
        de.fst_clus_lo = (uint16_t)(c & 0xFFFF);
        memcpy(seq + (seq_count - 1) * 32, &de, 32);   /* refresh cluster id */

        memset(cluster_buf, 0, sectors_per_cluster * bytes_per_sector);
        fat_dirent_t *dot = (fat_dirent_t*)cluster_buf;
        fat_dirent_t *dotdot = (fat_dirent_t*)(cluster_buf + 32);
        memset(dot, 0, sizeof(*dot)); memset(dotdot, 0, sizeof(*dotdot));
        memset(dot->name, ' ', 11); dot->name[0]='.'; dot->attr=ATTR_DIRECTORY;
        dot->fst_clus_hi=de.fst_clus_hi; dot->fst_clus_lo=de.fst_clus_lo;
        memset(dotdot->name, ' ', 11); dotdot->name[0]='.'; dotdot->name[1]='.';
        dotdot->attr=ATTR_DIRECTORY;
        uint32_t pclus = parent == root_dir_cluster ? 0 : parent;
        dotdot->fst_clus_hi=(uint16_t)(pclus>>16); dotdot->fst_clus_lo=(uint16_t)(pclus&0xFFFF);
        dot->crt_time = dot->wrt_time = de.crt_time;
        dot->crt_date = dot->wrt_date = de.crt_date;
        dotdot->crt_time = dotdot->wrt_time = de.crt_time;
        dotdot->crt_date = dotdot->wrt_date = de.crt_date;
        dot->last_acc_date = dotdot->last_acc_date = de.crt_date;
        if (!write_cluster(c, cluster_buf)) return 0;
    }
    return dir_write_seq(sc, si, seq, seq_count);
}

int fat32_mount(void) {
    ready = 0;
    fat_cache_sector = 0xFFFFFFFF;
    free_valid = 0;
    alloc_hint = 2;
    if (!ata_is_present()) ata_init();
    if (!ata_is_present()) return 0;
    if (!read_sector(0, sector_buf)) return 0;
    memcpy(&bpb, sector_buf, sizeof(bpb));

    int sig_ok = (sector_buf[510] == 0x55 && sector_buf[511] == 0xAA);
    int fat32_name = 1;
    const char *fat_name = "FAT32   ";
    for (int i = 0; i < 8; i++) { if (bpb.fs_type[i] != fat_name[i]) { fat32_name = 0; break; } }
    if (bpb.bytes_per_sector != 512) return 0;
    if (bpb.sectors_per_cluster == 0 || bpb.sectors_per_cluster > 16) return 0;
    if (bpb.fat_count == 0) return 0;
    if (bpb.fat_size32 == 0) {
        /* Not FAT32 BPB; reject unless explicit FAT32 signature present */
        if (!(sig_ok && fat32_name)) return 0;
    }
    if (!sig_ok && !fat32_name) {
        /* Doesn't look like our FAT32 volume */
        return 0;
    }

    bytes_per_sector = bpb.bytes_per_sector;
    sectors_per_cluster = bpb.sectors_per_cluster;
    fat_begin_lba = bpb.reserved_sectors;
    cluster_begin_lba = bpb.reserved_sectors + (uint32_t)bpb.fat_count * bpb.fat_size32;
    root_dir_cluster = bpb.root_cluster ? bpb.root_cluster : 2;
    uint32_t total_sectors = bpb.total_sectors32 ? bpb.total_sectors32 : bpb.total_sectors16;
    uint32_t data_sectors = (total_sectors > cluster_begin_lba) ? (total_sectors - cluster_begin_lba) : 0;
    total_clusters = (sectors_per_cluster > 0) ? (data_sectors / sectors_per_cluster) : 0;
    if (total_clusters < 16) return 0;
    ready = 1;
    return 1;
}

int fat32_init(void) {
    ready = 0;
    if (ata_is_present()) {
        if (fat32_mount()) { log_info("FAT32 mounted"); return 1; }
    }
    log_info("FAT32 not mounted");
    return 0;
}

int fat32_is_ready(void) { return ready && ata_is_present(); }
uint32_t fat32_total_sectors(void) { return bpb.total_sectors32 ? bpb.total_sectors32 : bpb.total_sectors16; }
uint32_t fat32_sectors_per_cluster(void) { return sectors_per_cluster; }
uint32_t fat32_total_clusters(void) { return ready ? total_clusters : 0; }

/* Full free-cluster count (cached until the next FAT mutation). */
uint32_t fat32_free_clusters(void) {
    if (!fat32_is_ready()) return 0;
    if (free_valid) return free_cached;
    uint32_t freec = 0;
    for (uint32_t c = 2; c < total_clusters + 2; c++) {
        if (fat_get(c) == 0) freec++;
    }
    free_cached = freec;
    free_valid = 1;
    return freec;
}

int fat32_list_dir(const char *path, char *buffer, size_t buffer_size) {
    if (!fat32_is_ready() || !buffer || buffer_size == 0) return 0;
    buffer[0] = 0;
    dir_match_t m;
    uint32_t dir = root_dir_cluster;
    if (!is_root_path(path)) {
        uint32_t found = resolve_path(path, &m);
        if (!found || !(m.de.attr & ATTR_DIRECTORY)) return -1;
        dir = ((uint32_t)m.de.fst_clus_hi << 16) | m.de.fst_clus_lo;
        if (dir == 0) dir = root_dir_cluster;
    }
    size_t off = 0;
    lfn_state_t lfs;
    lfn_reset(&lfs);
    uint32_t cluster = dir;
    while (cluster >= 2 && cluster < 0x0FFFFFF8) {
        if (!read_cluster(cluster, cluster_buf)) break;
        uint32_t entries = cluster_entries();
        for (uint32_t i=0;i<entries;i++) {
            uint8_t *raw = cluster_buf + i*32;
            int lfn_ok = 0;
            int kind = lfn_feed(&lfs, raw, &lfn_ok);
            if (kind == -1) { buffer[off]=0; return (int)off; }
            if (kind != 0) continue;
            fat_dirent_t *e = (fat_dirent_t*)raw;
            char name[FAT32_MAX_NAME + 1];
            if (lfn_ok) {
                strncpy(name, lfs.name, FAT32_MAX_NAME);
                name[FAT32_MAX_NAME] = 0;
            } else {
                fatname_to_str(e->name, name, sizeof(name));
            }
            if (streq(name, ".") || streq(name, "..")) continue;
            size_t nlen = strlen(name);
            if (off + nlen + 2 >= buffer_size) { buffer[off]=0; return (int)off; }
            memcpy(buffer+off, name, nlen); off+=nlen;
            if (e->attr & ATTR_DIRECTORY) buffer[off++]='/';
            buffer[off++]='\n'; buffer[off]=0;
        }
        uint32_t next = fat_get(cluster);
        if (next >= 0x0FFFFFF8 || next < 2) break;
        cluster = next;
    }
    return (int)off;
}

int fat32_read_file(const char *path, char *buffer, size_t buffer_size, size_t *out_size) {
    if (!fat32_is_ready() || !path || !buffer || buffer_size == 0) return 0;
    char leaf[FAT32_MAX_NAME + 1];
    dir_match_t m;
    uint32_t parent = resolve_parent_dir(path, leaf, sizeof(leaf));
    if (parent < 2 || leaf[0]==0) return 0;
    if (!find_in_dir(parent, leaf, &m, 0)) return 0;
    if (m.de.attr & ATTR_DIRECTORY) return 0;
    uint32_t cluster = ((uint32_t)m.de.fst_clus_hi << 16) | m.de.fst_clus_lo;
    uint32_t remaining = m.de.file_size;
    size_t out = 0;
    while (cluster >= 2 && cluster < 0x0FFFFFF8 && remaining > 0 && out + 1 < buffer_size) {
        if (!read_cluster(cluster, cluster_buf)) break;
        uint32_t chunk = sectors_per_cluster * bytes_per_sector;
        if (chunk > remaining) chunk = remaining;
        for (uint32_t i=0; i<chunk && out + 1 < buffer_size; i++) buffer[out++] = (char)cluster_buf[i];
        remaining -= chunk;
        uint32_t next = fat_get(cluster);
        if (next >= 0x0FFFFFF8 || next < 2) break;
        cluster = next;
    }
    buffer[out] = 0;
    if (out_size) *out_size = out;
    return 1;
}

/* Direct cluster-chain slice: no whole-file buffering, any file size. */
int fat32_read_range(const char *path, uint32_t offset, char *buffer,
                     size_t count, size_t *out_read) {
    if (out_read) *out_read = 0;
    if (!fat32_is_ready() || !path || !buffer || count == 0) return 0;
    char leaf[FAT32_MAX_NAME + 1];
    dir_match_t m;
    uint32_t parent = resolve_parent_dir(path, leaf, sizeof(leaf));
    if (parent < 2 || leaf[0]==0) return 0;
    if (!find_in_dir(parent, leaf, &m, 0)) return 0;
    if (m.de.attr & ATTR_DIRECTORY) return 0;
    uint32_t size = m.de.file_size;
    if (offset >= size) return 1;
    if (count > size - offset) count = size - offset;

    uint32_t csz = sectors_per_cluster * bytes_per_sector;
    uint32_t cluster = ((uint32_t)m.de.fst_clus_hi << 16) | m.de.fst_clus_lo;
    uint32_t skip = offset / csz;
    uint32_t within = offset % csz;
    while (skip > 0) {
        if (cluster < 2 || cluster >= 0x0FFFFFF8) return 0;
        cluster = fat_get(cluster);
        skip--;
    }
    size_t done = 0;
    while (done < count) {
        if (cluster < 2 || cluster >= 0x0FFFFFF8) break;
        if (!read_cluster(cluster, cluster_buf)) return 0;
        uint32_t chunk = csz - within;
        if (chunk > count - done) chunk = (uint32_t)(count - done);
        memcpy(buffer + done, cluster_buf + within, chunk);
        done += chunk;
        within = 0;
        if (done < count) {
            uint32_t next = fat_get(cluster);
            if (next >= 0x0FFFFFF8 || next < 2) break;
            cluster = next;
        }
    }
    if (out_read) *out_read = done;
    return 1;
}

int fat32_exists(const char *path) {
    dir_match_t m;
    if (!fat32_is_ready()) return 0;
    if (is_root_path(path)) return 1;
    char leaf[FAT32_MAX_NAME + 1];
    uint32_t parent = resolve_parent_dir(path, leaf, sizeof(leaf));
    if (parent < 2 || leaf[0]==0) return 0;
    return find_in_dir(parent, leaf, &m, 0) != 0;
}

/* Exact-name presence (no legacy 8.3 truncation matches): used by the
 * create paths so long names sharing an 8.3 alias still get created. */
int fat32_exists_exact(const char *path) {
    dir_match_t m;
    if (!fat32_is_ready()) return 0;
    if (is_root_path(path)) return 1;
    char leaf[FAT32_MAX_NAME + 1];
    uint32_t parent = resolve_parent_dir(path, leaf, sizeof(leaf));
    if (parent < 2 || leaf[0]==0) return 0;
    return find_in_dir(parent, leaf, &m, 2) != 0;
}

int fat32_is_dir(const char *path) {
    dir_match_t m;
    if (!fat32_is_ready()) return 0;
    if (is_root_path(path)) return 1;
    char leaf[FAT32_MAX_NAME + 1];
    uint32_t parent = resolve_parent_dir(path, leaf, sizeof(leaf));
    if (parent < 2 || leaf[0]==0) return 0;
    if (!find_in_dir(parent, leaf, &m, 0)) return 0;
    return (m.de.attr & ATTR_DIRECTORY) != 0;
}

/* File size straight from the directory entry (no data read needed). */
int fat32_file_size(const char *path, uint32_t *out_size) {
    if (!out_size) return 0;
    *out_size = 0;
    if (!fat32_is_ready() || !path) return 0;
    if (is_root_path(path)) return 0;
    char leaf[FAT32_MAX_NAME + 1];
    dir_match_t m;
    uint32_t parent = resolve_parent_dir(path, leaf, sizeof(leaf));
    if (parent < 2 || leaf[0]==0) return 0;
    if (!find_in_dir(parent, leaf, &m, 0)) return 0;
    if (m.de.attr & ATTR_DIRECTORY) return 0;
    *out_size = m.de.file_size;
    return 1;
}

int fat32_create_file(const char *path) {
    return create_entry(path, 0x20);
}

int fat32_mkdir(const char *path) {
    return create_entry(path, ATTR_DIRECTORY);
}

int fat32_remove(const char *path) {
    if (!fat32_is_ready()) return 0;
    if (is_root_path(path)) return 0;
    char leaf[FAT32_MAX_NAME + 1];
    dir_match_t m;
    uint32_t parent = resolve_parent_dir(path, leaf, sizeof(leaf));
    if (parent < 2 || leaf[0]==0) return 0;
    if (!find_in_dir(parent, leaf, &m, 0)) return 0;
    uint32_t first = ((uint32_t)m.de.fst_clus_hi << 16) | m.de.fst_clus_lo;
    if (m.de.attr & ATTR_DIRECTORY) {
        /* only remove empty dir */
        uint32_t cluster = first;
        if (cluster >= 2) {
            if (!read_cluster(cluster, cluster_buf)) return 0;
            uint32_t entries = cluster_entries();
            for (uint32_t i=0;i<entries;i++) {
                fat_dirent_t *e=(fat_dirent_t*)(cluster_buf+i*32);
                if ((uint8_t)e->name[0]==0x00) break;
                if ((uint8_t)e->name[0]==0xE5) continue;
                if (e->attr==ATTR_LFN) continue;
                char n[16]; fatname_to_str(e->name,n,sizeof(n));
                if (streq(n,".")||streq(n,"..")) continue;
                return 0; /* not empty */
            }
        }
    }
    if (first >= 2) free_chain(first);

    /* Delete the short entry plus every LFN slot before it. */
    if (m.has_lfn) {
        uint32_t c = m.lfn_cluster, i = m.lfn_index;
        for (;;) {
            uint32_t sec, off;
            entry_pos(c, i, &sec, &off);
            if (!read_sector(sec, sector_buf)) return 0;
            sector_buf[off] = 0xE5;
            if (!write_sector(sec, sector_buf)) return 0;
            if (c == m.cluster && i == m.index) break;
            if (++i >= cluster_entries()) {
                uint32_t next = fat_get(c);
                if (next < 2 || next >= 0x0FFFFFF8) return 0;
                c = next; i = 0;
            }
        }
        return 1;
    }
    fat_dirent_t de = m.de;
    de.name[0] = (char)0xE5;
    uint32_t sec, off;
    entry_pos(m.cluster, m.index, &sec, &off);
    return dir_write_entry(sec, off, &de);
}

int fat32_write_file(const char *path, const char *buffer, size_t size) {
    if (!fat32_is_ready() || !path || !buffer) return 0;
    char leaf[FAT32_MAX_NAME + 1];
    dir_match_t m;
    uint32_t parent = resolve_parent_dir(path, leaf, sizeof(leaf));
    if (parent < 2 || leaf[0]==0) return 0;

    if (!find_in_dir(parent, leaf, &m, 1)) {
        /* Fall back to any (legacy/truncated-view) match, else create. */
        if (!find_in_dir(parent, leaf, &m, 0)) {
            if (!fat32_create_file(path)) return 0;
            if (!find_in_dir(parent, leaf, &m, 1)) return 0;
        }
    }
    if (m.de.attr & ATTR_DIRECTORY) return 0;
    uint32_t sec = 0, off = 0;
    entry_pos(m.cluster, m.index, &sec, &off);
    fat_dirent_t de = m.de;
    uint32_t old = ((uint32_t)de.fst_clus_hi << 16) | de.fst_clus_lo;

    /* Build the new chain first so a failure leaves the old data intact. */
    uint32_t first = 0, prev = 0;
    size_t remaining = size;
    size_t pos = 0;
    uint32_t cluster_size = sectors_per_cluster * bytes_per_sector;
    while (remaining > 0) {
        uint32_t c = alloc_cluster();
        if (!c) { if (first) free_chain(first); return 0; }
        if (!first) first = c;
        if (prev) fat_set(prev, c);
        fat_set(c, 0x0FFFFFF8);
        memset(cluster_buf, 0, cluster_size);
        size_t chunk = remaining > cluster_size ? cluster_size : remaining;
        memcpy(cluster_buf, buffer + pos, chunk);
        if (!write_cluster(c, cluster_buf)) { free_chain(first); return 0; }
        pos += chunk;
        remaining -= chunk;
        prev = c;
    }
    if (old >= 2) free_chain(old);

    de.fst_clus_hi = (uint16_t)(first >> 16);
    de.fst_clus_lo = (uint16_t)(first & 0xFFFF);
    de.file_size = (uint32_t)size;
    {
        uint16_t t, d;
        fat32_now(&t, &d, 0);
        de.wrt_time = t;
        de.wrt_date = d;
    }
    return dir_write_entry(sec, off, &de);
}

int fat32_format(void) {
    if (!ata_is_present()) { log_info("fat32_format: ata not present"); return 0; }
    /* Format disk as FAT32 (superfloppy) 1024MB */
    uint32_t total_sectors = 1024u * 1024u * 2u; /* 1024MB / 512 */
    uint16_t reserved = 32;
    uint8_t fats = 2;
    uint8_t spc = 8; /* 4KB clusters */
    /* compute fat size */
    uint32_t fat_size = 1;
    while (1) {
        uint32_t data = total_sectors - reserved - (uint32_t)fats * fat_size;
        uint32_t clusters = data / spc;
        uint32_t needed = ((clusters + 2) * 4 + 511) / 512;
        if (needed == fat_size) break;
        fat_size = needed;
    }

    memset(&bpb, 0, sizeof(bpb));
    bpb.jmp[0]=0xEB; bpb.jmp[1]=0x58; bpb.jmp[2]=0x90;
    memcpy(bpb.oem, "METROOS ", 8);
    bpb.bytes_per_sector = 512;
    bpb.sectors_per_cluster = spc;
    bpb.reserved_sectors = reserved;
    bpb.fat_count = fats;
    bpb.root_entry_count = 0;
    bpb.total_sectors16 = 0;
    bpb.media = 0xF8;
    bpb.fat_size16 = 0;
    bpb.sectors_per_track = 63;
    bpb.head_count = 255;
    bpb.hidden_sectors = 0;
    bpb.total_sectors32 = total_sectors;
    bpb.fat_size32 = fat_size;
    bpb.fs_version = 0;
    bpb.root_cluster = 2;
    bpb.fs_info = 1;
    bpb.backup_boot = 6;
    bpb.drive_number = 0x80;
    bpb.boot_sig = 0x29;
    bpb.volume_id = 0x12345678;
    memcpy(bpb.volume_label, "METRO OS   ", 11);
    memcpy(bpb.fs_type, "FAT32   ", 8);

    /* write boot sector */
    memset(sector_buf, 0, 512);
    memcpy(sector_buf, &bpb, sizeof(bpb));
    sector_buf[510]=0x55; sector_buf[511]=0xAA;
    if (!write_sector(0, sector_buf)) { log_info("fat32_format: write boot failed"); return 0; }
    /* backup boot */
    if (!write_sector(6, sector_buf)) { log_info("fat32_format: write backup boot failed"); return 0; }

    /* FSInfo */
    memset(sector_buf, 0, 512);
    *(uint32_t*)(sector_buf + 0) = 0x41615252;
    *(uint32_t*)(sector_buf + 484) = 0x61417272;
    *(uint32_t*)(sector_buf + 488) = 0xFFFFFFFF;
    *(uint32_t*)(sector_buf + 492) = 2;
    sector_buf[510]=0x55; sector_buf[511]=0xAA;
    if (!write_sector(1, sector_buf)) { log_info("fat32_format: write fsinfo failed"); return 0; }
    if (!write_sector(7, sector_buf)) { log_info("fat32_format: write fsinfo backup failed"); return 0; }

    /* zero FATs */
    memset(sector_buf, 0, 512);
    for (uint32_t i=0; i<fat_size * fats; i++) {
        if (!write_sector(reserved + i, sector_buf)) {
            log_info("fat32_format: zero fat failed");
            /* expose index via serial-friendly markers */
            if (i == 0) log_info("fat32_format: at i=0");
            else log_info("fat32_format: at i>0");
            return 0;
        }
    }

    /* FAT entries 0,1,2 */
    memset(sector_buf, 0, 512);
    uint32_t *e = (uint32_t*)sector_buf;
    e[0] = 0x0FFFFFF8;
    e[1] = 0x0FFFFFFF;
    e[2] = 0x0FFFFFF8; /* root cluster EOC */
    if (!write_sector(reserved, sector_buf)) { log_info("fat32_format: fat0 init failed"); return 0; }
    if (!write_sector(reserved + fat_size, sector_buf)) { log_info("fat32_format: fat1 init failed"); return 0; }

    /* zero root cluster */
    memset(sector_buf, 0, 512);
    uint32_t root_lba = reserved + (uint32_t)fats * fat_size; /* cluster 2 */
    for (uint8_t i=0;i<spc;i++) {
        if (!write_sector(root_lba + i, sector_buf)) { log_info("fat32_format: root cluster zero failed"); return 0; }
    }

    free_valid = 0;
    return fat32_mount();
}
