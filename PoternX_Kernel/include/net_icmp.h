#pragma once

#include "types.h"

/* Poll-only ICMP echo client for the virtio-net adapter. */
int  net_ping(const char *host);
int  net_arp_resolve(const u8 ip[4], u8 mac[6]);
int  net_arp_gateway(u8 mac[6]);
