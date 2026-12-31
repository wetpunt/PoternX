#!/usr/bin/env python3
"""Minimal offline A-record DNS responder for the PoternX regression TAP.

For the name ``decoy.test`` it first sends three malformed or spoofed replies
(wrong transaction ID, a self-referential compression pointer, and a reply for
the wrong question) before the valid answer.  The guest must ignore the decoys
and still resolve the name, exercising the reply-validation hardening.
"""
import socket
import struct
import sys

HOST = sys.argv[1] if len(sys.argv) > 1 else '10.0.2.3'
IP = bytes([127, 0, 0, 1])


def skip_name(data, pos):
    jumps = 0
    while pos < len(data):
        tag = data[pos]
        if tag == 0:
            return pos + 1
        if (tag & 0xC0) == 0xC0:
            if pos + 1 >= len(data):
                raise ValueError('truncated compression pointer')
            return pos + 2
        if tag & 0xC0:
            raise ValueError('bad name tag')
        pos += 1 + tag
        jumps += 1
        if jumps > 32:
            raise ValueError('name too complex')
    raise ValueError('unterminated name')


def read_name(data, pos):
    """Decode an uncompressed query name into a lowercase dotted string."""
    labels = []
    while pos < len(data):
        tag = data[pos]
        if tag == 0:
            return '.'.join(labels), pos + 1
        if tag & 0xC0:
            raise ValueError('compressed query unsupported')
        pos += 1
        labels.append(data[pos:pos + tag].decode('latin1').lower())
        pos += tag
    raise ValueError('unterminated name')


def encode_name(name):
    out = bytearray()
    for label in name.split('.'):
        out.append(len(label))
        out += label.encode('latin1')
    out.append(0)
    return bytes(out)


def header(query, qdcount=1, ancount=1):
    out = bytearray(query[0:2])
    out += bytes([0x81, 0x80])
    out += struct.pack('!HHHH', qdcount, ancount, 0, 0)
    return out


def answer(name_ptr, ip=IP):
    out = bytearray(name_ptr)
    out += struct.pack('!HHIH', 1, 1, 0, 4)
    out += ip
    return bytes(out)


def main():
    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    sock.bind((HOST, 53))
    print('dns listening on %s:53' % HOST, flush=True)
    while True:
        query, addr = sock.recvfrom(512)
        try:
            qdcount = struct.unpack('!H', query[4:6])[0]
            pos = 12
            qname = ''
            for _ in range(qdcount):
                qname, pos = read_name(query, pos)
                pos += 4
            response = header(query, qdcount, 1)
            response += query[12:pos]
            response += answer(bytes([0xC0, 0x0C]))

            if qname == 'decoy.test':
                tid = query[0:2]
                # 1) valid shape but wrong transaction ID
                wrong = bytearray(response)
                wrong[0:2] = struct.pack('!H', (struct.unpack('!H', tid)[0] + 1) & 0xFFFF)
                sock.sendto(bytes(wrong), addr)
                # 2) correct ID but a self-referential compression pointer
                loop = header(query, 1, 1)
                loop += bytes([0xC0, 0x0C])
                loop += struct.pack('!HH', 1, 1)
                loop += answer(bytes([0xC0, 0x0C]))
                sock.sendto(bytes(loop), addr)
                # 3) correct ID but a reply for a different question
                other = header(query, 1, 1)
                other += encode_name('evil.test')
                other += struct.pack('!HH', 1, 1)
                other += answer(bytes([0xC0, 0x0C]))
                sock.sendto(bytes(other), addr)

            sock.sendto(bytes(response), addr)
        except Exception as exc:
            print('dns error: %s' % exc, flush=True)


if __name__ == '__main__':
    main()
