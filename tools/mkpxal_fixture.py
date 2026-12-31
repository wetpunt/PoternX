#!/usr/bin/env python3
"""Create a deterministic offline GitHub package fixture for pxal tests.

Produces <out>/<user>/<repo>/{pxac.toml,dist/*,SHA256SUMS} holding two
static ELF64 PoternX userland binaries, in the official pxac/1 format.
Needs only clang and ld.lld (no Rust, no internet).
"""
import argparse
import hashlib
import os
import shutil
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
LINKER = os.path.join(ROOT, "tools", "poternx-user.ld")


def make_source(name, message):
    return r'''/* Fixture app "%s" for offline pxal verification. */
typedef unsigned long long u64;

static long sys_write(u64 fd, const char *buf, u64 len)
{
    long ret;
    __asm__ volatile("syscall"
                     : "=a"(ret)
                     : "a"(1ULL), "D"(fd), "S"(buf), "d"(len)
                     : "rcx", "r11", "memory");
    return ret;
}

static void sys_exit(long code)
{
    __asm__ volatile("syscall"
                     :
                     : "a"(60ULL), "D"((u64)code)
                     : "rcx", "r11", "memory");
    for (;;) {}
}

void _start(void)
{
    const char msg[] = "%s";
    sys_write(1, msg, sizeof(msg) - 1);
    sys_exit(0);
}
''' % (name, message)


def compile_app(tmp, name, message, clang, ld):
    src = os.path.join(tmp, name + ".c")
    obj = os.path.join(tmp, name + ".o")
    out = os.path.join(tmp, name)
    with open(src, "w", encoding="utf-8") as f:
        f.write(make_source(name, message))
    subprocess.run([
        clang, "-std=gnu11", "-O2", "-ffreestanding", "-fno-builtin",
        "-fno-stack-protector", "-fno-pic", "-fno-pie", "-mno-red-zone",
        "-mgeneral-regs-only", "-mcmodel=small", "-mno-sse", "-mno-mmx",
        "-mno-avx", "-fno-asynchronous-unwind-tables",
        "-c", src, "-o", obj,
    ], check=True)
    subprocess.run([
        ld, "-nostdlib", "-static", "-T", LINKER, "-o", out, obj,
    ], check=True)
    with open(out, "rb") as f:
        return f.read()


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--out", required=True)
    ap.add_argument("--user", default="demo")
    ap.add_argument("--repo", default="demoapp")
    ap.add_argument("--clang", default="clang")
    ap.add_argument("--ld", default="ld.lld")
    args = ap.parse_args()

    repo_dir = os.path.join(os.path.abspath(args.out), args.user, args.repo)
    dist = os.path.join(repo_dir, "dist")
    shutil.rmtree(repo_dir, ignore_errors=True)
    os.makedirs(dist)

    with tempfile.TemporaryDirectory() as tmp:
        binaries = [
            ("app_one", "pxal fixture app_one\\n"),
            ("app_two", "pxal fixture app_two\\n"),
        ]
        sums = []
        for name, msg in binaries:
            data = compile_app(tmp, name, msg, args.clang, args.ld)
            with open(os.path.join(dist, name), "wb") as f:
                f.write(data)
            sums.append("%s  %s\n" % (hashlib.sha256(data).hexdigest(), name))
        with open(os.path.join(dist, "SHA256SUMS"), "w", encoding="utf-8") as f:
            f.writelines(sums)

    manifest = """format = "poternx-pxac/1"

[app]
name = "%s"
version = "0.1.0"
author = "PoternX Test"
license = "MIT"
target = "poternx-x86_64"
description = "Offline fixture package for pxal"

[[package]]
name = "app_one"
binaries = ["app_one"]
description = "First fixture binary"

[[package]]
name = "app_two"
binaries = ["app_two"]
description = "Second fixture binary"
""" % args.repo
    with open(os.path.join(repo_dir, "pxac.toml"), "w", encoding="utf-8") as f:
        f.write(manifest)
    shutil.copyfile(os.path.join(dist, "SHA256SUMS"), os.path.join(repo_dir, "SHA256SUMS"))
    shutil.copyfile(os.path.join(repo_dir, "pxac.toml"), os.path.join(dist, "pxac.toml"))
    print("fixture: %s (%s/%s)" % (repo_dir, args.user, args.repo))
    return 0


if __name__ == "__main__":
    sys.exit(main())
