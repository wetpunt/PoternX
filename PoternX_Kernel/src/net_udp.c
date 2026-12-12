#include "net_udp.h"
#include "net_icmp.h"
#include "virtio_net.h"
#include "pit.h"
#include "string.h"

#define ETH_TYPE_IP      0x0800u
#define IP_PROTO_UDP     17u
#define UDP_MAX_FRAME    1600u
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

static u16 ip_checksum(const u8 *data, u32 len)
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

static u16 udp_checksum(const u8 src[4], const u8 dst[4],
                        const u8 *udp, u32 len)
{
    u8 buf[12 + UDP_MAX_FRAME];
    if (len > UDP_MAX_FRAME) return 0x0001u;

    memset(buf, 0, 12);
    memcpy(buf, src, 4);
    memcpy(buf + 4, dst, 4);
    buf[9] = IP_PROTO_UDP;
    put16(buf + 10, (u16)len);
    memcpy(buf + 12, udp, len);
    return ip_checksum(buf, 12 + len);
}

int net_udp_send(const u8 dst_ip[4], u16 src_port, u16 dst_port,
                 const void *data, u32 len)
{
    u8 gwmac[6];
    const u8 *mine = vnet_mac();
    u8 frame[14 + 20 + 8 + NET_UDP_MAX_PAYLOAD];

    if (!vnet_active() || !dst_ip || len > NET_UDP_MAX_PAYLOAD) return -1;
    if (!net_arp_resolve(dst_ip, gwmac)) return -1;

    memset(frame, 0, sizeof(frame));
    memcpy(frame, gwmac, 6);
    memcpy(frame + 6, mine, 6);
    put16(frame + 12, ETH_TYPE_IP);

    u8 *ip = frame + 14;
    ip[0] = 0x45;
    put16(ip + 2, (u16)(20 + 8 + len));
    ip[8] = 64;
    ip[9] = IP_PROTO_UDP;
    ip[12] = LOCAL_IP_0; ip[13] = LOCAL_IP_1;
    ip[14] = LOCAL_IP_2; ip[15] = LOCAL_IP_3;
    memcpy(ip + 16, dst_ip, 4);
    put16(ip + 10, ip_checksum(ip, 20));

    u8 *udp = ip + 20;
    put16(udp + 0, src_port);
    put16(udp + 2, dst_port);
    put16(udp + 4, (u16)(8 + len));
    put16(udp + 6, 0);                 /* IPv4 UDP checksum may be zero */
    if (len && data) memcpy(udp + 8, data, len);

    return vnet_send(frame, 14 + 20 + 8 + len) >= 0 ? 0 : -1;
}

int net_udp_ready(u16 local_port, const u8 want_src[4], u16 want_src_port)
{
    u8 frame[UDP_MAX_FRAME];

    vnet_poll();
    for (u32 i = 0; i < 16; i++) {
        int len = vnet_peek(i, frame, sizeof(frame));
        if (len < 0) break;
        if (len < 14 + 20 + 8) continue;
        if (get16(frame + 12) != ETH_TYPE_IP) continue;

        u8 *ip = frame + 14;
        u32 ihl = (u32)(ip[0] & 0x0Fu) * 4u;
        if ((ip[0] & 0xF0u) != 0x40u || ihl < 20) continue;
        if (ihl > (u32)len - 14u) continue;
        u32 ip_len = get16(ip + 2);
        if (ip[9] != IP_PROTO_UDP) continue;
        if (ip_len < ihl + 8u || ip_len > (u32)len - 14u) continue;
        if (!checksum_ok(ip_checksum(ip, ihl))) continue;
        if (ip[16] != LOCAL_IP_0 || ip[17] != LOCAL_IP_1 ||
            ip[18] != LOCAL_IP_2 || ip[19] != LOCAL_IP_3) continue;

        u8 *udp = ip + ihl;
        u16 udp_len = get16(udp + 4);
        if (udp_len < 8u || udp_len > ip_len - ihl) continue;
        u16 csum = get16(udp + 6);
        if (csum && !checksum_ok(udp_checksum(ip + 12, ip + 16, udp, udp_len))) {
            continue;
        }
        if (get16(udp + 2) != local_port) continue;
        if (want_src && (ip[12] != want_src[0] || ip[13] != want_src[1] ||
                         ip[14] != want_src[2] || ip[15] != want_src[3])) continue;
        if (want_src_port && get16(udp + 0) != want_src_port) continue;
        return 1;
    }
    return 0;
}

int net_udp_recv(u16 local_port, const u8 want_src[4], u16 want_src_port,
                 void *buf, u32 cap, u8 src_ip[4], u16 *src_port,
                 u32 timeout_ms)
{
    u8 frame[UDP_MAX_FRAME];
    u32 iterations = timeout_ms / 10u + 1u;

    if (!buf || cap == 0) return -1;
    for (u32 i = 0; i < iterations; i++) {
        vnet_poll();
        int len;
        while ((len = vnet_recv(frame, sizeof(frame))) >= 0) {
            if (len < 14 + 20 + 8) continue;
            if (get16(frame + 12) != ETH_TYPE_IP) continue;
            u8 *ip = frame + 14;
            u32 ihl = (u32)(ip[0] & 0x0Fu) * 4u;
            if ((ip[0] & 0xF0u) != 0x40u || ihl < 20) continue;
            if (ihl > (u32)len - 14u) continue;
            u32 ip_len = get16(ip + 2);
            if (ip[9] != IP_PROTO_UDP) continue;
            if (ip_len < ihl + 8u || ip_len > (u32)len - 14u) continue;
            if (!checksum_ok(ip_checksum(ip, ihl))) continue;
            if (ip[16] != LOCAL_IP_0 || ip[17] != LOCAL_IP_1 ||
                ip[18] != LOCAL_IP_2 || ip[19] != LOCAL_IP_3) continue;

            u8 *udp = ip + ihl;
            u16 udp_len = get16(udp + 4);
            if (udp_len < 8u || udp_len > ip_len - ihl) continue;
            u16 csum = get16(udp + 6);
            if (csum && !checksum_ok(udp_checksum(ip + 12, ip + 16, udp, udp_len))) {
                continue;
            }
            if (get16(udp + 2) != local_port) continue;
            if (want_src && (ip[12] != want_src[0] || ip[13] != want_src[1] ||
                             ip[14] != want_src[2] || ip[15] != want_src[3])) continue;
            if (want_src_port && get16(udp + 0) != want_src_port) continue;

            u32 payload = udp_len - 8u;
            if (payload > cap) payload = cap;
            memcpy(buf, udp + 8, payload);
            if (src_ip) memcpy(src_ip, ip + 12, 4);
            if (src_port) *src_port = get16(udp + 0);
            return (int)payload;
        }
        pit_sleep_ms(10);
    }
    return -1;
}
