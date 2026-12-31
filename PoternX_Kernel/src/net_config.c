#include "net_config.h"
#include "console.h"
#include "string.h"

static const u8 DEFAULT_IP[4]   = { 10, 0, 2, 15 };
static const u8 DEFAULT_MASK[4] = { 255, 255, 255, 0 };
static const u8 DEFAULT_GW[4]   = { 10, 0, 2, 2 };
static const u8 DEFAULT_DNS[4]  = { 10, 0, 2, 3 };

static u8  cfg_ip[4]   = { 10, 0, 2, 15 };
static u8  cfg_mask[4] = { 255, 255, 255, 0 };
static u8  cfg_gw[4]   = { 10, 0, 2, 2 };
static u8  cfg_dns[4]  = { 10, 0, 2, 3 };
static int cfg_dhcp;
static u32 cfg_lease;

const u8 *net_config_ip(void)   { return cfg_ip; }
const u8 *net_config_mask(void) { return cfg_mask; }
const u8 *net_config_gw(void)   { return cfg_gw; }
const u8 *net_config_dns(void)  { return cfg_dns; }

int net_config_from_dhcp(void)        { return cfg_dhcp; }
u32 net_config_lease_seconds(void)    { return cfg_lease; }

u32 net_config_prefix(void)
{
    u32 bits = 0;
    for (int i = 0; i < 4; i++) {
        for (int b = 7; b >= 0; b--) {
            if (cfg_mask[i] & (u8)(1u << b)) {
                bits++;
            }
        }
    }
    return bits;
}

void net_config_apply(const u8 ip[4], const u8 mask[4],
                      const u8 gw[4], const u8 dns[4],
                      int from_dhcp, u32 lease_seconds)
{
    memcpy(cfg_ip, ip, 4);
    memcpy(cfg_mask, mask, 4);
    memcpy(cfg_gw, gw, 4);
    memcpy(cfg_dns, dns, 4);
    cfg_dhcp = from_dhcp;
    cfg_lease = lease_seconds;
}

void net_config_reset(void)
{
    net_config_apply(DEFAULT_IP, DEFAULT_MASK, DEFAULT_GW, DEFAULT_DNS, 0, 0);
}

void net_config_print(const char *tag)
{
    if (!tag) tag = "netcfg";
    if (cfg_dhcp) {
        kprintf("%s: %u.%u.%u.%u/%u via %u.%u.%u.%u, dns %u.%u.%u.%u (dhcp, lease %u s)\n",
                tag,
                (unsigned)cfg_ip[0], (unsigned)cfg_ip[1],
                (unsigned)cfg_ip[2], (unsigned)cfg_ip[3],
                (unsigned)net_config_prefix(),
                (unsigned)cfg_gw[0], (unsigned)cfg_gw[1],
                (unsigned)cfg_gw[2], (unsigned)cfg_gw[3],
                (unsigned)cfg_dns[0], (unsigned)cfg_dns[1],
                (unsigned)cfg_dns[2], (unsigned)cfg_dns[3],
                (unsigned)cfg_lease);
    } else {
        kprintf("%s: %u.%u.%u.%u/%u via %u.%u.%u.%u, dns %u.%u.%u.%u (static)\n",
                tag,
                (unsigned)cfg_ip[0], (unsigned)cfg_ip[1],
                (unsigned)cfg_ip[2], (unsigned)cfg_ip[3],
                (unsigned)net_config_prefix(),
                (unsigned)cfg_gw[0], (unsigned)cfg_gw[1],
                (unsigned)cfg_gw[2], (unsigned)cfg_gw[3],
                (unsigned)cfg_dns[0], (unsigned)cfg_dns[1],
                (unsigned)cfg_dns[2], (unsigned)cfg_dns[3]);
    }
}
