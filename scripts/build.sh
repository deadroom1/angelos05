#!/usr/bin/env bash
# AngelOS / Metro-OS build helper.
#
# Intended to be run inside WSL or a native Linux environment.
# From Windows:   wsl bash scripts/build.sh iso
# From WSL:       ./scripts/build.sh iso
#
# Arguments are forwarded to make. With no argument the default goal (all,
# i.e. metro.bin) is built. Extra options such as -j4 also pass through.
set -uo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT" || { echo "cannot enter $ROOT" >&2; exit 1; }

# Only the tools actually needed for the requested target are mandatory.
need=(nasm gcc g++ ld)
case "${1:-all}" in
  iso|run|debug|verify) need+=(grub-mkrescue) ;;
esac

missing=()
for tool in "${need[@]}"; do
  command -v "$tool" >/dev/null 2>&1 || missing+=("$tool")
done

if [ ${#missing[@]} -gt 0 ]; then
  echo "error: missing build tools: ${missing[*]}" >&2
  echo "install with: sudo apt install build-essential nasm grub-pc-bin grub-common xorriso mtools qemu-system-x86 gcc-multilib g++-multilib" >&2
  exit 127
fi

# A 32-bit capable GCC is required for -m32 freestanding objects.
if ! echo 'int main(void){return 0;}' | gcc -m32 -x c - -o /tmp/angelos-m32-check 2>/dev/null; then
  echo "error: gcc cannot target 32-bit (-m32). Install gcc-multilib / g++-multilib." >&2
  exit 127
fi
rm -f /tmp/angelos-m32-check

exec make "$@"
