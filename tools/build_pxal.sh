#!/usr/bin/env bash
# Generate the kernel-embedded pxal ELF header.  Uses the Rust musl build
# when a toolchain is available; otherwise falls back to a small C stub so a
# plain `make` never requires Rust.
set -euo pipefail

ROOT=$(cd "$(dirname "$0")/.." && pwd)
OUT=${1:?usage: build_pxal.sh output.h}

if command -v cargo >/dev/null 2>&1 \
   && (cd "$ROOT/tools" && cargo build --release --offline --target x86_64-unknown-linux-musl \
        -p pxal --features poternx >/dev/null 2>&1) \
   && [ -f "$ROOT/tools/target/x86_64-unknown-linux-musl/release/pxal" ]; then
    python3 "$ROOT/tools/mkheader.py" \
        "$ROOT/tools/target/x86_64-unknown-linux-musl/release/pxal" "$OUT" pxal_elf
else
    mkdir -p "$ROOT/build/obj"
    clang -std=gnu11 -O2 -ffreestanding -fno-builtin -fno-stack-protector \
        -fno-pic -fno-pie -mno-red-zone -mgeneral-regs-only -mcmodel=small \
        -mno-sse -mno-mmx -mno-avx -fno-asynchronous-unwind-tables \
        -c "$ROOT/tools/userland/pxal_stub.c" -o "$ROOT/build/obj/pxal_stub.o"
    ld.lld -nostdlib -static -T "$ROOT/tools/poternx-user.ld" \
        -o "$ROOT/build/pxal.elf" "$ROOT/build/obj/pxal_stub.o"
    python3 "$ROOT/tools/mkheader.py" "$ROOT/build/pxal.elf" "$OUT" pxal_elf
fi
