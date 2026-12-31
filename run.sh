#!/usr/bin/env bash
# Boot PoternX Zero in QEMU (VGA text 80x25 + serial). Extra arguments are passed to QEMU.
set -e
cd "$(dirname "$0")"

make
# No -no-reboot: the shell's "reboot" resets the machine and QEMU should
# boot it again instead of freezing.
exec qemu-system-x86_64 \
    -machine pc -m 256M -vga std \
    -device isa-debug-exit,iobase=0xf4,iosize=0x04 \
    -drive file=build/poternx.img,format=raw,if=ide -boot c \
    -serial stdio "$@"
