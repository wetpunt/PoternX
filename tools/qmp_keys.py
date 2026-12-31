#!/usr/bin/env python3
"""Type text as QMP key events (down+up per character).

Usage: qmp_keys.py <qmp-port|unix-socket-path> <text>

Speaks just enough QMP (capabilities negotiation + input-send-event
with key events, no device qualifier so the event goes to the
current keyboard handler, i.e. the USB HID keyboard) so that a
headless regression boot can prove HID keyboard reports reach the
shell. Keys are sent slowly (down, pause, up, pause) so the guest's
polled interrupt-IN TD cannot coalesce two state changes into one
report. Supported characters: a-z, 0-9, space, and the punctuation
- . , / and Enter (as a trailing newline in the text argument).
"""
import json
import socket
import sys
import time

QCODE = {
    " ": "spc", "\n": "ret", "-": "minus", ".": "dot", ",": "comma",
    "/": "slash",
}
QCODE.update({c: c for c in "abcdefghijklmnopqrstuvwxyz0123456789"})


def main():
    target = sys.argv[1]
    text = sys.argv[2]
    if "/" in target:                       # unix socket path
        sock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        sock.settimeout(5)
        sock.connect(target)
    else:                                   # TCP port
        sock = socket.create_connection(("127.0.0.1", int(target)), timeout=5)
    stream = sock.makefile("rw")
    stream.readline()  # QMP greeting

    def call(obj):
        stream.write(json.dumps(obj) + "\n")
        stream.flush()
        return stream.readline()

    def key(qcode, down):
        call({"execute": "input-send-event", "arguments": {"events": [
            {"type": "key",
             "data": {"key": {"type": "qcode", "data": qcode},
                      "down": down}},
        ]}})

    call({"execute": "qmp_capabilities"})
    for ch in text:
        qcode = QCODE.get(ch)
        if qcode is None:
            continue
        key(qcode, True)
        time.sleep(0.08)
        key(qcode, False)
        time.sleep(0.08)
    sock.close()


if __name__ == "__main__":
    main()
