#pragma once

#include "types.h"

#define NET_UDP_MAX_PAYLOAD 448u

int net_udp_send(const u8 dst_ip[4], u16 src_port, u16 dst_port,
                 const void *data, u32 len);
int net_udp_recv(u16 local_port, const u8 want_src[4], u16 want_src_port,
                 void *buf, u32 cap, u8 src_ip[4], u16 *src_port,
                 u32 timeout_ms);

/* Non-destructive readiness probe used by poll/select. */
int net_udp_ready(u16 local_port, const u8 want_src[4], u16 want_src_port);
