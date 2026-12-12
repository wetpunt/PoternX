import socket, sys, time
port = int(sys.argv[1])
cmds = sys.argv[2:]
s = socket.create_connection(("127.0.0.1", port), timeout=5)
f = s.makefile("rwb", buffering=0)
time.sleep(0.2)
f.read(65536) if False else None
for c in cmds:
    f.write((c + "\n").encode())
    time.sleep(0.50)
try:
    s.setblocking(False)
    data = s.recv(65536)
except Exception:
    data = b""
s.close()
print("sent", len(cmds), "commands", repr(data[:80]))
