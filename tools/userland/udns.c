#include "ulib.h"

static void put16(u8 *p, u16 v)
{
    p[0] = (u8)(v >> 8);
    p[1] = (u8)v;
}

static u16 get16(const u8 *p)
{
    return (u16)(((u16)p[0] << 8) | p[1]);
}

static int skip_name(const u8 *buf, u32 len, u32 *pos)
{
    u32 jumps = 0;
    while (*pos < len) {
        u8 tag = buf[*pos];
        if ((tag & 0xC0u) == 0xC0u) {
            if (*pos + 1 >= len) return -1;
            *pos += 2;
            return 0;
        }
        if (tag == 0) { (*pos)++; return 0; }
        if ((tag & 0xC0u) != 0 || *pos + 1u + tag > len) return -1;
        *pos += 1u + tag;
        if (++jumps > 32) return -1;
    }
    return -1;
}

void _start(void)
{
    static const char name[] = "localhost";
    u8 query[512];
    u8 reply[512];
    user_sockaddr_in_t server;
    user_sockaddr_in_t from;
    u32 fromlen = sizeof(from);
    u32 pos;
    u16 answers;
    int fd;
    int qlen = 12;

    for (u32 i = 0; i < sizeof(query); i++) query[i] = 0;
    put16(query + 0, 0x4D53);
    put16(query + 2, 0x0100);
    put16(query + 4, 1);
    query[qlen++] = 9;
    for (u32 i = 0; i < 9; i++) query[qlen++] = (u8)name[i];
    query[qlen++] = 0;
    put16(query + qlen, 1);
    put16(query + qlen + 2, 1);
    qlen += 4;

    for (u32 i = 0; i < sizeof(server); i++) ((u8 *)&server)[i] = 0;
    server.sin_family = AF_INET;
    put16((u8 *)&server.sin_port, 53);
    server.sin_addr[0] = 10;
    server.sin_addr[1] = 0;
    server.sin_addr[2] = 2;
    server.sin_addr[3] = 3;

    fd = usocket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) { uputs("user dns: socket failed\n"); uexit(1); }
    if (usendto(fd, query, (u64)qlen, &server) != qlen) {
        uputs("user dns: send failed\n");
        uclose(fd);
        uexit(1);
    }

    int rc = (int)urecvfrom(fd, reply, sizeof(reply), &from, &fromlen);
    uclose(fd);
    if (rc < 12) { uputs("user dns: receive failed\n"); uexit(1); }

    u32 len = (u32)rc;
    if (get16(reply) != 0x4D53 || (reply[3] & 0x0Fu) != 0) {
        uputs("user dns: bad reply\n");
        uexit(1);
    }
    answers = get16(reply + 6);
    pos = 12;
    for (u16 i = 0; i < get16(reply + 4); i++) {
        if (skip_name(reply, len, &pos) != 0 || pos + 4 > len) uexit(1);
        pos += 4;
    }
    for (u16 i = 0; i < answers; i++) {
        if (skip_name(reply, len, &pos) != 0 || pos + 10 > len) break;
        u16 type = get16(reply + pos);
        u16 rdlen = get16(reply + pos + 8);
        pos += 10;
        if (pos + rdlen > len) break;
        if (type == 1 && rdlen == 4) {
            uputs("user dns: localhost -> ");
            uputu64(reply[pos]);
            uputs(".");
            uputu64(reply[pos + 1]);
            uputs(".");
            uputu64(reply[pos + 2]);
            uputs(".");
            uputu64(reply[pos + 3]);
            uputs("\n");
            uexit(0);
        }
        pos += rdlen;
    }
    uputs("user dns: no A record\n");
    uexit(1);
}
