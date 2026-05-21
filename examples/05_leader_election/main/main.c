/* 05_leader_election — flood-based extrema election.
 *
 * Each node picks a random value 1..100, floods it. Each node tracks
 * the max value seen; whoever holds it is the leader. Mirrors
 * PyWiSim examples/leader_election.py.
 */
#include <string.h>
#include <stdio.h>
#include "esp_random.h"
#include "wisim.h"

#define MSG_ELECT 1

typedef struct __attribute__((packed)) {
    uint8_t type;
    char    origin;
    uint8_t value;
} elect_t;

static bool    g_seen[256];
static uint8_t g_my_value;
static uint8_t g_leader_value;
static char    g_leader_nid;

static void on_recv(char sender, const uint8_t *data, size_t len)
{
    (void)sender;
    if (len < sizeof(elect_t)) return;
    const elect_t *m = (const elect_t *)data;
    if (m->type != MSG_ELECT) return;
    if (g_seen[(unsigned char)m->origin]) return;
    g_seen[(unsigned char)m->origin] = true;
    if (m->value > g_leader_value) {
        g_leader_value = m->value;
        g_leader_nid   = m->origin;
        wisim_log("new leader candidate: %c (value=%u)", g_leader_nid, g_leader_value);
    }
    wisim_broadcast(data, len);
}

static void announce(void *arg)
{
    (void)arg;
    elect_t m = { .type = MSG_ELECT, .origin = wisim_self(), .value = g_my_value };
    wisim_log("announce value=%u", g_my_value);
    wisim_broadcast((uint8_t *)&m, sizeof(m));
}

static void report(void *arg)
{
    (void)arg;
    wisim_log("FINAL: leader=%c value=%u%s",
              g_leader_nid, g_leader_value,
              (g_leader_nid == wisim_self()) ? "  <-- I am leader" : "");
}

void app_main(void)
{
    g_my_value = (esp_random() % 100) + 1;

    wisim_config_t cfg = { .channel = 1, .on_recv = on_recv };
    wisim_begin(&cfg);

    g_seen[(unsigned char)wisim_self()] = true;
    g_leader_value = g_my_value;
    g_leader_nid   = wisim_self();

    uint32_t stagger = 1000 + ((wisim_self() - 'A') * 200);
    wisim_schedule(stagger, announce, NULL);
    wisim_schedule(10000,   report,   NULL);
}
