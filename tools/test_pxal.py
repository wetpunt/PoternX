#!/usr/bin/env python3
"""Offline end-to-end verification of PXAC and pxal against a mock GitHub.

Builds both Rust tools (no external crates), creates a deterministic
fixture package, starts tools/pxal_bridge.py in mock mode, and exercises
every required pxal CLI form plus tamper detection and pxac new/build.
"""
import hashlib
import os
import shutil
import socket
import subprocess
import sys
import tempfile
import time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
TOOLS = os.path.join(ROOT, "tools")
HOST_BIN = os.path.join(TOOLS, "target", "release")
MOCK_PORT = 18765
FIXTURES = "/tmp/poternx-pxal-fixtures"
API = "http://127.0.0.1:%d/github" % MOCK_PORT

passed = 0
failed = 0


def check(name, cond, detail=""):
    global passed, failed
    if cond:
        passed += 1
        print("  ok    %s" % name)
    else:
        failed += 1
        print("  FAIL  %s%s" % (name, (": " + detail) if detail else ""))


def run(cmd, cwd=None, env=None):
    e = os.environ.copy()
    if env:
        e.update(env)
    return subprocess.run(cmd, cwd=cwd, env=e, stdout=subprocess.PIPE,
                          stderr=subprocess.STDOUT, text=True, timeout=120)


def pxal(args, root):
    return run([os.path.join(HOST_BIN, "pxal"), "--root", root,
                "--api", API] + args)


def main():
    print("== PXAC / pxal offline verification ==")
    os.makedirs(FIXTURES, exist_ok=True)
    work = tempfile.mkdtemp(prefix="pxal-test-")
    root = os.path.join(work, "apps")
    bridge = None

    try:
        # 1. Build the zero-dependency Rust tools.
        r = run(["cargo", "build", "--release", "--offline"], cwd=TOOLS)
        check("cargo build --release --offline", r.returncode == 0, r.stdout[-600:])

        # 2. Create the deterministic fixture package.
        r = run([sys.executable, os.path.join(TOOLS, "mkpxal_fixture.py"),
                 "--out", FIXTURES])
        check("mkpxal_fixture.py", r.returncode == 0, r.stdout[-600:])
        repo = os.path.join(FIXTURES, "demo", "demoapp", "dist")

        # 3. Start the offline mock GitHub bridge.
        bridge = subprocess.Popen(
            [sys.executable, os.path.join(TOOLS, "pxal_bridge.py"), "mock",
             "--host", "127.0.0.1", "--port", str(MOCK_PORT),
             "--fixtures", FIXTURES],
            stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
        for _ in range(40):
            try:
                with socket.create_connection(("127.0.0.1", MOCK_PORT), 0.2):
                    break
            except OSError:
                time.sleep(0.1)
        check("mock GitHub bridge up", bridge.poll() is None)

        # 4. Version and main install.
        r = pxal(["--version"], root)
        check("pxal --version", r.returncode == 0
              and "pxal 0.1.0" in r.stdout
              and "poternx-x86_64" in r.stdout, r.stdout)
        r = pxal(["-V"], root)
        check("pxal -V", r.returncode == 0 and "target:" in r.stdout, r.stdout)

        r = pxal(["install", "demo/demoapp"], root)
        check("pxal install demo/demoapp", r.returncode == 0
              and "installed 2 package(s), 2 binary(ies)" in r.stdout, r.stdout)
        for name in ("app_one", "app_two"):
            p = os.path.join(root, "bin", name)
            check("installed binary %s" % name, os.path.isfile(p))
        db = os.path.join(root, "db", "demoapp.db")
        check("local DB entry created", os.path.isfile(db))
        if os.path.isfile(db):
            text = open(db, "r", encoding="utf-8").read()
            check("DB has poternx-pxal/1 header", "format=poternx-pxal/1" in text)
            check("DB has metadata", all(k in text for k in
                  ("name=demoapp", "author=PoternX Test", "repo=demo/demoapp",
                   "version=0.1.0", "license=MIT", "target=poternx-x86_64")))
            check("DB has reference hashes", text.count("ref=") == 2)

        # 5. info (local DB and GitHub API query).
        r = pxal(["info", "demoapp"], root)
        check("pxal info <repo-name> (local DB)", r.returncode == 0
              and all(k in r.stdout for k in
                      ("repo:      demo/demoapp", "name:      demoapp",
                       "author:    PoternX Test", "version:   0.1.0",
                       "license:   MIT", "app_one", "app_two")), r.stdout)
        r = pxal(["info", "demo/demoapp"], root)
        check("pxal info <user>/<repo> (GitHub API)", r.returncode == 0
              and "GitHub API" in r.stdout and "app_one" in r.stdout, r.stdout)

        # 6. verify against the release reference hashes.
        r = pxal(["verify", "demoapp"], root)
        check("pxal verify <repo-name>", r.returncode == 0
              and "all 2 installed file(s) match" in r.stdout
              and "GitHub release" in r.stdout, r.stdout)

        # 7. Tamper detection.
        bad = os.path.join(root, "bin", "app_one")
        with open(bad, "ab") as f:
            f.write(b"tampered")
        r = pxal(["verify", "demoapp"], root)
        check("pxal verify detects tampering", r.returncode != 0
              and "MISMATCH" in r.stdout, r.stdout)
        shutil.copyfile(os.path.join(repo, "app_one"), bad)
        r = pxal(["verify", "demoapp"], root)
        check("pxal verify passes after restore", r.returncode == 0, r.stdout)

        # 8. Package selection syntax: colon list and -p flags.
        r = pxal(["install", "demo/demoapp:app_two", "-p", "app_one"], root)
        check("pxal install :pkg -p pkg", r.returncode == 0
              and "installed 2 package(s)" in r.stdout, r.stdout)
        r = pxal(["install", "demo/demoapp:app_one"], root)
        check("pxal install :pkg selection", r.returncode == 0
              and "installed 1 package(s), 1 binary(ies)" in r.stdout, r.stdout)
        r = pxal(["info", "demoapp"], root)
        check("selection recorded in DB", "packages:  app_one" in r.stdout, r.stdout)

        # 9. Checksum mismatch on download is rejected.
        original = open(os.path.join(repo, "app_two"), "rb").read()
        with open(os.path.join(repo, "app_two"), "wb") as f:
            f.write(original + b"bad")
        r = pxal(["install", "demo/demoapp:app_two"], root)
        check("pxal rejects checksum mismatch", r.returncode != 0
              and "checksum mismatch" in r.stdout, r.stdout)
        with open(os.path.join(repo, "app_two"), "wb") as f:
            f.write(original)

        # 10. remove + aliases delete files and DB entry.
        for alias in ("remove", "uninstall", "delete", "rm"):
            r = pxal(["install", "demo/demoapp:app_one"], root)
            check("reinstall before %s" % alias, r.returncode == 0, r.stdout)
            r = pxal([alias, "demoapp"], root)
            check("pxal %s demoapp" % alias, r.returncode == 0
                  and "local database entry deleted" in r.stdout, r.stdout)
            check("%s removed binary" % alias,
                  not os.path.exists(os.path.join(root, "bin", "app_one")))
            check("%s removed DB" % alias, not os.path.exists(db))

        # 11. pxac new / init / build / publish --dry-run.
        pr = run([os.path.join(HOST_BIN, "pxac"), "new", "demo_rust_app",
                  "--author", "PoternX Test", "--license", "MIT"],
                 cwd=work)
        check("pxac new", pr.returncode == 0
              and os.path.isfile(os.path.join(work, "demo_rust_app", "pxac.toml"))
              and os.path.isfile(os.path.join(work, "demo_rust_app", ".cargo/config.toml")),
              pr.stdout)
        appdir = os.path.join(work, "demo_rust_app")
        pr = run([os.path.join(HOST_BIN, "pxac"), "build"], cwd=appdir)
        check("pxac build", pr.returncode == 0
              and os.path.isfile(os.path.join(appdir, "dist", "demo_rust_app"))
              and os.path.isfile(os.path.join(appdir, "dist", "SHA256SUMS")),
              pr.stdout)
        if os.path.isfile(os.path.join(appdir, "dist", "demo_rust_app")):
            with open(os.path.join(appdir, "dist", "demo_rust_app"), "rb") as f:
                hdr = f.read(64)
            check("pxac build yields ET_EXEC x86-64", hdr[:4] == b"\x7fELF"
                  and int.from_bytes(hdr[16:18], "little") == 2
                  and int.from_bytes(hdr[18:20], "little") == 0x3E)
        pr = run([os.path.join(HOST_BIN, "pxac"), "publish",
                  "--repo", "demo/demo_rust_app", "--dry-run"], cwd=appdir)
        check("pxac publish --dry-run", pr.returncode == 0
              and "upload dist/demo_rust_app" in pr.stdout, pr.stdout)
        # A package built by pxac must be installable by pxal.
        shutil.copytree(appdir, os.path.join(FIXTURES, "demo", "demo_rust_app"))
        r = pxal(["install", "demo/demo_rust_app"], root)
        check("pxal installs a pxac-built Rust app", r.returncode == 0
              and "installed 1 package(s), 1 binary(ies)" in r.stdout, r.stdout)
        r = pxal(["verify", "demo_rust_app"], root)
        check("pxal verifies a pxac-built Rust app", r.returncode == 0, r.stdout)
        shutil.rmtree(os.path.join(FIXTURES, "demo", "demo_rust_app"), ignore_errors=True)

        print("PASS %d / %d checks" % (passed, passed + failed))
        return 1 if failed else 0
    finally:
        if bridge:
            bridge.terminate()
            try:
                bridge.wait(timeout=3)
            except subprocess.TimeoutExpired:
                bridge.kill()
        shutil.rmtree(work, ignore_errors=True)


if __name__ == "__main__":
    sys.exit(main())
