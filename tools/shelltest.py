#!/usr/bin/env python3
"""Drive the PoternX shell through the QEMU monitor and take screenshots."""
import socket, sys, time

PORT = int(sys.argv[1]) if len(sys.argv) > 1 else 4555

KEYS = {
    " ": "spc", "-": "minus", "=": "equal", ".": "dot", "/": "slash",
    ",": "comma", ";": "semicolon", "'": "apostrophe", "\\": "backslash",
    "\n": "ret",
}

def keyname(ch):
    if ch in KEYS:
        return KEYS[ch]
    return ch


class Mon:
    def __init__(self, port):
        self.s = socket.create_connection(("127.0.0.1", port), timeout=5)
        self.s.settimeout(0.2)
        self.drain()

    def drain(self):
        try:
            while True:
                d = self.s.recv(65536)
                if not d:
                    break
        except Exception:
            pass

    def cmd(self, text, wait=0.05):
        self.s.sendall((text + "\n").encode())
        time.sleep(wait)
        self.drain()

    def type(self, text):
        for ch in text:
            self.cmd("sendkey " + keyname(ch), 0.05)
        time.sleep(0.35)

    def close(self):
        self.s.close()


def main():
    m = Mon(PORT)
    time.sleep(0.5)
    m.cmd("screendump /root/PoternX/build/shot_boot.ppm", 0.5)

    cmds = ["help", "mem", "video", "cpu", "time", "test", "snow"]
    for c in cmds:
        m.type(c)
        m.cmd("sendkey ret", 0.6)

    time.sleep(0.8)
    m.cmd("screendump /root/PoternX/build/shot_shell.ppm", 1.0)

    # Framebuffer GUI demo: pause (so the frame is stable), capture, exit.
    m.type("gui")
    m.cmd("sendkey ret", 0.8)
    time.sleep(2.0)
    m.cmd("sendkey spc", 0.6)
    m.cmd("screendump /root/PoternX/build/shot_gui.ppm", 1.0)
    m.cmd("sendkey esc", 0.5)
    time.sleep(0.8)
    m.cmd("screendump /root/PoternX/build/shot_gui_exit.ppm", 1.0)

    m.close()
    print("typed: " + ", ".join(cmds) + ", gui")


if __name__ == "__main__":
    main()
