/* Stand-in node table for the host compile check. */
#include "node_table.h"

const wisim_peer_t WISIM_PEERS[] = {
    {'A', {0,0,0,0,0,1}}, {'B', {0,0,0,0,0,2}}, {'C', {0,0,0,0,0,3}},
    {'D', {0,0,0,0,0,4}}, {'E', {0,0,0,0,0,5}}, {'F', {0,0,0,0,0,6}},
    {'P', {0,0,0,0,0,7}}, {'Q', {0,0,0,0,0,8}}, {'R', {0,0,0,0,0,9}},
};
const size_t WISIM_PEERS_COUNT = sizeof(WISIM_PEERS) / sizeof(WISIM_PEERS[0]);
