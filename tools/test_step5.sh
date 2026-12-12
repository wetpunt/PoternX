#!/usr/bin/env bash
set -euo pipefail

ROOT=/root/PoternX
WIN_IMPL=/mnt/c/Users/Admin/AppData/Local/Temp/opencode/poternx-tools

echo "== step 5 only =="
mkdir -p "$WIN_IMPL"
cp -f "$ROOT"/tools/win/* "$WIN_IMPL"/
cp -f "$ROOT"/PoternX_Kernel/include/notofont.h "$WIN_IMPL/notofont.h"

rm -f "$WIN_IMPL/verify_visible.done" "$WIN_IMPL/verify_visible_wrapper.log"
(
    cd "$WIN_IMPL"
    timeout 900 cmd.exe /c run_verify_visible_task.cmd </dev/null >/dev/null 2>&1 || true
)

status=""
if [ -f "$WIN_IMPL/verify_visible.done" ]; then
    status=$(tr -d '\r\n' < "$WIN_IMPL/verify_visible.done")
fi
cat "$WIN_IMPL/verify_visible_wrapper.log" 2>/dev/null || true
echo "STATUS=$status"
[ "$status" = "VISIBLE_PASS" ]
grep -q 'Ring3Http    : True' "$WIN_IMPL/verify_visible_wrapper.log"
grep -q 'HttpLog      : True' "$WIN_IMPL/verify_visible_wrapper.log"
grep -q 'TealGui      : True' "$WIN_IMPL/verify_visible_wrapper.log"
grep -q 'OpencodeOcr  : True' "$WIN_IMPL/verify_visible_wrapper.log"
echo "PASS step5"
