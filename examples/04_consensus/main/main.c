/* 04_consensus — flood-and-majority binary consensus.
 *
 * Each node picks a random 0/1 at boot. Floods its VOTE. After 15s,
 * every node counts the votes it heard and decides by majority.
 * Mirrors PyWiSim examples/consensus.py.
 */
#include <string.h>
#include <stdio.h>
#include "esp_random.h"
#include "wisim.h"

#define MSG_VOTE 1

typedef struct __attribute__((packed)) {
    uint8_t type;
    char    origin;
    uint8_t value;   /* 0 or 1 */
} vote_t;

static uint8_t g_votes[256];   /* 0/1 stored, 0xff = no vote */
static uint8_t g_my_value;

static void on_recv(char sender, const uint8_t *data, size_t len)
{
    (void)sender;
    if (len < sizeof(vote_t)) return;
    const vote_t *m = (const vote_t *)data;
    if (m->type != MSG_VOTE) return;
    if (g_votes[(unsigned char)m->origin] != 0xff) return;
    g_votes[(unsigned char)m->origin] = m->value;
    /* re-flood for reliability */
    wisim_broadcast(data, len);
}

static void propose(void *arg)
{
    (void)arg;
    vote_t m = { .type = MSG_VOTE, .origin = wisim_self(), .value = g_my_value };
    wisim_log("propose vote=%u", g_my_value);
    wisim_broadcast((uint8_t *)&m, sizeof(m));
}

static void decide(void *arg)
{
    (void)arg;
    int ones = 0, total = 0;
    for (int i = 0; i < 256; ++i) if (g_votes[i] != 0xff) { ones += g_votes[i]; total++; }
    int d = (total > 0 && ones * 2 > total) ? 1 : 0;
    wisim_log("decided=%d (votes seen=%d, ones=%d)", d, total, ones);
}

void app_main(void)
{
    memset(g_votes, 0xff, sizeof(g_votes));
    g_my_value = esp_random() & 1;

    wisim_config_t cfg = { .channel = 1, .on_recv = on_recv };
    wisim_begin(&cfg);

    g_votes[(unsigned char)wisim_self()] = g_my_value;
    /* stagger proposal slightly so logs don't all collide */
    uint32_t stagger = 1000 + ((wisim_self() - 'A') * 200);
    wisim_schedule(stagger, propose, NULL);
    wisim_schedule(15000, decide, NULL);
}
