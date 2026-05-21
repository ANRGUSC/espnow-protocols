#pragma once
#include <stdint.h>
#include <stddef.h>

typedef struct {
    char    nid;
    uint8_t mac[6];
} wisim_peer_t;

extern const wisim_peer_t WISIM_PEERS[];
extern const size_t       WISIM_PEERS_COUNT;
