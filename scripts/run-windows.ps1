# Runs AngelOS with the Windows build of QEMU.
#
# WSLg occasionally fails to render GUI windows: the taskbar shows a phantom
# "[WARN: COPY MODE]" entry and no window ever appears, no matter what is run
# inside WSL. QEMU installed on Windows itself opens a normal window and does
# not depend on WSLg at all.
#
# Usage:
#   powershell -ExecutionPolicy Bypass -File scripts\run-windows.ps1

$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent $PSScriptRoot
$iso = Join-Path $root 'metro-os.iso'
$hdd = Join-Path $root 'angelos-hdd.img'

$qemu = @(
    (Join-Path $env:ProgramFiles 'qemu\qemu-system-i386.exe'),
    (Join-Path ${env:ProgramFiles(x86)} 'qemu\qemu-system-i386.exe'),
    'C:\qemu\qemu-system-i386.exe'
) | Where-Object { $_ -and (Test-Path $_) } | Select-Object -First 1

if (-not $qemu) {
    Write-Host 'QEMU for Windows was not found.'
    Write-Host 'Install it with:  winget install -e --id qemu.qemu'
    exit 1
}

if (-not (Test-Path $iso) -or -not (Test-Path $hdd)) {
    Write-Host 'Building metro-os.iso and angelos-hdd.img inside WSL ...'
    Push-Location $root
    try {
        & wsl.exe -e bash -lc 'make iso image'
        if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
    } finally {
        Pop-Location
    }
}

Write-Host "Booting $iso with $qemu"
& $qemu -vga std -display gtk,gl=off `
    -boot d `
    -cdrom $iso `
    -drive "file=$hdd,format=raw,if=ide,index=0,media=disk" `
    -m 256M
