#!/usr/bin/env python3
"""Safe QEMU integration check for the COM1 shell TTY and ANSI colour state."""
import shutil
import socket
import subprocess
import tempfile
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
IMAGE = ROOT / "build" / "poternx.img"


def free_port():
    with socket.socket() as sock:
        sock.bind(("127.0.0.1", 0))
        return sock.getsockname()[1]


def connect_when_ready(port, process, timeout=10):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        if process.poll() is not None:
            error = process.stderr.read().decode(errors="replace") if process.stderr else ""
            raise RuntimeError("QEMU exited before its socket became ready: " + error)
        try:
            return socket.create_connection(("127.0.0.1", port), timeout=1)
        except OSError:
            time.sleep(0.1)
    raise TimeoutError(f"QEMU socket on port {port} did not become ready")


def drain(sock, seconds=0.25):
    data = bytearray()
    deadline = time.monotonic() + seconds
    sock.settimeout(0.04)
    while time.monotonic() < deadline:
        try:
            chunk = sock.recv(65536)
            if not chunk:
                break
            data.extend(chunk)
        except socket.timeout:
            pass
    return bytes(data)


def send_guest_keys(monitor, keys):
    for key in keys:
        monitor.sendall(f"sendkey {key}\n".encode())
        time.sleep(0.12)
        drain(monitor, 0.03)


def main():
    qemu = shutil.which("qemu-system-x86_64")
    if not qemu:
        raise SystemExit("qemu-system-x86_64 is required")
    if not IMAGE.is_file():
        raise SystemExit("build/poternx.img is missing; run make first")

    with tempfile.NamedTemporaryFile(prefix="poternx-tty-test-", suffix=".img",
                                     dir=IMAGE.parent, delete=False) as temp_image:
        test_image = Path(temp_image.name)
    shutil.copyfile(IMAGE, test_image)
    serial_port = free_port()
    monitor_port = free_port()
    while monitor_port == serial_port:
        monitor_port = free_port()
    cmd = [
        qemu, "-machine", "pc", "-m", "256M", "-vga", "std",
        "-no-reboot", "-no-shutdown", "-display", "none",
        "-drive", f"file={test_image},format=raw,if=ide", "-boot", "c",
        "-chardev", f"socket,id=tty,host=127.0.0.1,port={serial_port},server=on,wait=off",
        "-serial", "chardev:tty",
        "-monitor", f"tcp:127.0.0.1:{monitor_port},server,nowait",
    ]
    process = subprocess.Popen(cmd, stdout=subprocess.DEVNULL,
                               stderr=subprocess.PIPE)
    serial = monitor = None
    try:
        serial = connect_when_ready(serial_port, process)
        monitor = connect_when_ready(monitor_port, process)
        drain(monitor, 0.2)  # QEMU monitor greeting

        # Wait for the interactive shell prompt on COM1 (boot time varies).
        boot = bytearray()
        deadline = time.monotonic() + 20
        while b"poternx>" not in boot and time.monotonic() < deadline:
            boot.extend(drain(serial, 0.2))
        assert b"poternx>" in boot, bytes(boot[-1200:])

        # Enter `tty` from the local keyboard shell; thereafter use COM1 input.
        send_guest_keys(monitor, ["t", "t", "y", "ret"])
        startup = drain(serial, 0.5)
        deadline = time.monotonic() + 5
        while b"PoternX TTY (VGA text mode + COM1" not in startup \
                and time.monotonic() < deadline:
            startup += drain(serial, 0.3)
        assert b"PoternX TTY (VGA text mode + COM1" in startup, startup[-1200:]

        def wait_output(needle, timeout=6.0):
            data = bytearray()
            deadline = time.monotonic() + timeout
            while needle not in data and time.monotonic() < deadline:
                data.extend(drain(serial, 0.25))
            return bytes(data)

        serial.sendall(b"help\r")
        help_output = wait_output(b"pxal <cmd>")
        assert b"PoternX shell commands" in help_output
        assert b"pxal <cmd>" in help_output

        serial.sendall(b"pxal --version\r")
        pxal_output = wait_output(b"PoternX App Installer", timeout=10.0)
        assert b"PoternX App Installer" in pxal_output, pxal_output

        serial.sendall(b"color 10\r")
        color_output = wait_output(b"\x1b[92m")
        assert b"\x1b[92m" in color_output, color_output

        serial.sendall(b"echo color-persist\r")
        echo_output = wait_output(b"color-persist")
        # Wait for the next prompt to verify the selected colour persists.
        echo_output += wait_output(b"\x1b[92m", timeout=3.0)
        assert b"color-persist" in echo_output
        assert b"\x1b[92m" in echo_output, echo_output

        serial.sendall(b"\x1d")  # Ctrl+]
        exit_output = wait_output(b"staying on VGA text console", timeout=3.0)
        assert b"disconnected; staying on VGA text console" in exit_output
        assert b"\x1b[0m" in exit_output
        print("PASS: COM1 TTY shares shell commands and preserves ANSI colour state")
    finally:
        if monitor:
            try:
                monitor.sendall(b"quit\n")
            except OSError:
                pass
            monitor.close()
        if serial:
            serial.close()
        try:
            process.wait(timeout=3)
        except subprocess.TimeoutExpired:
            process.terminate()
            try:
                process.wait(timeout=3)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait()
        try:
            test_image.unlink()
        except FileNotFoundError:
            pass


if __name__ == "__main__":
    main()
