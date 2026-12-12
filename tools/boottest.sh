#!/bin/bash
# Headless boot test: start QEMU, wait, screenshot, quit, show serial log.
set -u
cd /root/PoternX || exit 1
mkdir -p build
rm -f build/serial.log build/shot.ppm
pkill -f 'qemu-system-x86_64.*poternx' 2>/dev/null
sleep 0.3
qemu-system-x86_64 -machine pc -m 256M -device virtio-vga -no-reboot -no-shutdown \
  -display none -drive file=build/poternx.img,format=raw,if=ide -boot c \
  -serial file:build/serial.log \
  -monitor tcp:127.0.0.1:4555,server,nowait >/tmp/qemu.out 2>&1 &
QPID=$!
sleep "${1:-3}"
python3 tools/monitor.py 4555 "screendump /root/PoternX/build/shot.ppm" "info registers" "quit" >/tmp/monitor.out 2>&1
sleep 0.5
kill $QPID 2>/dev/null
wait $QPID 2>/dev/null
echo "===== serial ====="
cat build/serial.log 2>/dev/null || echo "(no serial output)"
echo
echo "===== monitor ====="
head -30 /tmp/monitor.out
ls -l build/shot.ppm 2>/dev/null
