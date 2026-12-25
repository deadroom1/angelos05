# AngelOS
### Build: AG-0.05 | Powered by Metro-OS Kernel

AngelOS is an experimental 32-bit x86 operating system written in C, C++, and x86 assembly. It boots from GRUB (Multiboot2) and includes a framebuffer (Breeze-style) graphical desktop, a terminal console, basic commands, an AngelFS/FAT32 storage layer, and a small set of GUI applications. The project is a learning-focused kernel/OS prototype in a classic minimalist desktop style.

---

## Poster

![ANGELOS Poster](img/poster1.png)

## Programmer

![DEADROOM Boot Screen](img/deadroom.jpg)

## Kernel

![KERNEL POSTER](img/poster.png)

## KernelLoader

![KL 0.01 Logo](img/kllogo.png)

---

## Screenshots (current build)

| Desktop | Settings | Resolution submenu | File Manager |
|---|---|---|---|
| ![Desktop](Screenshot/desktop.png) | ![Settings](Screenshot/settings.png) | ![Resolution](Screenshot/settings-resolution.png) | ![File Manager](Screenshot/file-manager.png) |

---

## Current Highlights

- Multiboot2 boot with framebuffer handoff (GRUB)
- Framebuffer GUI renderer (`fb_*`) + VGA text-cell compatibility layer
- Breeze-style desktop: window chrome, menus, taskbar/clock, dialogs
- GUI apps: Notepad, File Manager, Task Manager, Registry Editor, Settings
- AngelFS (primary) + FAT32 (secondary) filesystem support
- Default boot resolution: **800x600**; selectable in Settings (`1024x768` real, `800x600` real, `1280x720` demo)
- Resolution setting saved to `/SETTINGS.CFG` and applied on boot
- Runtime resolution switch: Bochs/QEMU BGA first, VBE BIOS real-mode thunk fallback (real-hardware path needs testing)

---

## Desktop and Applications

- **File Manager**: GUI file browser (browse/open/create/delete), About version `0.05`
- **Notepad**: GUI text editor (`Ctrl+S` save, unsaved-exit prompt), About version `0.5`
- **Task Manager**: live tasks/ticks/memory view
- **Registry Editor**: `.RGS` editor, About version `0.05`
- **Settings**: GUI app with Theme submenu, Resolution submenu, checkboxes for clock/help bar, save to `/SETTINGS.CFG`
- **Terminal**: shell/commands in desktop window

---

## Built-in Shell Commands

`help`, `cls/clear`, `dir/ls`, `cd`, `pwd`, `cat`, `ver`, `mem`, `fcheck`, `df`, `fsck`, `time/date`, `cpuinfo`, `echo`, `copy`, `touch`, `mkdir`, `rmdir`, `rm`, `uptime`, `countdown`, `banner`, `restart`, `run`, `ps`, `shutdown`

---

## Repository Structure (main)

```text
AngelOS/
├── arch/i386/      # GDT/IDT/TSS/paging/timer/ports/BGA+VBE
├── boot/           # Multiboot2 boot.asm
├── kernel/         # kernel entry, tasks, usermode, elf
├── UI/             # desktop/window/messagebox + graphic renderer/font
├── apps/           # notepad, files, taskman, registry editor, settings
├── drivers/        # vga/keyboard/serial/ata/acpi
├── fs/             # AngelFS, FAT32, ISO9660, VFS, disk
├── syscalls/       # int 0x80 ABI
├── shell/          # shell
├── user/           # ring-3 programs (ELF)
├── tools/          # build/tools
├── img/            # artwork
├── Screenshot/     # current screenshots
├── Makefile
└── README.md
```

---

## Build / Run

Requirements: `nasm`, `gcc/g++` (`-m32`), `ld`, `grub-mkrescue` + `xorriso` + `mtools`, `qemu-system-i386`.

```bash
make -j4 iso
qemu-system-i386 -m 256M -cdrom metro-os.iso -boot d -vga std
```

Windows (PowerShell):

```powershell
./scripts/run-windows.ps1
```

---

## Notes

- Text-mode fallback is kept for non-framebuffer boot.
- Runtime VBE BIOS resolution switching is implemented as a real-hardware fallback path but still needs testing on real hardware; QEMU BGA path is working.
- License: MIT (`LICENCE`).
