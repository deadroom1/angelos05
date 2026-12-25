#!/usr/bin/env python3
"""Reconstruct the on-screen text of a graphical AngelOS build from pixels.

The fb_* UI labels are real framebuffer pixels, so the cell dump cannot see
them any more.  This tool boots the ISO headless, takes a QEMU screendump and
re-reads every 80x25 cell by matching its 8x16 glyph against the kernel font
(UI/graphic/font.cpp).

Usage: python3 tools/fb_dump.py [marker] [timeout-seconds] [key-script]

Same key-script syntax as screen_dump.py, e.g.

    python3 tools/fb_dump.py "[boot] ui_run" 120 "tab,sleep:1"
"""
import os
import re
import socket
import subprocess
import sys
import time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
MON = "/tmp/angelos-fbdump-mon.sock"
SERIAL = "/tmp/angelos-fbdump-serial.log"
FONT_C = os.path.join(ROOT, "UI", "graphic", "font.cpp")


def load_font():
    """Parse the 4096 byte font8x16 array out of font.cpp."""
    with open(FONT_C, "r") as handle:
        source = handle.read()
    start = source.find("font8x16[4096]")
    if start < 0:
        raise SystemExit("font8x16 not found in %s" % FONT_C)
    body = source[start:source.find("};", start)]
    body = re.sub(r"/\*.*?\*/", "", body, flags=re.S)  # drop /* 0xNN */ tags
    data = bytes(int(tok, 16) for tok in re.findall(r"0x[0-9A-Fa-f]{2}", body))
    if len(data) != 4096:
        raise SystemExit("font parse produced %d bytes, expected 4096" % len(data))
    return [data[i:i + 16] for i in range(0, 4096, 16)]


def ppm_read(path):
    with open(path, "rb") as handle:
        data = handle.read()
    pos, toks = 0, []
    while len(toks) < 4:
        if data[pos:pos + 1] == b"#":
            while data[pos:pos + 1] not in (b"\n", b""):
                pos += 1
            pos += 1
            continue
        start = pos
        while pos < len(data) and data[pos:pos + 1] not in b" \t\r\n":
            pos += 1
        toks.append(data[start:pos])
        if len(toks) < 4:
            while pos < len(data) and data[pos:pos + 1] in b" \t\r\n":
                pos += 1
        else:
            if data[pos:pos + 2] == b"\r\n":
                pos += 2
            elif pos < len(data):
                pos += 1
    width, height = int(toks[1]), int(toks[2])
    return width, height, data[pos:]


def wait_for(marker, timeout):
    start = time.time()
    while time.time() - start < timeout:
        try:
            with open(SERIAL, "r", errors="replace") as handle:
                if marker in handle.read():
                    return True
        except OSError:
            pass
        time.sleep(0.5)
    return False


def monitor_socket():
    start = time.time()
    while time.time() - start < 60:
        try:
            sock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
            sock.settimeout(15)
            sock.connect(MON)
            time.sleep(0.3)
            try:
                sock.recv(65536)
            except OSError:
                pass
            return sock
        except OSError:
            time.sleep(0.5)
    raise SystemExit("monitor socket never became available")


def command(sock, text, settle=0.5):
    sock.sendall((text + "\n").encode())
    time.sleep(settle)


def hamming(left, right):
    return sum(bin(a ^ b).count("1") for a, b in zip(left, right))


def glyph_bits(lums):
    """16x8 on/off bitmap from the glyph luminances.

    The block background is the median; the foreground is the far extreme,
    which works for light-on-dark and dark-on-light text alike."""
    flat = sorted(lums)
    background = flat[len(flat) // 2]
    lo, hi = flat[0], flat[-1]
    if hi - lo < 45:
        return None                      # blank cell
    if background > (lo + hi) / 2:
        threshold = (background + lo) / 2   # dark text on light bg
        bits = [1 if value < threshold else 0 for value in lums]
    else:
        threshold = (background + hi) / 2   # light text on dark bg
        bits = [1 if value > threshold else 0 for value in lums]
    if sum(bits) == 0:
        return None
    rows = []
    for y in range(16):
        byte = 0
        for x in range(8):
            if bits[y * 8 + x]:
                byte |= 0x80 >> x
        rows.append(byte)
    return bytes(rows)


def decode_cell(block, font):
    bits = glyph_bits(block)
    if bits is None:
        return " "
    if bits == b"\x00" * 16:
        return " "
    best_char, best_distance = "?", 99
    for code in range(32, 127):
        distance = hamming(bits, font[code])
        if distance < best_distance:
            best_char, best_distance = chr(code), distance
    return best_char if best_distance <= 14 else "?"


def main():
    args = sys.argv[1:]
    marker = args[0] if len(args) > 0 else "[boot] ui_run"
    timeout = int(args[1]) if len(args) > 1 else 120
    key_script = args[2] if len(args) > 2 else ""

    font = load_font()

    for path in (MON, SERIAL):
        if os.path.exists(path):
            os.remove(path)

    iso = os.environ.get("ANGELOS_ISO") or os.path.join(ROOT, "metro-os.iso")
    hdd = os.environ.get("ANGELOS_HDD") or os.path.join(ROOT, "angelos-hdd.img")
    proc = subprocess.Popen(
        [
            "qemu-system-i386", "-vga", "std", "-display", "none", "-boot", "d",
            "-cdrom", iso,
            "-drive", "file=%s,format=raw,if=ide,index=0,media=disk" % hdd,
            "-m", "256M",
            "-serial", "file:" + SERIAL,
            "-monitor", "unix:%s,server,nowait" % MON,
        ],
        cwd=ROOT,
        stdout=subprocess.DEVNULL,
        stderr=subprocess.DEVNULL,
    )

    try:
        if not wait_for(marker, timeout):
            print("marker %r not seen within %ss" % (marker, timeout))
            try:
                with open(SERIAL, "r", errors="replace") as handle:
                    print(handle.read()[-2000:])
            except OSError:
                pass
            return

        sock = monitor_socket()
        if key_script:
            for token in key_script.split(","):
                token = token.strip()
                if not token:
                    continue
                if token.startswith("sleep:"):
                    time.sleep(float(token[6:]))
                else:
                    command(sock, "sendkey " + token, settle=0.6)
            time.sleep(2)

        ppm = "/tmp/angelos-fbdump.ppm"
        try:
            os.remove(ppm)
        except OSError:
            pass
        command(sock, "screendump %s" % ppm, settle=1.5)
        command(sock, "quit")
    finally:
        proc.wait(timeout=20)

    width, height, pixels = ppm_read(ppm)
    cell_w = width // 80
    cell_h = height // 25
    off_x = (cell_w - 8) // 2
    off_y = (cell_h - 16) // 2

    print("screen after %r  (%dx%d, cell %dx%d)" %
          (marker, width, height, cell_w, cell_h))
    print("=" * 78)
    for row in range(25):
        line = []
        for col in range(80):
            block = []
            for gy in range(16):
                y = row * cell_h + off_y + gy
                for gx in range(8):
                    x = col * cell_w + off_x + gx
                    off = (y * width + x) * 3
                    red, green, blue = pixels[off], pixels[off + 1], pixels[off + 2]
                    block.append(0.299 * red + 0.587 * green + 0.114 * blue)
            line.append(decode_cell(block, font))
        print("%2d %s" % (row, "".join(line).rstrip()))
    print("=" * 78)


if __name__ == "__main__":
    main()
