#!/usr/bin/env python3
"""Boot AngelOS headless and dump the VGA text screen as text plus colours.

Usage: python3 tools/screen_dump.py [marker] [timeout-seconds] [key-script] [--runs]

The default marker is "[boot] ui_run", i.e. the desktop is on screen.
"--runs" prints every row as foreground/background colour runs, which is what
you want when checking syntax colouring. ANGELOS_ISO / ANGELOS_HDD override the
images that get booted.
The optional key script is a comma separated list of QEMU "sendkey" names and
"sleep:N" pauses, replayed through the monitor before the dump, e.g.

    python3 tools/screen_dump.py "[boot] ui_run" 90 \\
        "tab,sleep:1,down,sleep:1,ret,sleep:4,esc,sleep:3"
"""
import os
import re
import socket
import subprocess
import sys
import time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
MON = "/tmp/angelos-monitor.sock"
SERIAL = "/tmp/angelos-screen-serial.log"

COLORS = [
    "black", "blue", "green", "cyan", "red", "magenta", "brown", "lgray",
    "dgray", "lblue", "lgreen", "lcyan", "lred", "lmagenta", "yellow", "white",
]


def wait_for(marker, path, timeout):
    start = time.time()
    while time.time() - start < timeout:
        try:
            with open(path, "r", errors="replace") as handle:
                if marker in handle.read():
                    return True
        except OSError:
            pass
        time.sleep(0.5)
    return False


def monitor_socket(path, timeout=60):
    start = time.time()
    while time.time() - start < timeout:
        if os.path.exists(path):
            try:
                sock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
                sock.settimeout(15)
                sock.connect(path)
                drain(sock)                 # banner and first prompt
                return sock
            except OSError:
                pass
        time.sleep(0.5)
    raise SystemExit("monitor socket never became available")


def drain(sock):
    """Read whatever is pending until the socket goes quiet."""
    sock.settimeout(0.4)
    data = b""
    while True:
        try:
            chunk = sock.recv(65536)
        except socket.timeout:
            break
        if not chunk:
            break
        data += chunk
    return data


def command(sock, text, settle=0.6):
    """Send one monitor command and return everything it prints."""
    drain(sock)
    sock.settimeout(settle)
    sock.sendall((text + "\n").encode())
    data = b""
    while True:
        try:
            chunk = sock.recv(65536)
        except socket.timeout:
            break
        if not chunk:
            break
        data += chunk
    return data.decode("latin-1")


def key_settle():
    """Delay between injected keystrokes. KEY_SETTLE=0.03 mimics fast typing."""
    try:
        return float(os.environ.get("KEY_SETTLE", "0.6"))
    except ValueError:
        return 0.6


def vga_bytes(sock, address="0xb8000"):
    out = command(sock, "xp /4000xb %s" % address, settle=3.0)
    values = []
    for line in out.splitlines():
        if ":" not in line:
            continue
        payload = line.split(":", 1)[1]
        values.extend(int(token, 16) for token in re.findall(r"0x[0-9a-fA-F]+", payload))
    return values


def cell_address(serial_path):
    """Graphical builds keep the 80x25 cell buffer in kernel RAM and print
    its address on the serial console; text builds still use 0xB8000."""
    try:
        with open(serial_path, "r", errors="replace") as handle:
            found = re.findall(r"\[gfx\] cells=(0x[0-9a-fA-F]+)", handle.read())
    except OSError:
        found = []
    return found[-1] if found else "0xb8000"


def main():
    # "--runs" prints every row as foreground/background colour runs instead of
    # one background colour per row. Handy for checking syntax colouring.
    show_runs = "--runs" in sys.argv
    args = [a for a in sys.argv[1:] if a != "--runs"]

    marker = args[0] if len(args) > 0 else "[boot] ui_run"
    timeout = int(args[1]) if len(args) > 1 else 90
    key_script = args[2] if len(args) > 2 else ""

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
        ]
        + (["-cpu", os.environ["QEMU_CPU"]] if os.environ.get("QEMU_CPU") else []),
        cwd=ROOT,
        stdout=subprocess.DEVNULL,
        stderr=subprocess.DEVNULL,
    )

    try:
        if not wait_for(marker, SERIAL, timeout):
            print("marker %r not seen within %ss" % (marker, timeout))
            try:
                with open(SERIAL, "r", errors="replace") as handle:
                    print(handle.read()[-2000:])
            except OSError:
                pass
            return

        sock = monitor_socket(MON)
        if key_script:
            settle = key_settle()
            for token in key_script.split(","):
                token = token.strip()
                if not token:
                    continue
                if token.startswith("sleep:"):
                    time.sleep(float(token[6:]))
                else:
                    command(sock, "sendkey " + token, settle=settle)
            time.sleep(2)
        raw = vga_bytes(sock, cell_address(SERIAL))
        command(sock, "quit")
    finally:
        proc.wait(timeout=20)

    if len(raw) < 4000:
        print("short VGA dump: %d bytes" % len(raw))
        return

    print("screen after %r" % marker)
    print("=" * 78)
    if show_runs:
        for row in range(25):
            parts = []
            run_text = ""
            run_fg = run_bg = None
            for col in range(80):
                char = raw[(row * 80 + col) * 2]
                attr = raw[(row * 80 + col) * 2 + 1]
                fg = attr & 0x0F
                bg = (attr >> 4) & 0x0F
                text = chr(char) if 32 <= char < 127 else " "
                if (fg, bg) != (run_fg, run_bg):
                    if run_text.strip():
                        parts.append("[%s/%s]%r" % (COLORS[run_fg], COLORS[run_bg], run_text))
                    run_text, run_fg, run_bg = text, fg, bg
                else:
                    run_text += text
            if run_text.strip():
                parts.append("[%s/%s]%r" % (COLORS[run_fg], COLORS[run_bg], run_text))
            print("%2d %s" % (row, "  ".join(parts)))
    else:
        for row in range(25):
            cells = []
            backgrounds = set()
            for col in range(80):
                char = raw[(row * 80 + col) * 2]
                attr = raw[(row * 80 + col) * 2 + 1]
                fg = attr & 0x0F
                # With blink disabled bit 7 of the attribute is background intensity,
                # so backgrounds cover all 16 palette entries too.
                bg = (attr >> 4) & 0x0F
                backgrounds.add(bg)
                cells.append(chr(char) if 32 <= char < 127 else " ")
            line = "".join(cells).rstrip()
            tag = ",".join(COLORS[b] for b in sorted(backgrounds))
            print("%2d [%-24s] %s" % (row, tag, line))
    print("=" * 78)


if __name__ == "__main__":
    main()
