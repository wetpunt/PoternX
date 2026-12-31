#!/bin/bash
# Headless boot test (PoternX Zero): start QEMU in VGA text mode, wait,
# quit, and show the serial log. The serial log is the only output channel
# checked; there are no framebuffer screenshots in this build.
set -u
cd "$(dirname "$0")/.." || exit 1
mkdir -p build
rm -f build/serial.log
pkill -f 'qemu-system-x86_64.*poternx' 2>/dev/null
sleep 0.3
qemu-system-x86_64 -machine pc -m 256M -vga std -no-reboot -no-shutdown \
  -display none -drive file=build/poternx.img,format=raw,if=ide -boot c \
  -serial file:build/serial.log \
  -monitor tcp:127.0.0.1:4555,server,nowait >/tmp/qemu.out 2>&1 &
QPID=$!
sleep "${1:-3}"
python3 tools/monitor.py 4555 "info status" "quit" >/tmp/monitor.out 2>&1
sleep 0.5
kill $QPID 2>/dev/null
wait $QPID 2>/dev/null
echo "===== serial ====="
cat build/serial.log 2>/dev/null || echo "(no serial output)"
echo
echo "===== monitor ====="
head -30 /tmp/monitor.out
