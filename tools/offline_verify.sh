#!/usr/bin/env bash
set -euo pipefail

ROOT=/root/PoternX
WIN_IMPL=/mnt/c/Users/Admin/AppData/Local/Temp/opencode/poternx-tools
WIN_IMG=/mnt/c/Users/Admin/AppData/Local/Temp/opencode/poternx.img

echo "== PoternX offline verify =="

cd "$ROOT"

echo "[1/5] clean build"
make clean >/dev/null
make -j4

echo "[2/5] offline regression (TAP, local HTTP/DNS, no internet)"
make test 2>&1 | tee /tmp/poternx-offline-test.log
grep -q '^PASS$' /tmp/poternx-offline-test.log

echo "[3/5] deploy boot area, preserve userfs snapshots and /opencode"
bash tools/deploy_visible.sh "$WIN_IMG"

echo "[4/5] stage Windows-side verifier"
mkdir -p "$WIN_IMPL"
cp -f "$ROOT"/tools/win/* "$WIN_IMPL"/
cp -f "$ROOT"/PoternX_Kernel/include/notofont.h "$WIN_IMPL/notofont.h"

echo "[5/5] relaunch visible QEMU and verify GUI / HTTP / ring-3"
rm -f "$WIN_IMPL/verify_visible.done" "$WIN_IMPL/verify_visible_wrapper.log"
(
    cd "$WIN_IMPL"
    timeout 900 cmd.exe /c run_verify_visible_task.cmd </dev/null >/dev/null 2>&1 || true
)

status=""
if [ -f "$WIN_IMPL/verify_visible.done" ]; then
    status=$(tr -d '\r\n' < "$WIN_IMPL/verify_visible.done")
fi

if [ "$status" != "VISIBLE_PASS" ]; then
    (
        cd "$WIN_IMPL"
        timeout 60 powershell.exe -NoProfile -ExecutionPolicy Bypass \
            -File stop_visible.ps1 </dev/null >/dev/null 2>&1 || true
    )
fi

cat "$WIN_IMPL/verify_visible_wrapper.log" 2>/dev/null || true
if [ "$status" != "VISIBLE_PASS" ]; then
    echo "FAIL visible verifier status: ${status:-missing}"
    exit 1
fi

grep -q 'Ring3Http    : True' "$WIN_IMPL/verify_visible_wrapper.log"
grep -q 'HttpLog      : True' "$WIN_IMPL/verify_visible_wrapper.log"
grep -q 'TealGui      : True' "$WIN_IMPL/verify_visible_wrapper.log"
grep -q 'OpencodeOcr  : True' "$WIN_IMPL/verify_visible_wrapper.log"

echo "PASS offline_verify"
