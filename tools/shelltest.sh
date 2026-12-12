#!/bin/bash
# Boot PoternX, drive the shell over the QEMU monitor, then quit.
set -u
cd /root/PoternX || exit 1
mkdir -p build
rm -f build/serial.log build/shot_boot.ppm build/shot_shell.ppm \
      build/shot_gui.ppm build/shot_gui_exit.ppm
pkill -f 'qemu-system-x86_64.*poternx' 2>/dev/null
sleep 0.3

qemu-system-x86_64 -machine pc -m 256M -device virtio-vga -no-reboot -no-shutdown \
  -display none -drive file=build/poternx.img,format=raw,if=ide -boot c \
  -serial file:build/serial.log \
  -monitor tcp:127.0.0.1:4555,server,nowait >/tmp/qemu.out 2>&1 &
QPID=$!
sleep 4

cp /mnt/c/Users/Admin/AppData/Local/Temp/opencode/poternx/tools/shelltest.py tools/ 2>/dev/null
python3 tools/shelltest.py 4555

python3 tools/monitor.py 4555 "info registers" "quit" >/tmp/monitor.out 2>&1
sleep 0.5
kill $QPID 2>/dev/null
wait $QPID 2>/dev/null

echo "===== serial (tail) ====="
tail -45 build/serial.log 2>/dev/null || echo "(no serial output)"
for f in build/shot_boot.ppm build/shot_shell.ppm \
         build/shot_gui.ppm build/shot_gui_exit.ppm; do
  [ -f "$f" ] && python3 tools/ppm2png.py "$f" "${f%.ppm}.png"
done
ls -l build/shot_boot.png build/shot_shell.png \
      build/shot_gui.png build/shot_gui_exit.png 2>/dev/null
