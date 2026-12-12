import socket
from datetime import datetime

LOG = r'C:\Users\Admin\AppData\Local\Temp\opencode\win_http_server.log'
BODY = b'PoternX offline HTTP\r\n'
RESPONSE = (
    b'HTTP/1.0 200 OK\r\n'
    b'Content-Length: ' + str(len(BODY)).encode() + b'\r\n'
    b'Connection: close\r\n\r\n' + BODY
)


def log(msg):
    with open(LOG, 'a', encoding='utf-8') as f:
        f.write('%s %s\n' % (datetime.now().isoformat(timespec='seconds'), msg))


s = socket.socket()
s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
s.bind(('127.0.0.1', 8123))
s.listen(5)
log('listening timeout=120')

while True:
    conn, addr = s.accept()
    log('accepted %s' % (addr,))
    try:
        conn.settimeout(120)
        data = conn.recv(4096)
        log('request %r' % data[:120])
        conn.sendall(RESPONSE)
        log('response sent')
    except Exception as exc:
        log('error %s' % exc)
    finally:
        conn.close()
