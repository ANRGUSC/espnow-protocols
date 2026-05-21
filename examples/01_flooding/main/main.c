/* 01_flooding — reliable broadcast via simple flood with duplicate
 * suppression. Mirrors PyWiSim examples/flooding.py.
 *
 * 'A' originates a payload at t=1s. Every node rebroadcasts on first
 * receipt (keyed by `origin`), so the message reaches the whole network.
 *
 * Topology: line A--B--C--D--E in PyWiSim. Here, the radio is
 * fully-connected by default; set rssi_threshold to e.g. -45 to force
 * multi-hop on a single desk.
 */
#include <string.h>
#include <stdio.h>
#include "wisim.h"

#define MSG_FLOOD 1

typedef struct __attribute__((packed)) {
    uint8_t type;
    char    origin;
    char    payload[32];
} flood_msg_t;

static bool g_seen[256];   /* index by (unsigned char)origin */

static void start_flood(void *arg);

static void on_recv(char sender, const uint8_t *data, size_t len)
{
    if (len < sizeof(flood_msg_t)) return;
    const flood_msg_t *m = (const flood_msg_t *)data;
    if (m->type != MSG_FLOOD) return;
    if (g_seen[(unsigned char)m->origin]) return;
    g_seen[(unsigned char)m->origin] = true;
    wisim_log("got '%s' from %c (via %c)", m->payload, m->origin, sender);
    wisim_broadcast(data, len);
}

static void start_flood(void *arg)
{
    (void)arg;
    char self = wisim_self();
    g_seen[(unsigned char)self] = true;
    flood_msg_t m = { .type = MSG_FLOOD, .origin = self };
    snprintf(m.payload, sizeof(m.payload), "hello!");
    wisim_log("starts flood: '%s'", m.payload);
    wisim_broadcast((uint8_t *)&m, sizeof(m));
}

void app_main(void)
{
    wisim_config_t cfg = { .channel = 1, .on_recv = on_recv };
    wisim_begin(&cfg);
    if (wisim_self() == 'A') wisim_schedule(1000, start_flood, NULL);
}
