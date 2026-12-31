#!/usr/bin/env python3
"""Send an absolute pointer move over QMP.

Usage: qmp_input.py <qmp-port|unix-socket-path> <x> <y>

HMP's mouse_move only produces relative events, which a tablet
ignores. This speaks just enough QMP (capabilities negotiation +
input-send-event with abs axes, no device qualifier so the event
goes to the current handler, i.e. the USB tablet) so that a
headless regression boot can prove HID reports arrive with the
expected coordinates.
"""
import json
import socket
import sys


def main():
    target = sys.argv[1]
    x = int(sys.argv[2])
    y = int(sys.argv[3])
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

    call({"execute": "qmp_capabilities"})
    call({"execute": "input-send-event", "arguments": {"events": [
        {"type": "abs", "data": {"axis": "x", "value": x}},
        {"type": "abs", "data": {"axis": "y", "value": y}},
    ]}})
    sock.close()


if __name__ == "__main__":
    main()
