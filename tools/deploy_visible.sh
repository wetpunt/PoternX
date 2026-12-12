#!/usr/bin/env bash
set -euo pipefail

SRC=/root/PoternX/build/poternx.img
DST=${1:-/mnt/c/Users/Admin/AppData/Local/Temp/opencode/poternx.img}

[ -f "$SRC" ] || { echo "deploy: missing $SRC" >&2; exit 1; }
[ -f "$DST" ] || { echo "deploy: missing $DST" >&2; exit 1; }

# Only boot + stage2 + kernel (LBA 0..4095). Userfs slots at LBA 4096/4224,
# commit header at LBA 4352 and everything after them are left untouched.
dd if="$SRC" of="$DST" bs=512 count=4096 conv=notrunc status=none
truncate -s 2228736 "$DST"

echo "deploy: boot area written to $DST"
stat -c 'size=%s' "$DST"
