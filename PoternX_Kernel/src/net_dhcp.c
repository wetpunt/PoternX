#include "net_dhcp.h"
#include "net_config.h"
#include "virtio_net.h"
#include "pit.h"
#include "console.h"
#include "string.h"

/*
 * Polled DHCPv4 client. Like the other net_* modules it drives the
 * virtio-net RX queue itself; it runs only when asked (`net dhcp`),
 * so consuming frames here cannot starve the TCP/UDP pollers.
 * Replies are accepted broadcast or unicast to the offered address:
 * the destination-IP filter other modules apply would drop both
 * (we do not own the offered address yet), so matching is done on
 * UDP ports plus BOOTP xid/chaddr/cookie instead.
 */

#define ETH_TYPE_IP      0x0800u
#define IP_PROTO_UDP     17u
#define DHCP_SERVER_PORT 67u
#define DHCP_CLIENT_PORT 68u
#define DHCP_PKT_LEN     300u   /* BOOTP fixed part + cookie + options, zero-padded */
#define DHCP_COOKIE_OFF  236u
#define DHCP_OPTS_OFF    240u
#define DHCP_MAX_FRAME   1600u
#define DHCP_COOKIE      0x63825363u

#define DHCP_MSG_DISCOVER 1u
#define DHCP_MSG_OFFER    2u
#define DHCP_MSG_REQUEST  3u
#define DHCP_MSG_ACK      5u
#define DHCP_MSG_NAK      6u

#define DHCP_OPT_PAD       0u
#define DHCP_OPT_MASK      1u
#define DHCP_OPT_ROUTER    3u
#define DHCP_OPT_DNS       6u
#define DHCP_OPT_REQIP     50u
#define DHCP_OPT_LEASE     51u
#define DHCP_OPT_MSGTYPE   53u
#define DHCP_OPT_SERVERID  54u
#define DHCP_OPT_PARAMREQ  55u
#define DHCP_OPT_END       255u

typedef struct {
    u8  msgtype;
    u8  yiaddr[4];
    u8  siaddr[4];
    u8  mask[4];    int have_mask;
    u8  router[4];  int have_router;
    u8  dns[4];     int have_dns;
    u8  server[4];  int have_server;
    u32 lease;      int have_lease;
} dhcp_reply_t;

static u8  s_pkt[DHCP_PKT_LEN];
static u32 s_xid;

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
    return ((u32)p[0] << 24) | ((u32)p[1] << 16) | ((u32)p[2] << 8) | p[3];
}

static u16 ip_checksum(const u8 *data, u32 len)
{
    u32 sum = 0;
    for (u32 i = 0; i + 1 < len; i += 2) {
        sum += ((u32)data[i] << 8) | data[i + 1];
    }
    if (len & 1u) {
        sum += (u32)data[len - 1] << 8;
    }
    while (sum >> 16) {
        sum = (sum & 0xFFFFu) + (sum >> 16);
    }
    return (u16)~sum;
}

static int checksum_ok(u16 c)
{
    return c == 0 || c == 0xFFFFu;
}

static u16 udp_checksum(const u8 src[4], const u8 dst[4],
                        const u8 *udp, u32 len)
{
    /* Replies can be much larger than our requests (slirp sends a
     * 548-byte OFFER), so size for a full frame like net_udp.c. */
    u8 buf[12 + DHCP_MAX_FRAME];
    if (len > DHCP_MAX_FRAME) return 0x0001u;

    memset(buf, 0, 12);
    memcpy(buf, src, 4);
    memcpy(buf + 4, dst, 4);
    buf[9] = IP_PROTO_UDP;
    put16(buf + 10, (u16)len);
    memcpy(buf + 12, udp, len);
    return ip_checksum(buf, 12 + len);
}

static void dhcp_build(u8 msgtype, const u8 *req_ip, const u8 *server_id)
{
    const u8 *mac = vnet_mac();
    u32 off = DHCP_OPTS_OFF;

    memset(s_pkt, 0, sizeof(s_pkt));
    s_pkt[0] = 1;                          /* BOOTREQUEST */
    s_pkt[1] = 1;                          /* ethernet */
    s_pkt[2] = 6;                          /* mac length */
    s_pkt[3] = 0;                          /* hops */
    put32(s_pkt + 4, s_xid);
    put16(s_pkt + 10, 0x8000);             /* replies broadcast: we may not own the offered address yet */
    memcpy(s_pkt + 28, mac, 6);            /* chaddr */
    put32(s_pkt + DHCP_COOKIE_OFF, DHCP_COOKIE);

    s_pkt[off++] = DHCP_OPT_MSGTYPE;
    s_pkt[off++] = 1;
    s_pkt[off++] = (u8)msgtype;
    if (req_ip) {
        s_pkt[off++] = DHCP_OPT_REQIP;
        s_pkt[off++] = 4;
        memcpy(s_pkt + off, req_ip, 4);
        off += 4;
    }
    if (server_id) {
        s_pkt[off++] = DHCP_OPT_SERVERID;
        s_pkt[off++] = 4;
        memcpy(s_pkt + off, server_id, 4);
        off += 4;
    }
    s_pkt[off++] = DHCP_OPT_PARAMREQ;
    s_pkt[off++] = 3;
    s_pkt[off++] = DHCP_OPT_MASK;
    s_pkt[off++] = DHCP_OPT_ROUTER;
    s_pkt[off++] = DHCP_OPT_DNS;
    s_pkt[off++] = DHCP_OPT_END;
}

static int dhcp_send(void)
{
    static const u8 bcast_ip[4] = { 255, 255, 255, 255 };
    static const u8 zero_ip[4]  = { 0, 0, 0, 0 };
    const u8 *mine = vnet_mac();
    u8 frame[14 + 20 + 8 + DHCP_PKT_LEN];

    memset(frame, 0, sizeof(frame));
    memset(frame, 0xFF, 6);                /* Ethernet broadcast */
    memcpy(frame + 6, mine, 6);
    put16(frame + 12, ETH_TYPE_IP);

    u8 *ip = frame + 14;
    ip[0] = 0x45;
    put16(ip + 2, (u16)(20 + 8 + DHCP_PKT_LEN));
    ip[8] = 64;
    ip[9] = IP_PROTO_UDP;
    memcpy(ip + 12, zero_ip, 4);           /* unconfigured while leasing */
    memcpy(ip + 16, bcast_ip, 4);
    put16(ip + 10, ip_checksum(ip, 20));

    u8 *udp = ip + 20;
    put16(udp + 0, DHCP_CLIENT_PORT);
    put16(udp + 2, DHCP_SERVER_PORT);
    put16(udp + 4, (u16)(8 + DHCP_PKT_LEN));
    memcpy(udp + 8, s_pkt, DHCP_PKT_LEN);
    put16(udp + 6, udp_checksum(zero_ip, bcast_ip, udp, 8 + DHCP_PKT_LEN));

    return vnet_send(frame, 14 + 20 + 8 + DHCP_PKT_LEN) >= 0 ? 0 : -1;
}

static int dhcp_parse(const u8 *p, u32 len, dhcp_reply_t *r)
{
    const u8 *mac = vnet_mac();
    u32 off = DHCP_OPTS_OFF;

    memset(r, 0, sizeof(*r));
    if (len < DHCP_OPTS_OFF) return -1;
    if (p[0] != 2) return -1;                                /* BOOTREPLY */
    if (get32(p + 4) != s_xid) return -1;
    if (memcmp(p + 28, mac, 6) != 0) return -1;              /* chaddr */
    if (get32(p + DHCP_COOKIE_OFF) != DHCP_COOKIE) return -1;
    memcpy(r->yiaddr, p + 16, 4);
    memcpy(r->siaddr, p + 20, 4);

    while (off < len) {
        u8 code = p[off++];
        u8 olen;
        const u8 *val;
        if (code == DHCP_OPT_PAD) continue;
        if (code == DHCP_OPT_END) break;
        if (off >= len) break;
        olen = p[off++];
        if (off + olen > len) break;
        val = p + off;
        switch (code) {
        case DHCP_OPT_MSGTYPE:
            if (olen >= 1) r->msgtype = val[0];
            break;
        case DHCP_OPT_MASK:
            if (olen >= 4) { memcpy(r->mask, val, 4); r->have_mask = 1; }
            break;
        case DHCP_OPT_ROUTER:
            if (olen >= 4) { memcpy(r->router, val, 4); r->have_router = 1; }
            break;
        case DHCP_OPT_DNS:
            if (olen >= 4) { memcpy(r->dns, val, 4); r->have_dns = 1; }
            break;
        case DHCP_OPT_LEASE:
            if (olen >= 4) { r->lease = get32(val); r->have_lease = 1; }
            break;
        case DHCP_OPT_SERVERID:
            if (olen >= 4) { memcpy(r->server, val, 4); r->have_server = 1; }
            break;
        default:
            break;
        }
        off += olen;
    }
    return r->msgtype ? 0 : -1;
}

static int dhcp_wait(u8 want_a, u8 want_b, u32 timeout_ms, dhcp_reply_t *out)
{
    u8 frame[DHCP_MAX_FRAME];
    u32 iterations = timeout_ms / 10u + 1u;

    for (u32 i = 0; i < iterations; i++) {
        vnet_poll();
        int len;
        while ((len = vnet_recv(frame, sizeof(frame))) >= 0) {
            if (len < 14 + 20 + 8 + (int)DHCP_OPTS_OFF) continue;
            if (get16(frame + 12) != ETH_TYPE_IP) continue;

            u8 *ip = frame + 14;
            u32 ihl = (u32)(ip[0] & 0x0Fu) * 4u;
            if ((ip[0] & 0xF0u) != 0x40u || ihl < 20) continue;
            if (ihl > (u32)len - 14u) continue;
            u32 ip_len = get16(ip + 2);
            if (ip_len < ihl + 8u || ip_len > (u32)len - 14u) continue;
            if (ip[9] != IP_PROTO_UDP) continue;
            if (!checksum_ok(ip_checksum(ip, ihl))) continue;

            u8 *udp = ip + ihl;
            u16 ulen = get16(udp + 4);
            if (ulen < 8u || ulen > ip_len - ihl) continue;
            if (get16(udp + 0) != DHCP_SERVER_PORT) continue;
            if (get16(udp + 2) != DHCP_CLIENT_PORT) continue;
            u16 csum = get16(udp + 6);
            if (csum && !checksum_ok(udp_checksum(ip + 12, ip + 16, udp, ulen))) {
                continue;
            }
            if (dhcp_parse(udp + 8, (u32)ulen - 8u, out) != 0) continue;
            if (out->msgtype == want_a ||
                (want_b && out->msgtype == want_b)) {
                return 0;
            }
        }
        pit_sleep_ms(10);
    }
    return -1;
}

static void print_keeping(void)
{
    const u8 *ip = net_config_ip();
    kprintf("dhcp: keeping current %u.%u.%u.%u\n",
            (unsigned)ip[0], (unsigned)ip[1], (unsigned)ip[2], (unsigned)ip[3]);
}

int net_dhcp_lease(void)
{
    dhcp_reply_t offer, ack;
    const u8 *mac;
    int got_offer = 0;
    int got_ack = 0;
    int got_nak = 0;

    if (!vnet_active()) {
        kputs("dhcp: no virtio-net device\n");
        return -1;
    }
    if (!vnet_link_up()) {
        kputs("dhcp: link down\n");
        return -1;
    }

    mac = vnet_mac();
    s_xid = ((u32)mac[3] << 24) | ((u32)mac[4] << 16) |
            ((u32)mac[5] << 8) | (u32)mac[2];
    s_xid ^= (u32)pit_ticks();
    if (!s_xid) s_xid = 1;

    for (int round = 0; round < 2 && !got_ack; round++) {
        const u8 *from;

        dhcp_build(DHCP_MSG_DISCOVER, 0, 0);
        got_offer = 0;
        for (int attempt = 0; attempt < 3 && !got_offer; attempt++) {
            if (dhcp_send() != 0) {
                kputs("dhcp: transmit failed\n");
                return -1;
            }
            if (attempt == 0) {
                kputs("dhcp: discover sent, waiting for offer\n");
            }
            if (dhcp_wait(DHCP_MSG_OFFER, 0, 1500, &offer) == 0) {
                got_offer = 1;
            }
        }
        if (!got_offer) {
            kputs("dhcp: no server replied\n");
            print_keeping();
            return -1;
        }

        from = offer.have_server ? offer.server : offer.siaddr;
        kprintf("dhcp: offer %u.%u.%u.%u from %u.%u.%u.%u\n",
                (unsigned)offer.yiaddr[0], (unsigned)offer.yiaddr[1],
                (unsigned)offer.yiaddr[2], (unsigned)offer.yiaddr[3],
                (unsigned)from[0], (unsigned)from[1],
                (unsigned)from[2], (unsigned)from[3]);

        dhcp_build(DHCP_MSG_REQUEST, offer.yiaddr, from);
        got_ack = 0;
        got_nak = 0;
        for (int attempt = 0; attempt < 2 && !got_ack && !got_nak; attempt++) {
            dhcp_reply_t r;
            if (dhcp_send() != 0) {
                kputs("dhcp: transmit failed\n");
                return -1;
            }
            if (dhcp_wait(DHCP_MSG_ACK, DHCP_MSG_NAK, 1500, &r) == 0) {
                if (r.msgtype == DHCP_MSG_NAK) {
                    got_nak = 1;
                } else {
                    ack = r;
                    got_ack = 1;
                }
            }
        }
        if (got_nak) {
            kputs("dhcp: request refused (NAK), rediscovering\n");
            continue;
        }
        if (!got_ack) {
            kputs("dhcp: no ACK\n");
            print_keeping();
            return -1;
        }
    }

    if (!got_ack ||
        (ack.yiaddr[0] | ack.yiaddr[1] | ack.yiaddr[2] | ack.yiaddr[3]) == 0) {
        print_keeping();
        return -1;
    }

    {
        u8 mask[4], gw[4], dns[4];
        memcpy(mask, ack.have_mask ? ack.mask : net_config_mask(), 4);
        memcpy(gw, ack.have_router ? ack.router : net_config_gw(), 4);
        memcpy(dns, ack.have_dns ? ack.dns : net_config_dns(), 4);
        net_config_apply(ack.yiaddr, mask, gw, dns, 1,
                         ack.have_lease ? ack.lease : 0);
    }
    net_config_print("dhcp: bound");
    return 0;
}
