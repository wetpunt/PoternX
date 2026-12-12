#include "net_icmp.h"
#include "virtio_net.h"
#include "console.h"
#include "pit.h"
#include "string.h"

#define ETH_TYPE_IP      0x0800u
#define ETH_TYPE_ARP     0x0806u
#define IP_PROTO_ICMP    1u
#define ICMP_ECHO        8u
#define ICMP_ECHOREPLY   0u
#define ICMP_ID          0x1234u

#define LOCAL_IP_0 10u
#define LOCAL_IP_1 0u
#define LOCAL_IP_2 2u
#define LOCAL_IP_3 15u

#define GW_IP_0 10u
#define GW_IP_1 0u
#define GW_IP_2 2u
#define GW_IP_3 2u

#define PING_PAYLOAD 32u
#define PING_COUNT   3u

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
    if (len & 1u) {
        sum += (u32)data[len - 1] << 8;
    }
    while (sum >> 16) {
        sum = (sum & 0xFFFFu) + (sum >> 16);
    }
    return (u16)~sum;
}

static int parse_ip(const char *str, u8 out[4])
{
    if (!str || !*str) return 0;
    for (u32 i = 0; i < 4; i++) {
        u32 value = 0;
        u32 digits = 0;
        while (*str >= '0' && *str <= '9') {
            value = value * 10u + (u32)(*str - '0');
            if (value > 255u) return 0;
            str++;
            digits++;
        }
        if (!digits) return 0;
        out[i] = (u8)value;
        if (i < 3) {
            if (*str != '.') return 0;
            str++;
        }
    }
    return *str == 0;
}

static int ip_equal(const u8 *a, const u8 b[4])
{
    return a[0] == b[0] && a[1] == b[1] && a[2] == b[2] && a[3] == b[3];
}

int net_arp_resolve(const u8 ip[4], u8 mac[6])
{
    const u8 *mine = vnet_mac();
    u8 frame[60];
    u8 buf[512];

    memset(frame, 0, sizeof(frame));
    for (u32 i = 0; i < 6; i++) {
        frame[i] = 0xFF;
        frame[6 + i] = mine[i];
        frame[22 + i] = mine[i];
    }
    put16(frame + 12, ETH_TYPE_ARP);
    put16(frame + 14, 0x0001);
    put16(frame + 16, ETH_TYPE_IP);
    frame[18] = 6;
    frame[19] = 4;
    put16(frame + 20, 0x0001);
    frame[28] = LOCAL_IP_0; frame[29] = LOCAL_IP_1;
    frame[30] = LOCAL_IP_2; frame[31] = LOCAL_IP_3;
    frame[38] = ip[0]; frame[39] = ip[1];
    frame[40] = ip[2]; frame[41] = ip[3];

    if (vnet_send(frame, sizeof(frame)) < 0) return 0;

    for (u32 i = 0; i < 200; i++) {
        vnet_poll();
        int len;
        while ((len = vnet_recv(buf, sizeof(buf))) >= 0) {
            if (len < 42 || get16(buf + 12) != ETH_TYPE_ARP) continue;
            if (get16(buf + 20) != 0x0002) continue;
            if (!ip_equal(buf + 28, ip)) continue;
            if (buf[38] != LOCAL_IP_0 || buf[39] != LOCAL_IP_1 ||
                buf[40] != LOCAL_IP_2 || buf[41] != LOCAL_IP_3) continue;
            memcpy(mac, buf + 22, 6);
            return 1;
        }
        pit_sleep_ms(10);
    }
    return 0;
}

int net_arp_gateway(u8 mac[6])
{
    const u8 gw[4] = { GW_IP_0, GW_IP_1, GW_IP_2, GW_IP_3 };
    return net_arp_resolve(gw, mac);
}

static int ping_once(const u8 target[4], const u8 gwmac[6], u32 seq, u32 *rtt_ms)
{
    const u8 *mine = vnet_mac();
    u8 frame[14 + 20 + 8 + PING_PAYLOAD];
    u8 buf[512];

    memset(frame, 0, sizeof(frame));
    memcpy(frame, gwmac, 6);
    memcpy(frame + 6, mine, 6);
    put16(frame + 12, ETH_TYPE_IP);

    u8 *ip = frame + 14;
    ip[0] = 0x45;
    ip[1] = 0;
    put16(ip + 2, (u16)(20 + 8 + PING_PAYLOAD));
    put16(ip + 4, 0x1234);
    put16(ip + 6, 0);
    ip[8] = 64;
    ip[9] = IP_PROTO_ICMP;
    ip[12] = LOCAL_IP_0; ip[13] = LOCAL_IP_1;
    ip[14] = LOCAL_IP_2; ip[15] = LOCAL_IP_3;
    memcpy(ip + 16, target, 4);
    put16(ip + 10, ip_checksum(ip, 20));

    u8 *icmp = ip + 20;
    icmp[0] = ICMP_ECHO;
    icmp[1] = 0;
    put16(icmp + 4, ICMP_ID);
    put16(icmp + 6, (u16)seq);
    for (u32 i = 0; i < PING_PAYLOAD; i++) {
        icmp[8 + i] = (u8)('a' + (i % 26));
    }
    put16(icmp + 2, ip_checksum(icmp, 8 + PING_PAYLOAD));

    u64 start = pit_ticks();
    if (vnet_send(frame, sizeof(frame)) < 0) return -1;

    for (u32 i = 0; i < 500; i++) {
        vnet_poll();
        int len;
        while ((len = vnet_recv(buf, sizeof(buf))) >= 0) {
            if (len < (int)(14 + 20 + 8 + PING_PAYLOAD)) continue;
            if (get16(buf + 12) != ETH_TYPE_IP) continue;

            u8 *rip = buf + 14;
            if ((rip[0] & 0xF0) != 0x40 || (rip[0] & 0x0F) != 5) continue;
            if (rip[9] != IP_PROTO_ICMP) continue;
            const u8 src[4] = { rip[12], rip[13], rip[14], rip[15] };
            const u8 dst[4] = { rip[16], rip[17], rip[18], rip[19] };
            const u8 local[4] = { LOCAL_IP_0, LOCAL_IP_1, LOCAL_IP_2, LOCAL_IP_3 };
            if (!ip_equal(src, target) || !ip_equal(dst, local)) continue;

            u8 *ric = rip + 20;
            if (ric[0] != ICMP_ECHOREPLY || ric[1] != 0) continue;
            if (get16(ric + 4) != ICMP_ID || get16(ric + 6) != (u16)seq) continue;

            u16 stored = get16(ric + 2);
            u8 copy[8 + PING_PAYLOAD];
            memcpy(copy, ric, sizeof(copy));
            put16(copy + 2, 0);
            if (ip_checksum(copy, sizeof(copy)) != stored) continue;

            u64 elapsed = (pit_ticks() - start) * 1000u / PIT_HZ;
            *rtt_ms = (u32)elapsed;
            return 1;
        }
        pit_sleep_ms(10);
    }
    return 0;
}

int net_ping(const char *host)
{
    u8 target[4];
    u8 gateway[4] = { GW_IP_0, GW_IP_1, GW_IP_2, GW_IP_3 };
    u8 gwmac[6];

    if (!vnet_active()) {
        kputs("ping: no virtio-net device\n");
        return -1;
    }
    if (!vnet_link_up()) {
        kputs("ping: link down\n");
        return -1;
    }
    if (host && *host) {
        if (!parse_ip(host, target)) {
            kprintf("ping: bad address: %s\n", host);
            return -1;
        }
    } else {
        memcpy(target, gateway, 4);
    }

    kprintf("PING %u.%u.%u.%u: %u data bytes\n",
            (unsigned)target[0], (unsigned)target[1],
            (unsigned)target[2], (unsigned)target[3],
            (unsigned)PING_PAYLOAD);

    if (!net_arp_gateway(gwmac)) {
        kputs("ping: cannot resolve gateway 10.0.2.2\n");
        return -1;
    }

    u32 received = 0;
    for (u32 seq = 1; seq <= PING_COUNT; seq++) {
        u32 rtt = 0;
        int rc = ping_once(target, gwmac, seq, &rtt);
        if (rc == 1) {
            kprintf("%u bytes from %u.%u.%u.%u: icmp_seq=%u ttl=64 time=%u ms\n",
                    (unsigned)PING_PAYLOAD,
                    (unsigned)target[0], (unsigned)target[1],
                    (unsigned)target[2], (unsigned)target[3],
                    (unsigned)seq, (unsigned)rtt);
            received++;
        } else if (rc == 0) {
            kprintf("ping: seq %u timeout\n", (unsigned)seq);
        } else {
            kprintf("ping: seq %u send failed\n", (unsigned)seq);
        }
        if (seq < PING_COUNT) pit_sleep_ms(500);
    }

    kprintf("ping statistics: %u transmitted, %u received, %u%% packet loss\n",
            (unsigned)PING_COUNT, (unsigned)received,
            (unsigned)((PING_COUNT - received) * 100u / PING_COUNT));
    return received ? 0 : -1;
}
