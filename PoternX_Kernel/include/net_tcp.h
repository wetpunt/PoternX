#pragma once

#include "types.h"

/* Poll-only TCP client state. One active request at a time per session. */
typedef struct {
    u8  server[4];
    u8  gateway_mac[6];
    u16 local_port;
    u16 peer_port;
    u32 seq;
    u32 ack;
    int active;
    int fin_pending;
    int write_closed;
} net_tcp_session_t;

int net_tcp_connect(net_tcp_session_t *s, const u8 server[4],
                    u16 port, u16 local_port);
i64 net_tcp_send(net_tcp_session_t *s, const void *buf, u32 len);
i64 net_tcp_recv(net_tcp_session_t *s, void *buf, u32 cap, u32 timeout_ms);
int net_tcp_ready(const net_tcp_session_t *s);
/* Server side: peek for a SYN to local_port, and complete a handshake. */
int net_tcp_listen_pending(u16 local_port);
int net_tcp_accept(net_tcp_session_t *s, u16 local_port, u32 timeout_ms,
                   u8 peer_ip[4], u16 *peer_port);
int net_tcp_shutdown(net_tcp_session_t *s, int how);
int net_tcp_close(net_tcp_session_t *s);

/* Backward-compatible one-shot GET helper used by the kernel shell. */
int net_http_get(const char *host, u16 port, const char *path,
                 char *buf, u32 cap, u32 *outlen);
