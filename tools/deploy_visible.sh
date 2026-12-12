#!/usr/bin/env bash
set -euo pipefail

SRC=/root/PoternX/build/poternx.img
DST=${1:-/mnt/c/Users/Admin/AppData/Local/Temp/opencode/poternx.img}

[ -f "$SRC" ] || { echo "deploy: missing $SRC" >&2; exit 1; }
[ -f "$DST" ] || { echo "deploy: missing $DST" >&2; exit 1; }

# Only boot + stage2 + kernel (LBA 0..4095). Userfs v3 slots at LBA
# 4096/4384, commit header at LBA 4672 and everything after them are left
# untouched; a legacy v2 snapshot in the target image is migrated by the
# kernel on boot.
dd if="$SRC" of="$DST" bs=512 count=4096 conv=notrunc status=none
truncate -s 2392576 "$DST"

echo "deploy: boot area written to $DST"
stat -c 'size=%s' "$DST"
