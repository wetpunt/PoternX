#!/usr/bin/env python3
import socket, sys, time

port = int(sys.argv[1]) if len(sys.argv) > 1 else 4555
cmds = sys.argv[2:] or ["info status"]
s = socket.create_connection(("127.0.0.1", port), timeout=5)
f = s.makefile("rwb", buffering=0)
time.sleep(0.2)
for c in cmds:
    f.write((c + "\n").encode())
    time.sleep(0.4)
    try:
        s.settimeout(0.3)
        data = s.recv(65536)
        if data:
            sys.stdout.write(data.decode(errors="replace"))
    except Exception:
        pass
s.close()
