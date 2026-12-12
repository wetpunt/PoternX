#include "ulib.h"

static u16 sockaddr_port(const user_sockaddr_in_t *a)
{
    const u8 *p = (const u8 *)&a->sin_port;
    return (u16)(((u16)p[0] << 8) | p[1]);
}

static void put_ip(const u8 ip[4])
{
    for (u32 i = 0; i < 4; i++) {
        if (i) uputs(".");
        uputu64(ip[i]);
    }
}

void _start(void)
{
    static const char request[] =
        "GET / HTTP/1.0\r\nHost: 10.0.2.100\r\nConnection: close\r\n\r\n";
    char response[1024];
    user_sockaddr_in_t addr, local, peer;
    u32 local_len = sizeof(local);
    u32 peer_len = sizeof(peer);
    u32 used = 0;
    u32 req_len = ulen(request);
    int fd;

    for (u32 i = 0; i < sizeof(addr); i++) ((u8 *)&addr)[i] = 0;
    addr.sin_family = AF_INET;
    ((u8 *)&addr.sin_port)[0] = 0;
    ((u8 *)&addr.sin_port)[1] = 80;
    addr.sin_addr[0] = 10;
    addr.sin_addr[1] = 0;
    addr.sin_addr[2] = 2;
    addr.sin_addr[3] = 100;

    fd = usocket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) { uputs("user http: socket failed\n"); uexit(1); }
    if (uconnect(fd, &addr) != 0) {
        uputs("user http: connect failed\n");
        uclose(fd);
        uexit(1);
    }

    for (u32 i = 0; i < sizeof(local); i++) ((u8 *)&local)[i] = 0;
    for (u32 i = 0; i < sizeof(peer); i++) ((u8 *)&peer)[i] = 0;
    if (ugetsockname(fd, &local, &local_len) == 0 && local_len == 16 &&
        local.sin_family == AF_INET) {
        uputs("user http: local port ");
        uputu64(sockaddr_port(&local));
        uputs("\n");
    }
    if (ugetpeername(fd, &peer, &peer_len) != 0 || peer_len != 16 ||
        peer.sin_family != AF_INET) {
        uputs("user http: getpeername failed\n");
        uclose(fd);
        uexit(1);
    }
    uputs("user http: peer ");
    put_ip(peer.sin_addr);
    uputs(":");
    uputu64(sockaddr_port(&peer));
    uputs("\n");

    if (usend(fd, request, req_len) != (i64)req_len) {
        uputs("user http: send failed\n");
        uclose(fd);
        uexit(1);
    }
    if (ushutdown(fd, SHUT_WR) == 0) {
        uputs("user http: shutdown ok\n");
    } else {
        uputs("user http: shutdown failed\n");
    }

    user_pollfd_t pfd;
    pfd.fd = fd;
    pfd.events = POLLIN;
    pfd.revents = 0;
    if (upoll(&pfd, 1, 2000) > 0 && (pfd.revents & POLLIN)) {
        uputs("user http: poll ready\n");
    } else {
        uputs("user http: poll timeout\n");
    }

    for (u32 i = 0; i < 1200 && used < sizeof(response) - 1; i++) {
        i64 n = urecv(fd, response + used, sizeof(response) - 1 - used);
        if (n < 0) continue;
        if (n == 0) break;
        used += (u32)n;
        if (response[used - 1] == '\n') break;
    }
    uclose(fd);
    response[used] = 0;

    if (used >= 5 && response[0] == 'H' && response[1] == 'T' &&
        response[2] == 'T' && response[3] == 'P' && response[4] == '/') {
        uputs("user http: ");
        for (u32 i = 0; i < used && response[i] != '\n'; i++) {
            sys3(SYS_WRITE, 1, (u64)&response[i], 1);
        }
        uputs("\n");
        uexit(0);
    }

    uputs("user http: no HTTP response\n");
    uexit(1);
}
