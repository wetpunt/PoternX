#!/usr/bin/env bash
# Offline verification for PoternX Zero: clean build, full regression in
# VGA text mode (make test), and a check that the image has no graphics
# driver or framebuffer code left behind.
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"

echo "== PoternX Zero offline verify =="

echo "[1/3] clean build"
make clean >/dev/null
make -j4

echo "[2/3] regression in VGA text mode (TAP, local HTTP/DNS, no internet)"
make test 2>&1 | tee /tmp/poternx-offline-test.log
grep -q '^PASS$' /tmp/poternx-offline-test.log

echo "[3/3] no graphics code in the kernel image"
if nm build/PoternX_Kernel.elf | grep -qiE ' (gfx_|gui_|ui_|vgpu_|virtio_gpu|bootanim_|apps_)'; then
    echo "FAIL graphics symbols present in kernel"
    exit 1
fi
echo "PASS offline_verify"
