import socket
import sys
import time

port = int(sys.argv[1])
text = sys.argv[2] if len(sys.argv) > 2 else ''

SPECIAL = {
    ' ': 'spc', '.': 'dot', '/': 'slash', '-': 'minus', '_': 'shift-minus',
    ':': 'shift-semicolon', ';': 'semicolon', ',': 'comma', '\n': 'ret',
}


def key_name(ch):
    if ch in SPECIAL:
        return SPECIAL[ch]
    if ch.isalnum():
        return ch.lower()
    return ch


def send(cmd):
    s = socket.create_connection(("127.0.0.1", port), timeout=5)
    try:
        f = s.makefile("rwb", buffering=0)
        time.sleep(0.10)
        f.write((cmd + "\n").encode())
        time.sleep(0.10)
    finally:
        s.close()


try:
    for ch in text:
        send("sendkey " + key_name(ch))
        time.sleep(0.12)
    send("sendkey ret")
except OSError as exc:
    print("send failed:", exc)
    sys.exit(1)

print("sent", repr(text))
