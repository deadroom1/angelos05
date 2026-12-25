#!/usr/bin/env python3
"""Build an AngelFS v5 disk image.

The on-disk format is defined by fs/inode.c:

  block 0        primary root metadata   (fs_root_t, 472 bytes used)
  block 1        allocation bitmap       (16 bytes for 128 blocks)
  block 2        backup root metadata    (identical to block 0)
  block 3..127   file data

fs_root_t = 16 entries of 28 bytes (name[16], type u8, 3 pad, block u32,
size u32), then entry_count, magic, version, generation, bitmap_checksum and
checksum. Both checksums are 32-bit FNV-1a; the root checksum covers every
byte before the checksum field itself.

Usage:
    mkangelfs.py out.img /NAME.EXT=srcfile [/OTHER.EXT=srcfile ...]
    mkangelfs.py --list out.img
"""

import struct
import sys

BLOCK_SIZE = 512
BLOCK_COUNT = 128
MAX_ENTRIES = 16
NAME_LEN = 16

ROOT_BLOCK = 0
BITMAP_BLOCK = 1
BACKUP_BLOCK = 2
FIRST_DATA_BLOCK = 3

FS_MAGIC = 0x414E474C
FS_VERSION = 5
FS_GENERATION = 3

TYPE_FILE = 1
TYPE_DIR = 2

BITMAP_BYTES = (BLOCK_COUNT + 7) // 8
ROOT_STRUCT_BYTES = MAX_ENTRIES * 28 + 5 * 4 + 4  # 472


def fnv1a(data, value=2166136261):
    for byte in data:
        value = (value ^ byte) * 16777619 & 0xFFFFFFFF
    return value


def build(entries, payloads):
    """entries: list of (name bytes, type, block, size); payloads: {block: bytes}"""
    image = bytearray(BLOCK_SIZE * BLOCK_COUNT)
    bitmap = bytearray(BITMAP_BYTES)

    def mark(block, count=1):
        for offset in range(count):
            index = block + offset
            bitmap[index // 8] |= 1 << (index % 8)

    mark(ROOT_BLOCK)
    mark(BITMAP_BLOCK)
    mark(BACKUP_BLOCK)

    for block, content in payloads.items():
        image[block * BLOCK_SIZE:block * BLOCK_SIZE + len(content)] = content
        mark(block, (len(content) + BLOCK_SIZE - 1) // BLOCK_SIZE)

    bitmap_checksum = fnv1a(bitmap)

    root = bytearray()
    for index in range(MAX_ENTRIES):
        if index < len(entries):
            name, entry_type, block, size = entries[index]
            root += name + b"\x00" * (NAME_LEN - len(name))
            root += struct.pack("<B", entry_type) + b"\x00\x00\x00"
            root += struct.pack("<II", block, size)
        else:
            root += b"\x00" * 28
    root += struct.pack("<IIIII", len(entries), FS_MAGIC, FS_VERSION,
                        FS_GENERATION, bitmap_checksum)
    root += struct.pack("<I", fnv1a(root))
    assert len(root) == ROOT_STRUCT_BYTES, len(root)

    image[ROOT_BLOCK * BLOCK_SIZE:ROOT_BLOCK * BLOCK_SIZE + len(root)] = root
    image[BACKUP_BLOCK * BLOCK_SIZE:BACKUP_BLOCK * BLOCK_SIZE + len(root)] = root
    image[BITMAP_BLOCK * BLOCK_SIZE:BITMAP_BLOCK * BLOCK_SIZE + len(bitmap)] = bitmap
    return image


def parse_metadata(data):
    """Validates the checksums and returns (entries, generation)."""
    root = data[0:ROOT_STRUCT_BYTES]
    stored = struct.unpack_from("<I", root, ROOT_STRUCT_BYTES - 4)[0]
    if fnv1a(root[:ROOT_STRUCT_BYTES - 4]) != stored:
        raise SystemExit("root checksum mismatch")

    count, magic, version, generation, bitmap_checksum = struct.unpack_from("<5I", root, 448)
    if magic != FS_MAGIC:
        raise SystemExit(f"bad magic {magic:#x}")
    if version != FS_VERSION:
        raise SystemExit(f"unexpected version {version}")

    bitmap = data[BLOCK_SIZE:BLOCK_SIZE + BITMAP_BYTES]
    if fnv1a(bitmap) != bitmap_checksum:
        raise SystemExit("bitmap checksum mismatch")

    entries = []
    for index in range(count):
        offset = index * 28
        name = root[offset:offset + NAME_LEN].split(b"\x00")[0]
        entry_type = root[offset + NAME_LEN]
        block, size = struct.unpack_from("<II", root, offset + 20)
        entries.append((name, entry_type, block, size))
    return entries, generation


def cmd_list(path):
    with open(path, "rb") as handle:
        data = handle.read()

    entries, generation = parse_metadata(data)
    print(f"{path}: {len(entries)} entries, generation {generation}, checksums ok")
    for name, entry_type, block, size in entries:
        kind = "dir " if entry_type == TYPE_DIR else "file"
        print(f"  {kind} {name.decode(errors='replace'):20s} block={block:3d} size={size}")
        if entry_type == TYPE_FILE and 0 < size <= 200:
            content = data[block * BLOCK_SIZE:block * BLOCK_SIZE + size]
            print(f"       {content!r}")
    return 0


def main(argv):
    if len(argv) >= 3 and argv[1] == "--list":
        return cmd_list(argv[2])

    if len(argv) < 2:
        print(__doc__)
        return 1

    output = argv[1]
    files = []

    for spec in argv[2:]:
        if "=" not in spec:
            print(f"bad file spec (expected /NAME=file): {spec}", file=sys.stderr)
            return 1
        name, source = spec.split("=", 1)
        if not name.startswith("/"):
            print(f"path must be absolute: {name}", file=sys.stderr)
            return 1
        encoded = name.encode()
        if len(encoded) >= NAME_LEN:
            print(f"name too long (max {NAME_LEN - 1} bytes): {name}", file=sys.stderr)
            return 1
        with open(source, "rb") as handle:
            files.append((encoded, handle.read()))

    entries = [(b"/", TYPE_DIR, 0, 0)]
    payloads = {}
    next_block = FIRST_DATA_BLOCK

    for name, content in files:
        blocks = (len(content) + BLOCK_SIZE - 1) // BLOCK_SIZE
        start = next_block
        if blocks and start + blocks > BLOCK_COUNT:
            print(f"image full, cannot fit {name.decode(errors='replace')}", file=sys.stderr)
            return 1
        if blocks:
            payloads[start] = content
            next_block += blocks
        entries.append((name, TYPE_FILE, start if blocks else 0, len(content)))

    image = build(entries, payloads)
    with open(output, "wb") as handle:
        handle.write(image)

    print(f"wrote {output}: {len(image)} bytes, {len(entries)} entries")
    for index, (name, _, block, size) in enumerate(entries):
        print(f"  [{index}] {name.decode(errors='replace'):16s} block={block:3d} size={size}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
