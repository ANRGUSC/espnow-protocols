/* wisim.h — minimal wireless API for ESP-NOW, modeled on PyWiSim.
 *
 * Subclass nothing. Just register an on_recv callback, then call
 * wisim_broadcast / wisim_unicast / wisim_schedule from anywhere.
 *
 * One firmware image runs on every board; each board's role ('A','B',...)
 * is derived at boot from its MAC via the table in node_table.c.
 */
#pragma once
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

#define WISIM_BCAST       0xFF   /* dest_nid value meaning "broadcast" */
#define WISIM_MAX_PAYLOAD 240    /* ESP-NOW limit is 250; we reserve 10 */
#define WISIM_NO_NID      0x00

typedef void (*wisim_recv_cb_t)(char sender_nid, const uint8_t *data, size_t len);
typedef void (*wisim_timer_cb_t)(void *arg);

typedef struct {
    uint8_t channel;          /* WiFi channel, 1..13. 0 => default 1. */
    int8_t  rssi_threshold;   /* drop recvd packets weaker than this. 0 => disabled.
                                 Use e.g. -50 to simulate a smaller tx_range on a desk. */
    wisim_recv_cb_t on_recv;  /* user callback; runs on a dedicated task */
} wisim_config_t;

/* Bring up WiFi (STA, no AP join) + ESP-NOW, register all known peers,
 * spawn the dispatcher task. Returns 0 on success, negative on failure. */
int  wisim_begin(const wisim_config_t *cfg);

/* This device's NID, derived from MAC at boot. Returns WISIM_NO_NID if unknown. */
char wisim_self(void);

int  wisim_broadcast(const uint8_t *data, size_t len);
int  wisim_unicast(char dest_nid, const uint8_t *data, size_t len);

/* One-shot timer. cb runs on the dispatcher task, safe to call wisim_* from. */
int  wisim_schedule(uint32_t delay_ms, wisim_timer_cb_t cb, void *arg);

/* Printf wrapper: prefixes "[t=%.3fs] [<self>] ". */
void wisim_log(const char *fmt, ...);

#ifdef __cplusplus
}
#endif
