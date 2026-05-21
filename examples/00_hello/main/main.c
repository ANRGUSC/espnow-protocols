/* 00_hello — smallest possible wisim demo.
 *
 * 'A' broadcasts "hi" every 2 seconds. Every other board logs receipt.
 * Smoke test for the wisim API.
 */
#include <stdio.h>
#include <string.h>
#include "wisim.h"

typedef struct __attribute__((packed)) {
    uint8_t type;       /* 1 = HELLO */
    char    text[16];
} hello_msg_t;

#define MSG_HELLO 1

static void send_hello(void *arg);

static void on_recv(char sender, const uint8_t *data, size_t len)
{
    if (len < sizeof(hello_msg_t)) return;
    const hello_msg_t *m = (const hello_msg_t *)data;
    if (m->type != MSG_HELLO) return;
    wisim_log("got '%s' from %c", m->text, sender);
}

static void send_hello(void *arg)
{
    (void)arg;
    hello_msg_t m = { .type = MSG_HELLO };
    snprintf(m.text, sizeof(m.text), "hi");
    wisim_broadcast((uint8_t *)&m, sizeof(m));
    wisim_log("broadcast hi");
    wisim_schedule(2000, send_hello, NULL);
}

void app_main(void)
{
    wisim_config_t cfg = { .channel = 1, .on_recv = on_recv };
    wisim_begin(&cfg);
    if (wisim_self() == 'A') {
        wisim_schedule(1000, send_hello, NULL);
    }
}
