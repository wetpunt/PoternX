#pragma once

#include "types.h"

/*
 * IPv4 configuration: the single source of truth for our address,
 * subnet mask, default gateway and DNS server.
 *
 * The defaults are the QEMU user-network values (10.0.2.15/24,
 * gateway 10.0.2.2, DNS proxy 10.0.2.3) so the OS works out of the
 * box in the default VM setup; a DHCP lease (see net_dhcp.h)
 * replaces them at run time.
 */
const u8 *net_config_ip(void);
const u8 *net_config_mask(void);
const u8 *net_config_gw(void);
const u8 *net_config_dns(void);
int       net_config_from_dhcp(void);
u32       net_config_lease_seconds(void);

/* Prefix length (0..32) of the current mask, for display. */
u32 net_config_prefix(void);

/* Apply a full configuration: a DHCP lease, or (via reset) defaults. */
void net_config_apply(const u8 ip[4], const u8 mask[4],
                      const u8 gw[4], const u8 dns[4],
                      int from_dhcp, u32 lease_seconds);
void net_config_reset(void);

/* One-line status, e.g. "net     : 10.0.2.15/24 via 10.0.2.2, ...". */
void net_config_print(const char *tag);
