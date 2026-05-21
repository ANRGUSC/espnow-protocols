/* 02_echo — Echo algorithm: build a spanning tree from initiator 'A'.
 *
 * Each node picks the first EXPLORE sender as its parent, forwards
 * EXPLORE to other neighbors, and ECHOs upward once all subtree echoes
 * are in. Mirrors PyWiSim examples/echo.py.
 *
 * "Neighbors" here = every other peer in the node table. To get true
 * multi-hop tree-building on a single desk, use rssi_threshold to drop
 * far peers.
 */
#include <string.h>
#include <stdio.h>
#include "wisim.h"
#include "node_table.h"

#define MSG_EXPLORE 1
#define MSG_ECHO    2

typedef struct __attribute__((packed)) {
    uint8_t type;
    char    from;     /* for ECHO: who is echoing */
} echo_msg_t;

static char g_parent = 0;       /* 0=none, '#'=root marker */
static int  g_echoes_needed = 0;
static int  g_echoes_got    = 0;
static char g_children[16];
static int  g_n_children = 0;

/* Enumerate neighbors = all known peers other than self. */
static int neighbors(char *out, int cap)
{
    char self = wisim_self();
    int n = 0;
    static const uint8_t zero[6] = {0};
    for (size_t i = 0; i < WISIM_PEERS_COUNT && n < cap; ++i) {
        if (WISIM_PEERS[i].nid == self) continue;
        if (memcmp(WISIM_PEERS[i].mac, zero, 6) == 0) continue;
        out[n++] = WISIM_PEERS[i].nid;
    }
    return n;
}

static void on_recv(char sender, const uint8_t *data, size_t len)
{
    if (len < sizeof(echo_msg_t)) return;
    const echo_msg_t *m = (const echo_msg_t *)data;

    if (m->type == MSG_EXPLORE) {
        if (g_parent == 0) {
            g_parent = sender;
            char nbrs[16];
            int n = neighbors(nbrs, 16);
            /* others = neighbors minus sender */
            int others = 0;
            for (int i = 0; i < n; ++i) if (nbrs[i] != sender) others++;
            g_echoes_needed = others;
            if (others == 0) {
                echo_msg_t r = { .type = MSG_ECHO, .from = wisim_self() };
                wisim_unicast(sender, (uint8_t *)&r, sizeof(r));
            } else {
                echo_msg_t e = { .type = MSG_EXPLORE };
                for (int i = 0; i < n; ++i) if (nbrs[i] != sender) {
                    wisim_unicast(nbrs[i], (uint8_t *)&e, sizeof(e));
                }
            }
        } else {
            /* already have a parent: echo back immediately */
            echo_msg_t r = { .type = MSG_ECHO, .from = wisim_self() };
            wisim_unicast(sender, (uint8_t *)&r, sizeof(r));
        }
    } else if (m->type == MSG_ECHO) {
        if (g_n_children < (int)sizeof(g_children)) g_children[g_n_children++] = m->from;
        g_echoes_got++;
        if (g_echoes_got >= g_echoes_needed) {
            if (g_parent == '#') {
                wisim_log("echo complete! tree built. children: %.*s",
                          g_n_children, g_children);
            } else {
                echo_msg_t r = { .type = MSG_ECHO, .from = wisim_self() };
                wisim_unicast(g_parent, (uint8_t *)&r, sizeof(r));
            }
        }
    }
}

static void initiate(void *arg)
{
    (void)arg;
    g_parent = '#';
    char nbrs[16];
    int n = neighbors(nbrs, 16);
    g_echoes_needed = n;
    wisim_log("initiating echo, %d neighbors", n);
    echo_msg_t e = { .type = MSG_EXPLORE };
    for (int i = 0; i < n; ++i) wisim_unicast(nbrs[i], (uint8_t *)&e, sizeof(e));
}

void app_main(void)
{
    /* tighten radio reach to encourage multi-hop tree on a single desk */
    wisim_config_t cfg = { .channel = 1, .rssi_threshold = 0, .on_recv = on_recv };
    wisim_begin(&cfg);
    if (wisim_self() == 'A') wisim_schedule(1500, initiate, NULL);
}
