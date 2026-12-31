#include "net_dns.h"
#include "net_config.h"
#include "net_udp.h"
#include "pit.h"
#include "string.h"

#define DNS_PORT        53u
#define DNS_LOCAL_PORT  49152u
#define DNS_TYPE_A      1u
#define DNS_CLASS_IN    1u
#define DNS_MAX_ANSWERS 32u

static void put16(u8 *p, u16 v)
{
    p[0] = (u8)(v >> 8);
    p[1] = (u8)v;
}

static u16 get16(const u8 *p)
{
    return (u16)(((u16)p[0] << 8) | p[1]);
}

/* Randomise the transaction ID using xorshift32 + uptime for basic entropy */
static u16 dns_next_id(void)
{
    static u32 state = 0x4D53u;
    // Simple xorshift32 with state update
    u32 x = state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    // Add some entropy from uptime
    x += (u32)pit_uptime_ms();
    state = x;
    // Return high 16 bits XORed with low 16 bits for better distribution
    return (u16)((x >> 16) ^ x);
}

static int encode_name(const char *name, u8 *out, u32 cap)
{
    u32 pos = 0;
    const char *p = name;

    while (*p) {
        const char *label = p;
        while (*p && *p != '.') p++;
        u32 len = (u32)(p - label);
        if (len == 0 || len > 63 || pos + len + 1 >= cap) return -1;
        out[pos++] = (u8)len;
        for (u32 i = 0; i < len; i++) {
            char c = label[i];
            if (c >= 'A' && c <= 'Z') c = (char)(c + ('a' - 'A'));
            out[pos++] = (u8)c;
        }
        if (*p == '.') p++;
    }
    if (pos >= cap) return -1;
    out[pos++] = 0;
    return (int)pos;
}

static int skip_name(const u8 *buf, u32 len, u32 *pos)
{
    u32 jumps = 0;
    while (*pos < len) {
        u8 tag = buf[*pos];
        if ((tag & 0xC0u) == 0xC0u) {
            if (*pos + 1 >= len) return -1;
            u32 ptr = ((u32)(tag & 0x3Fu) << 8) | buf[*pos + 1];
            if (ptr >= len) return -1;      /* compression pointer out of range */
            *pos += 2;
            return 0;
        }
        if (tag == 0) {
            (*pos)++;
            return 0;
        }
        if ((tag & 0xC0u) != 0 || *pos + 1u + tag > len) return -1;
        *pos += 1u + tag;
        if (++jumps > 32) return -1;
    }
    return -1;
}

/* Decode a possibly-compressed DNS name into a lowercase dotted string.
 * Returns the offset just past the name at its original position. */
static int decode_name(const u8 *buf, u32 len, u32 pos, char *out, u32 cap)
{
    u32 p = pos;
    u32 end = pos;
    u32 outpos = 0;
    u32 jumps = 0;
    int jumped = 0;

    for (;;) {
        if (p >= len) return -1;
        u8 tag = buf[p];
        if ((tag & 0xC0u) == 0xC0u) {
            if (p + 1 >= len) return -1;
            u32 ptr = ((u32)(tag & 0x3Fu) << 8) | buf[p + 1];
            if (ptr >= len || ++jumps > 16) return -1;
            if (!jumped) {
                end = p + 2;
                jumped = 1;
            }
            p = ptr;
            continue;
        }
        if ((tag & 0xC0u) != 0) return -1;
        if (tag == 0) {
            if (!jumped) end = p + 1;
            break;
        }
        if (p + 1u + tag > len) return -1;
        if (outpos) {
            if (outpos + 1 >= cap) return -1;
            out[outpos++] = '.';
        }
        for (u32 i = 0; i < tag; i++) {
            if (outpos + 1 >= cap) return -1;
            char c = (char)buf[p + 1 + i];
            if (c >= 'A' && c <= 'Z') c = (char)(c + ('a' - 'A'));
            out[outpos++] = c;
        }
        p += 1u + tag;
        if (!jumped) end = p;
    }
    if (outpos >= cap) return -1;
    out[outpos] = 0;
    return (int)end;
}

static int name_equal(const char *a, const char *b)
{
    while (*a && *b) {
        char ca = *a, cb = *b;
        if (ca >= 'A' && ca <= 'Z') ca = (char)(ca + ('a' - 'A'));
        if (cb >= 'A' && cb <= 'Z') cb = (char)(cb + ('a' - 'A'));
        if (ca != cb) return 0;
        a++; b++;
    }
    return *a == 0 && *b == 0;
}

/* Validate and decode one reply. Returns 0 only when it is a clean,
 * matching A-record response for the question we asked. */
static int parse_reply(const u8 *reply, u32 len, u16 tid,
                       const char *name, u8 out_ip[4])
{
    if (len < 12) return -1;
    if (get16(reply + 0) != tid) return -1;      /* transaction ID */
    if ((reply[2] & 0x80u) == 0) return -1;      /* response bit */
    if (reply[2] & 0x02u) return -1;             /* truncated: no TCP retry */
    if ((reply[2] & 0x78u) != 0) return -1;      /* unsupported opcode */
    if ((reply[3] & 0x0Fu) != 0) return -1;      /* rcode */

    u16 questions = get16(reply + 4);
    u16 answers = get16(reply + 6);
    if (questions != 1 || answers == 0) return -1;
    if (answers > DNS_MAX_ANSWERS) answers = (u16)DNS_MAX_ANSWERS;

    /* Validate that the reply answers exactly the question we asked. */
    char qname[256];
    int qend = decode_name(reply, len, 12, qname, sizeof(qname));
    if (qend < 0) return -1;
    if (!name_equal(qname, name)) return -1;
    if ((u32)qend + 4u > len) return -1;
    if (get16(reply + qend) != DNS_TYPE_A) return -1;
    if (get16(reply + qend + 2) != DNS_CLASS_IN) return -1;
    u32 pos = (u32)qend + 4u;

    for (u16 i = 0; i < answers; i++) {
        if (skip_name(reply, len, &pos) != 0 || pos + 10 > len) return -1;
        u16 type = get16(reply + pos);
        u16 class = get16(reply + pos + 2);
        u16 rdlen = get16(reply + pos + 8);
        pos += 10;
        if (pos + rdlen > len) return -1;
        if (type == DNS_TYPE_A && class == DNS_CLASS_IN && rdlen == 4) {
            memcpy(out_ip, reply + pos, 4);
            return 0;
        }
        pos += rdlen;
    }
    return -1;
}

int net_dns_query(const char *name, u8 out_ip[4])
{
    const u8 *gw = net_config_dns();
    u8 query[512];
    u8 reply[512];
    int qname_len;
    u16 tid;

    if (!name || !*name || !out_ip) return -1;
    memset(query, 0, sizeof(query));
    tid = dns_next_id();
    if (tid == 0) tid = 1;
    put16(query + 0, tid);
    put16(query + 2, 0x0100);
    put16(query + 4, 1);
    qname_len = encode_name(name, query + 12, sizeof(query) - 12 - 4);
    if (qname_len < 0) return -1;

    u32 qpos = 12u + (u32)qname_len;
    put16(query + qpos, DNS_TYPE_A);
    put16(query + qpos + 2, DNS_CLASS_IN);
    qpos += 4;

    if (net_udp_send(gw, DNS_LOCAL_PORT, DNS_PORT, query, qpos) != 0) return -1;

    /* Spoofed or malformed replies are common: keep waiting until a reply
     * matches our transaction ID, question, and answer shape. */
    u64 deadline = pit_uptime_ms() + 3000u;
    while (pit_uptime_ms() < deadline) {
        int rc = net_udp_recv(DNS_LOCAL_PORT, gw, DNS_PORT,
                              reply, sizeof(reply), 0, 0, 100);
        if (rc >= 12 && parse_reply(reply, (u32)rc, tid, name, out_ip) == 0) {
            return 0;
        }
    }
    return -1;
}
