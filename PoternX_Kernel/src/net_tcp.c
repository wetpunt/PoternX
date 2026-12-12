#include "net_tcp.h"
#include "net_dns.h"
#include "net_icmp.h"
#include "virtio_net.h"
#include "pit.h"
#include "string.h"

#define ETH_TYPE_IP      0x0800u
#define IP_PROTO_TCP     6u
#define TCP_FIN          0x01u
#define TCP_SYN          0x02u
#define TCP_RST          0x04u
#define TCP_PSH          0x08u
#define TCP_ACK          0x10u
#define TCP_PORT         40000u
#define TCP_SEQ0         0x00001000u
#define TCP_WINDOW       8192u
#define TCP_MSS          1400u
#define TCP_MAX_FRAME    1600u
#define TCP_SYN_TRIES    3
#define TCP_SYN_TIMEOUT  2000u

#define LOCAL_IP_0 10u
#define LOCAL_IP_1 0u
#define LOCAL_IP_2 2u
#define LOCAL_IP_3 15u

static void put16(u8 *p, u16 v)
{
    p[0] = (u8)(v >> 8);
    p[1] = (u8)v;
}

static u16 get16(const u8 *p)
{
    return (u16)(((u16)p[0] << 8) | p[1]);
}

static void put32(u8 *p, u32 v)
{
    p[0] = (u8)(v >> 24);
    p[1] = (u8)(v >> 16);
    p[2] = (u8)(v >> 8);
    p[3] = (u8)v;
}

static u32 get32(const u8 *p)
{
    return ((u32)p[0] << 24) | ((u32)p[1] << 16) |
           ((u32)p[2] << 8) | (u32)p[3];
}

static u16 checksum(const u8 *data, u32 len)
{
    u32 sum = 0;
    for (u32 i = 0; i + 1 < len; i += 2) {
        sum += ((u32)data[i] << 8) | data[i + 1];
    }
    if (len & 1u) sum += (u32)data[len - 1] << 8;
    while (sum >> 16) sum = (sum & 0xFFFFu) + (sum >> 16);
    return (u16)~sum;
}

static int checksum_ok(u16 c)
{
    return c == 0 || c == 0xFFFFu;
}

static u16 transport_checksum(const u8 src[4], const u8 dst[4], u8 proto,
                              const u8 *seg, u32 len)
{
    u8 buf[12 + TCP_MAX_FRAME];
    if (len > TCP_MAX_FRAME) return 0x0001u;

    memset(buf, 0, 12);
    memcpy(buf, src, 4);
    memcpy(buf + 4, dst, 4);
    buf[9] = proto;
    put16(buf + 10, (u16)len);
    memcpy(buf + 12, seg, len);
    return checksum(buf, 12 + len);
}

static u16 tcp_checksum(const u8 dst[4], const u8 *tcp, u32 len)
{
    const u8 local[4] = { LOCAL_IP_0, LOCAL_IP_1, LOCAL_IP_2, LOCAL_IP_3 };
    return transport_checksum(local, dst, IP_PROTO_TCP, tcp, len);
}

static int parse_ip(const char *s, u8 out[4])
{
    if (!s || !*s) return 0;
    for (u32 i = 0; i < 4; i++) {
        u32 v = 0, digits = 0;
        while (*s >= '0' && *s <= '9') {
            v = v * 10u + (u32)(*s - '0');
            if (v > 255u) return 0;
            s++; digits++;
        }
        if (!digits) return 0;
        out[i] = (u8)v;
        if (i < 3) {
            if (*s != '.') return 0;
            s++;
        }
    }
    return *s == 0;
}

static int tcp_emit(const u8 dstmac[6], const u8 dst[4], u16 sport, u16 dport,
                    u32 seq, u32 ack, u8 flags, const char *payload, u32 len)
{
    u8 frame[14 + 20 + 20 + TCP_MSS];
    const u8 *mine = vnet_mac();
    u32 total = 20 + 20 + len;

    if (len > TCP_MSS) return -1;
    memset(frame, 0, sizeof(frame));
    memcpy(frame, dstmac, 6);
    memcpy(frame + 6, mine, 6);
    put16(frame + 12, ETH_TYPE_IP);

    u8 *ip = frame + 14;
    ip[0] = 0x45;
    put16(ip + 2, (u16)total);
    put16(ip + 4, 0x3333);
    ip[8] = 64;
    ip[9] = IP_PROTO_TCP;
    ip[12] = LOCAL_IP_0; ip[13] = LOCAL_IP_1;
    ip[14] = LOCAL_IP_2; ip[15] = LOCAL_IP_3;
    memcpy(ip + 16, dst, 4);
    put16(ip + 10, checksum(ip, 20));

    u8 *tcp = ip + 20;
    put16(tcp + 0, sport);
    put16(tcp + 2, dport);
    put32(tcp + 4, seq);
    put32(tcp + 8, ack);
    tcp[12] = 5u << 4;
    tcp[13] = flags;
    put16(tcp + 14, TCP_WINDOW);
    if (len && payload) memcpy(tcp + 20, payload, len);
    put16(tcp + 16, tcp_checksum(dst, tcp, 20 + len));
    return vnet_send(frame, 14 + total) >= 0 ? 0 : -1;
}

/* Answer ARP requests for our address while we are draining the RX queue
 * (accept/recv waits): the peer cannot open a connection to us until it
 * has resolved our MAC. */
static void tcp_service_arp(const u8 *f, int len)
{
    if (len < 14 + 28) return;
    if (get16(f + 12) != 0x0806u) return;            /* ARP */
    const u8 *a = f + 14;
    if (get16(a) != 1 || get16(a + 2) != 0x0800u) return;
    if (a[4] != 6 || a[5] != 4) return;
    if (get16(a + 6) != 1) return;                   /* request only */
    const u8 *tpa = a + 24;
    if (tpa[0] != LOCAL_IP_0 || tpa[1] != LOCAL_IP_1 ||
        tpa[2] != LOCAL_IP_2 || tpa[3] != LOCAL_IP_3) return;

    u8 frame[14 + 28];
    const u8 *mine = vnet_mac();
    memset(frame, 0, sizeof(frame));
    memcpy(frame, a + 8, 6);                         /* to requester */
    memcpy(frame + 6, mine, 6);
    put16(frame + 12, 0x0806u);
    u8 *r = frame + 14;
    put16(r, 1);
    put16(r + 2, 0x0800u);
    r[4] = 6; r[5] = 4;
    put16(r + 6, 2);                                 /* reply */
    memcpy(r + 8, mine, 6);
    r[14] = LOCAL_IP_0; r[15] = LOCAL_IP_1;
    r[16] = LOCAL_IP_2; r[17] = LOCAL_IP_3;
    memcpy(r + 18, a + 8, 6);
    memcpy(r + 24, a + 14, 4);
    vnet_send(frame, (int)sizeof(frame));
}

static int tcp_wait(const u8 server[4], u16 sport, u16 dport,
                    u8 *payload, u32 cap, u32 *pktseq, u8 *pflags,
                    u32 *payload_len, u32 *pack_ack, u32 timeout_ms)
{
    u8 buf[TCP_MAX_FRAME];
    u32 iterations = timeout_ms / 10u + 1u;

    for (u32 i = 0; i < iterations; i++) {
        vnet_poll();
        int len;
        while ((len = vnet_recv(buf, sizeof(buf))) >= 0) {
            if (len >= 14 + 28) tcp_service_arp(buf, len);
            if (len < 14 + 20 + 20) continue;
            if (get16(buf + 12) != ETH_TYPE_IP) continue;

            u8 *ip = buf + 14;
            u32 ihl = (u32)(ip[0] & 0x0Fu) * 4u;
            if ((ip[0] & 0xF0u) != 0x40u || ihl < 20) continue;
            if (ihl > (u32)len - 14u) continue;
            u32 ip_len = get16(ip + 2);
            if (ip_len < ihl + 20u || ip_len > (u32)len - 14u) continue;
            if (ip[9] != IP_PROTO_TCP) continue;
            if (!checksum_ok(checksum(ip, ihl))) continue;
            if (ip[12] != server[0] || ip[13] != server[1] ||
                ip[14] != server[2] || ip[15] != server[3]) continue;
            if (ip[16] != LOCAL_IP_0 || ip[17] != LOCAL_IP_1 ||
                ip[18] != LOCAL_IP_2 || ip[19] != LOCAL_IP_3) continue;

            u8 *tcp = ip + ihl;
            if (get16(tcp + 0) != dport || get16(tcp + 2) != sport) continue;
            u32 doff = (u32)(tcp[12] >> 4) * 4u;
            u32 seg_len = ip_len - ihl;
            if (doff < 20 || doff > seg_len) continue;
            if (!checksum_ok(transport_checksum(ip + 12, ip + 16,
                                                IP_PROTO_TCP, tcp, seg_len))) {
                continue;
            }

            u32 total = seg_len - doff;
            u32 copy = total < cap ? total : cap;
            if (copy && payload) memcpy(payload, tcp + doff, copy);
            *pktseq = get32(tcp + 4);
            *pack_ack = get32(tcp + 8);
            *pflags = tcp[13];
            *payload_len = total;
            return 1;
        }
        pit_sleep_ms(10);
    }
    return 0;
}

int net_tcp_connect(net_tcp_session_t *s, const u8 server[4],
                    u16 port, u16 local_port)
{
    u8 mac[6];
    u8 tmp[TCP_MAX_FRAME];
    u32 pseq, plen, pack_ack = 0;
    u8 flags;
    int syn_ok = 0;

    if (!s || !server || !local_port) return -1;
    memset(s, 0, sizeof(*s));
    memcpy(s->server, server, 4);
    s->local_port = local_port;
    s->peer_port = port;
    s->seq = TCP_SEQ0;

    if (server[0] == 10u && server[1] == 0u && server[2] == 2u) {
        if (!net_arp_resolve(server, mac)) {
            /* QEMU guestfwd aliases may not answer ARP on every build. */
            if (server[3] != 100u || !net_arp_gateway(mac)) return -1;
        }
    } else if (!net_arp_gateway(mac)) return -1;
    memcpy(s->gateway_mac, mac, 6);

    /* Retransmit the SYN a few times: a single lost segment should not
     * turn into a connection failure on a busy polled queue. */
    for (int attempt = 0; attempt < TCP_SYN_TRIES && !syn_ok; attempt++) {
        if (tcp_emit(mac, server, local_port, port,
                     s->seq, 0, TCP_SYN, 0, 0) != 0) return -1;
        if (!tcp_wait(server, local_port, port, tmp, 0,
                      &pseq, &flags, &plen, &pack_ack, TCP_SYN_TIMEOUT)) {
            continue;
        }
        if (flags & TCP_RST) return -1;
        if ((flags & (TCP_SYN | TCP_ACK)) == (TCP_SYN | TCP_ACK) &&
            pack_ack == s->seq + 1u) {
            syn_ok = 1;
        }
    }
    if (!syn_ok) return -1;

    s->seq++;
    s->ack = pseq + 1;
    if (tcp_emit(mac, server, local_port, port,
                 s->seq, s->ack, TCP_ACK, 0, 0) != 0) return -1;
    s->active = 1;
    return 0;
}

i64 net_tcp_send(net_tcp_session_t *s, const void *buf, u32 len)
{
    if (!s || !s->active) return -1;
    if (s->write_closed) return -32;     /* -EPIPE after SHUT_WR */
    if (!len) return 0;
    if (!buf || len > TCP_MSS) return -1;

    if (tcp_emit(s->gateway_mac, s->server, s->local_port, s->peer_port,
                 s->seq, s->ack, TCP_PSH | TCP_ACK,
                 (const char *)buf, len) != 0) return -1;
    s->seq += len;
    return (i64)len;
}

i64 net_tcp_recv(net_tcp_session_t *s, void *buf, u32 cap, u32 timeout_ms)
{
    u8 tmp[TCP_MAX_FRAME];
    u32 waited = 0;

    if (!s || !s->active) return -1;
    if (!buf || !cap) return -1;
    if (s->fin_pending) {
        s->fin_pending = 0;
        s->active = 0;
        return 0;
    }

    while (waited < timeout_ms) {
        u32 slice = timeout_ms - waited;
        u32 pseq, plen, pack_ack = 0;
        u8 flags;

        if (slice > 10u) slice = 10u;
        if (!tcp_wait(s->server, s->local_port, s->peer_port, tmp, sizeof(tmp),
                      &pseq, &flags, &plen, &pack_ack, slice)) {
            waited += slice;
            continue;
        }
        if (flags & TCP_RST) {
            s->active = 0;
            return -1;
        }
        /* Pure ACKs carry no data and need no response; answering them
         * would create an ACK loop with a chatty peer. */
        if (!plen && !(flags & TCP_FIN)) continue;

        if (plen && pseq == s->ack) {
            /* Never acknowledge bytes that do not fit in the caller's
             * buffer: acknowledge only what was consumed and let TCP
             * retransmit the remainder. */
            u32 copy = plen < cap ? plen : cap;
            if (copy) memcpy(buf, tmp, copy);
            s->ack += copy;
            tcp_emit(s->gateway_mac, s->server, s->local_port, s->peer_port,
                     s->seq, s->ack, TCP_ACK, 0, 0);

            if (copy == plen) {
                if (flags & TCP_FIN) {
                    s->ack++;
                    s->fin_pending = 1;
                    tcp_emit(s->gateway_mac, s->server, s->local_port,
                             s->peer_port, s->seq, s->ack, TCP_ACK, 0, 0);
                }
                return (i64)copy;
            }
            return (i64)copy;
        }

        if (!plen && (flags & TCP_FIN) && pseq == s->ack) {
            s->ack++;
            s->fin_pending = 1;
            tcp_emit(s->gateway_mac, s->server, s->local_port, s->peer_port,
                     s->seq, s->ack, TCP_ACK, 0, 0);
            return 0;
        }

        /* Duplicate/out-of-order segment: re-ack what we actually have. */
        tcp_emit(s->gateway_mac, s->server, s->local_port, s->peer_port,
                 s->seq, s->ack, TCP_ACK, 0, 0);
    }
    return -1;
}

/* Non-destructive readiness probe used by poll/select.  It looks at the
 * software RX ring without popping frames, so a following recv() still sees
 * the same segment. */
int net_tcp_ready(const net_tcp_session_t *s)
{
    u8 buf[TCP_MAX_FRAME];

    if (!s) return 0;
    if (!s->active || s->fin_pending) return 1;

    vnet_poll();
    for (u32 i = 0; i < 16; i++) {
        int len = vnet_peek(i, buf, sizeof(buf));
        if (len < 0) break;
        if (len < 14 + 20 + 20) continue;
        if (get16(buf + 12) != ETH_TYPE_IP) continue;

        u8 *ip = buf + 14;
        u32 ihl = (u32)(ip[0] & 0x0Fu) * 4u;
        if ((ip[0] & 0xF0u) != 0x40u || ihl < 20) continue;
        if (ihl > (u32)len - 14u) continue;
        u32 ip_len = get16(ip + 2);
        if (ip_len < ihl + 20u || ip_len > (u32)len - 14u) continue;
        if (ip[9] != IP_PROTO_TCP) continue;
        if (!checksum_ok(checksum(ip, ihl))) continue;
        if (ip[12] != s->server[0] || ip[13] != s->server[1] ||
            ip[14] != s->server[2] || ip[15] != s->server[3]) continue;
        if (ip[16] != LOCAL_IP_0 || ip[17] != LOCAL_IP_1 ||
            ip[18] != LOCAL_IP_2 || ip[19] != LOCAL_IP_3) continue;

        u8 *tcp = ip + ihl;
        if (get16(tcp + 0) != s->peer_port ||
            get16(tcp + 2) != s->local_port) continue;
        u32 doff = (u32)(tcp[12] >> 4) * 4u;
        u32 seg_len = ip_len - ihl;
        if (doff < 20 || doff > seg_len) continue;
        if (!checksum_ok(transport_checksum(ip + 12, ip + 16,
                                            IP_PROTO_TCP, tcp, seg_len))) {
            continue;
        }

        u32 seq = get32(tcp + 4);
        u8 flags = tcp[13];
        u32 plen = seg_len - doff;

        if (plen && seq == s->ack) return 1;
        if ((flags & (TCP_FIN | TCP_RST)) && seq == s->ack) return 1;
        (void)plen;
    }
    return 0;
}

/* Parse one frame destined to local_port; fill peer fields when matched. */
static int tcp_scan(const u8 *buf, int len, u16 local_port,
                    u8 peer_ip[4], u16 *peer_port, u8 peer_mac[6],
                    u32 *seq, u32 *ack, u8 *flags)
{
    if (len < 14 + 20 + 20) return 0;
    if (get16(buf + 12) != ETH_TYPE_IP) return 0;
    const u8 *ip = buf + 14;
    u32 ihl = (u32)(ip[0] & 0x0Fu) * 4u;
    if ((ip[0] & 0xF0u) != 0x40u || ihl < 20) return 0;
    if (ihl > (u32)len - 14u) return 0;
    u32 ip_len = get16(ip + 2);
    if (ip_len < ihl + 20u || ip_len > (u32)len - 14u) return 0;
    if (ip[9] != IP_PROTO_TCP) return 0;
    if (!checksum_ok(checksum(ip, ihl))) return 0;
    if (ip[16] != LOCAL_IP_0 || ip[17] != LOCAL_IP_1 ||
        ip[18] != LOCAL_IP_2 || ip[19] != LOCAL_IP_3) return 0;
    const u8 *tcp = ip + ihl;
    if (get16(tcp + 2) != local_port) return 0;
    u32 seg_len = ip_len - ihl;
    if ((u32)(tcp[12] >> 4) * 4u > seg_len) return 0;
    if (!checksum_ok(transport_checksum(ip + 12, ip + 16,
                                        IP_PROTO_TCP, tcp, seg_len))) return 0;
    if (peer_ip) memcpy(peer_ip, ip + 12, 4);
    if (peer_port) *peer_port = get16(tcp + 0);
    if (peer_mac) memcpy(peer_mac, buf + 6, 6);
    if (seq) *seq = get32(tcp + 4);
    if (ack) *ack = get32(tcp + 8);
    if (flags) *flags = tcp[13];
    return 1;
}

int net_tcp_listen_pending(u16 local_port)
{
    u8 buf[TCP_MAX_FRAME];
    vnet_poll();
    for (u32 i = 0; i < 16; i++) {
        int len = vnet_peek(i, buf, sizeof(buf));
        if (len < 0) break;
        u8 fl = 0;
        if (tcp_scan(buf, len, local_port, 0, 0, 0, 0, 0, &fl) &&
            (fl & TCP_SYN) && !(fl & TCP_ACK) && !(fl & TCP_RST)) return 1;
    }
    return 0;
}

#define TCP_SERVER_SEQ0 0x00003000u

int net_tcp_accept(net_tcp_session_t *s, u16 local_port, u32 timeout_ms,
                   u8 peer_ip[4], u16 *peer_port)
{
    u8 buf[TCP_MAX_FRAME];
    u8 pip[4], pmac[6];
    u16 pport = 0;
    u32 pseq = 0, pack = 0;
    u8 flags = 0;
    u32 server_seq = TCP_SERVER_SEQ0 + (u32)local_port;
    u32 iters = timeout_ms / 10u + 1u;

    if (!s || !local_port) return -1;
    for (u32 i = 0; i < iters; i++) {
        vnet_poll();
        int len, got_syn = 0;
        while ((len = vnet_recv(buf, sizeof(buf))) >= 0) {
            if (len >= 14 + 28) tcp_service_arp(buf, len);
            if (!tcp_scan(buf, len, local_port, pip, &pport, pmac,
                          &pseq, &pack, &flags)) continue;
            if ((flags & (TCP_SYN | TCP_ACK | TCP_RST)) == TCP_SYN) {
                got_syn = 1;
                break;
            }
        }
        if (!got_syn) { pit_sleep_ms(10); continue; }

        if (tcp_emit(pmac, pip, local_port, pport, server_seq, pseq + 1u,
                     TCP_SYN | TCP_ACK, 0, 0) != 0) return -1;

        /* Wait for the final ACK (200 slices of 10 ms). */
        int ack_ok = 0;
        for (u32 j = 0; j < 200 && !ack_ok; j++) {
            vnet_poll();
            int ok = 0;
            while ((len = vnet_recv(buf, sizeof(buf))) >= 0) {
                if (len >= 14 + 28) tcp_service_arp(buf, len);
                u32 aseq = 0, aack = 0; u8 afl = 0;
                u8 aip[4]; u16 aport = 0;
                if (!tcp_scan(buf, len, local_port, aip, &aport, 0,
                              &aseq, &aack, &afl)) continue;
                if (aport != pport ||
                    memcmp(aip, pip, 4) != 0) continue;
                if ((afl & TCP_SYN) && !(afl & TCP_ACK)) {
                    /* Retransmitted SYN: resend SYN-ACK. */
                    tcp_emit(pmac, pip, local_port, pport, server_seq,
                             aseq + 1u, TCP_SYN | TCP_ACK, 0, 0);
                    pseq = aseq;
                    continue;
                }
                if ((afl & TCP_ACK) && aack == server_seq + 1u &&
                    aseq >= pseq + 1u) ok = 1;
                if (afl & TCP_RST) ok = 2;   /* stale attempt: abandon it */
                if (ok) break;
            }
            if (ok) {
                ack_ok = 1;
                memset(s, 0, sizeof(*s));
                memcpy(s->server, pip, 4);
                memcpy(s->gateway_mac, pmac, 6);
                s->local_port = local_port;
                s->peer_port = pport;
                s->seq = server_seq + 1u;
                s->ack = pseq + 1u;
                s->active = 1;
                if (peer_ip) memcpy(peer_ip, pip, 4);
                if (peer_port) *peer_port = pport;
                return 0;
            }
            if (ok == 2) break;            /* RST: resume outer SYN scan */
            pit_sleep_ms(10);
        }
        /* ACK timed out: loop and look for a retransmitted SYN. */
    }
    return -1;
}

int net_tcp_shutdown(net_tcp_session_t *s, int how)
{
    if (!s || !s->active) return -1;
    if ((how & 1) && !s->write_closed) {
        if (tcp_emit(s->gateway_mac, s->server, s->local_port, s->peer_port,
                     s->seq, s->ack, TCP_FIN | TCP_ACK, 0, 0) != 0) return -1;
        s->write_closed = 1;
    }
    return 0;
}

int net_tcp_close(net_tcp_session_t *s)
{
    if (!s || !s->active) return 0;
    net_tcp_shutdown(s, 1);
    s->active = 0;
    return 0;
}

int net_http_get(const char *host, u16 port, const char *path,
                 char *buf, u32 cap, u32 *outlen)
{
    net_tcp_session_t s;
    u8 server[4];
    char request[384];
    u8 tmp[TCP_MAX_FRAME];
    u32 req_len = 0;
    u32 used = 0;
    u32 total = 0;

    if (!host || !*host) return -1;
    if (!parse_ip(host, server) && net_dns_query(host, server) != 0) return -1;
    if (!path || !*path) path = "/";
    if (!buf || cap < 2 || !outlen) return -1;
    *outlen = 0;

    memset(request, 0, sizeof(request));
    const char *get = "GET ";
    while (*get && req_len < sizeof(request) - 1) request[req_len++] = *get++;
    while (*path && req_len < sizeof(request) - 1) request[req_len++] = *path++;
    const char *mid = " HTTP/1.0\r\nHost: ";
    while (*mid && req_len < sizeof(request) - 1) request[req_len++] = *mid++;
    while (*host && req_len < sizeof(request) - 1) request[req_len++] = *host++;
    const char *end = "\r\nConnection: close\r\n\r\n";
    while (*end && req_len < sizeof(request) - 1) request[req_len++] = *end++;

    if (net_tcp_connect(&s, server, port, TCP_PORT) != 0) return -1;
    if (net_tcp_send(&s, request, req_len) != (i64)req_len) {
        net_tcp_close(&s);
        return -1;
    }

    for (u32 i = 0; i < 1200; i++) {
        i64 rc = net_tcp_recv(&s, tmp, sizeof(tmp), 10);
        if (rc < 0) {
            if (!s.active) break;
            continue;
        }
        if (rc == 0) break;

        u32 n = (u32)rc;
        total += n;
        if (n > cap - 1u - used) n = cap - 1u - used;
        if (n) {
            memcpy(buf + used, tmp, n);
            used += n;
        }
    }
    net_tcp_close(&s);

    buf[used] = 0;
    *outlen = total;
    return total ? 0 : -1;
}
