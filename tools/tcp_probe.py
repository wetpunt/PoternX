#!/usr/bin/env python3
"""Host probe for the guest TCP server test: connect to the guest on TAP,
send ping5, expect pong5. Retries until the guest reaches listen()."""
import socket
import sys
import time

HOST = sys.argv[1] if len(sys.argv) > 1 else "10.0.2.15"
PORT = int(sys.argv[2]) if len(sys.argv) > 2 else 18081

deadline = time.time() + 90
while time.time() < deadline:
    try:
        s = socket.create_connection((HOST, PORT), timeout=3)
    except OSError as e:
        print("probe connect retry:", e, flush=True)
        time.sleep(0.5)
        continue
    print("probe connected", flush=True)
    with s:
        s.settimeout(10)
        s.sendall(b"ping5\n")
        data = b""
        try:
            while b"pong5" not in data and len(data) < 64:
                chunk = s.recv(64)
                if not chunk:
                    break
                data += chunk
        except OSError:
            pass
        if b"pong5" in data:
            print("TCP_SERVE_OK pong5", flush=True)
            sys.exit(0)
        time.sleep(0.5)

print("TCP_SERVE_FAIL no pong5", flush=True)
sys.exit(1)
