/* 03_aodv — AODV reactive route discovery.
 *
 * 'A' discovers route to 'E' at t=1s. RREQ is flooded; 'E' replies with
 * a unicast RREP back along the reverse path. Each hop populates its
 * routing table. Mirrors PyWiSim examples/aodv.py.
 */
#include <string.h>
#include <stdio.h>
#include "wisim.h"

#define MSG_RREQ 1
#define MSG_RREP 2

typedef struct __attribute__((packed)) {
    uint8_t  type;     /* MSG_RREQ */
    char     orig;
    char     dest;
    uint16_t seq;
    uint16_t rid;
    uint8_t  hops;
} rreq_t;

typedef struct __attribute__((packed)) {
    uint8_t  type;     /* MSG_RREP */
    char     dest;
    uint16_t dseq;
    char     orig;
    uint8_t  hops;
} rrep_t;

typedef struct { char next; uint16_t seq; uint8_t hops; bool valid; } route_t;
static route_t g_routes[256];
static uint16_t g_self_seq;

#define SEEN_CAP 32
static uint32_t g_seen[SEEN_CAP];
static int g_seen_n;

static uint32_t seen_key(char o, char d, uint16_t s, uint16_t r)
{
    return (((uint32_t)(unsigned char)o) << 24)
         | (((uint32_t)(unsigned char)d) << 16)
         | (((uint32_t)s) ^ (((uint32_t)r) << 8));
}

static bool seen_check_add(uint32_t k)
{
    for (int i = 0; i < g_seen_n; ++i) if (g_seen[i] == k) return true;
    if (g_seen_n < SEEN_CAP) g_seen[g_seen_n++] = k;
    return false;
}

static void update_route(char dest, char via, uint16_t seq, uint8_t hops)
{
    route_t *r = &g_routes[(unsigned char)dest];
    if (!r->valid || seq > r->seq || (seq == r->seq && hops < r->hops)) {
        r->next = via; r->seq = seq; r->hops = hops; r->valid = true;
    }
}

static void send_rrep(char dest, char orig)
{
    route_t *r = &g_routes[(unsigned char)orig];
    if (!r->valid) return;
    rrep_t p = { .type = MSG_RREP, .dest = dest, .dseq = g_self_seq, .orig = orig, .hops = 0 };
    wisim_unicast(r->next, (uint8_t *)&p, sizeof(p));
}

static void on_recv(char sender, const uint8_t *data, size_t len)
{
    if (len < 1) return;
    char self = wisim_self();

    if (data[0] == MSG_RREQ && len >= sizeof(rreq_t)) {
        rreq_t m = *(const rreq_t *)data;
        uint32_t k = seen_key(m.orig, m.dest, m.seq, m.rid);
        if (seen_check_add(k)) return;
        m.hops++;
        update_route(m.orig, sender, m.seq, m.hops);
        if (m.dest == self) {
            if (m.seq + 1 > g_self_seq) g_self_seq = m.seq + 1;
            send_rrep(self, m.orig);
        } else if (g_routes[(unsigned char)m.dest].valid) {
            send_rrep(m.dest, m.orig);
        } else {
            wisim_broadcast((uint8_t *)&m, sizeof(m));
        }
    } else if (data[0] == MSG_RREP && len >= sizeof(rrep_t)) {
        rrep_t m = *(const rrep_t *)data;
        m.hops++;
        update_route(m.dest, sender, m.dseq, m.hops);
        if (m.orig == self) {
            wisim_log("route to %c via %c, hops=%u",
                      m.dest, g_routes[(unsigned char)m.dest].next, m.hops);
        } else {
            route_t *r = &g_routes[(unsigned char)m.orig];
            if (r->valid) wisim_unicast(r->next, (uint8_t *)&m, sizeof(m));
        }
    }
}

static void discover(void *arg)
{
    char target = (char)(uintptr_t)arg;
    g_self_seq++;
    uint32_t k = seen_key(wisim_self(), target, g_self_seq, g_self_seq);
    seen_check_add(k);
    wisim_log("route discovery -> %c", target);
    rreq_t m = { .type = MSG_RREQ, .orig = wisim_self(), .dest = target,
                 .seq = g_self_seq, .rid = g_self_seq, .hops = 0 };
    wisim_broadcast((uint8_t *)&m, sizeof(m));
}

void app_main(void)
{
    wisim_config_t cfg = { .channel = 1, .on_recv = on_recv };
    wisim_begin(&cfg);
    if (wisim_self() == 'A') wisim_schedule(1000, discover, (void *)(uintptr_t)'E');
}
