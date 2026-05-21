/* 06_two_phase_commit — coordinator-driven atomic commit.
 *
 * 'C' is the coordinator; 'P','Q','R' are participants. 'R' votes NO,
 * which forces the protocol to ABORT. Mirrors PyWiSim
 * examples/two_phase_commit.py (we use C/P/Q/R since NIDs are single
 * chars, vs the Python's P1/P2/P3).
 */
#include <string.h>
#include <stdio.h>
#include "wisim.h"

#define MSG_PREPARE  1
#define MSG_VOTE     2
#define MSG_DECISION 3

#define VOTE_YES  1
#define VOTE_NO   0
#define DEC_COMMIT 1
#define DEC_ABORT  0

typedef struct __attribute__((packed)) { uint8_t type; uint8_t v; } simple_msg_t;

static const char PARTICIPANTS[] = {'P','Q','R'};
static const int  N_PARTS = 3;

static uint8_t g_votes[256];      /* 0xff = unseen */
static int     g_votes_in;

static void on_recv(char sender, const uint8_t *data, size_t len)
{
    if (len < sizeof(simple_msg_t)) return;
    const simple_msg_t *m = (const simple_msg_t *)data;
    char self = wisim_self();

    if (self == 'C') {
        if (m->type != MSG_VOTE) return;
        if (g_votes[(unsigned char)sender] != 0xff) return;
        g_votes[(unsigned char)sender] = m->v;
        g_votes_in++;
        wisim_log("got %s from %c", m->v == VOTE_YES ? "YES" : "NO", sender);
        if (g_votes_in >= N_PARTS) {
            int all_yes = 1;
            for (int i = 0; i < N_PARTS; ++i)
                if (g_votes[(unsigned char)PARTICIPANTS[i]] != VOTE_YES) all_yes = 0;
            simple_msg_t d = { .type = MSG_DECISION, .v = all_yes ? DEC_COMMIT : DEC_ABORT };
            wisim_log("decided %s", all_yes ? "COMMIT" : "ABORT");
            for (int i = 0; i < N_PARTS; ++i)
                wisim_unicast(PARTICIPANTS[i], (uint8_t *)&d, sizeof(d));
        }
    } else {
        if (m->type == MSG_PREPARE) {
            /* 'R' is the dissenter */
            uint8_t vote = (self == 'R') ? VOTE_NO : VOTE_YES;
            wisim_log("voting %s", vote == VOTE_YES ? "YES" : "NO");
            simple_msg_t r = { .type = MSG_VOTE, .v = vote };
            wisim_unicast(sender, (uint8_t *)&r, sizeof(r));
        } else if (m->type == MSG_DECISION) {
            wisim_log("outcome = %s", m->v == DEC_COMMIT ? "COMMIT" : "ABORT");
        }
    }
}

static void start_2pc(void *arg)
{
    (void)arg;
    wisim_log("sending PREPARE to P,Q,R");
    simple_msg_t p = { .type = MSG_PREPARE, .v = 0 };
    for (int i = 0; i < N_PARTS; ++i)
        wisim_unicast(PARTICIPANTS[i], (uint8_t *)&p, sizeof(p));
}

void app_main(void)
{
    memset(g_votes, 0xff, sizeof(g_votes));
    wisim_config_t cfg = { .channel = 1, .on_recv = on_recv };
    wisim_begin(&cfg);
    if (wisim_self() == 'C') wisim_schedule(1500, start_2pc, NULL);
}
