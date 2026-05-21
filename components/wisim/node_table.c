/* node_table.c — YOU MUST EDIT THIS FILE.
 *
 * Each entry binds a single-character node ID (NID) to the 6-byte MAC of
 * one of your ESP32-C3 boards. The same firmware image is flashed to every
 * board; at boot, wisim_begin() looks up the board's own MAC in this table
 * to learn which NID it is.
 *
 * How to populate:
 *   1. Build & flash tools/print_mac to each board.
 *   2. Read the BOARD_MAC=xx:xx:xx:xx:xx:xx line from each board's serial.
 *   3. Replace the zero MACs below. Assign NIDs in the order your examples
 *      expect (most examples use 'A'..'E' on a line topology).
 *
 * You can have more entries here than boards on hand; only the ones whose
 * MACs match real hardware will be self-assigned.
 */
#include "node_table.h"

const wisim_peer_t WISIM_PEERS[] = {
    {'A', {0x00, 0x00, 0x00, 0x00, 0x00, 0x00}},
    {'B', {0x00, 0x00, 0x00, 0x00, 0x00, 0x00}},
    {'C', {0x00, 0x00, 0x00, 0x00, 0x00, 0x00}},
    {'D', {0x00, 0x00, 0x00, 0x00, 0x00, 0x00}},
    {'E', {0x00, 0x00, 0x00, 0x00, 0x00, 0x00}},
    {'F', {0x00, 0x00, 0x00, 0x00, 0x00, 0x00}},
    /* Add 'P','Q','R' here for the two-phase-commit example, etc. */
    {'P', {0x00, 0x00, 0x00, 0x00, 0x00, 0x00}},
    {'Q', {0x00, 0x00, 0x00, 0x00, 0x00, 0x00}},
    {'R', {0x00, 0x00, 0x00, 0x00, 0x00, 0x00}},
};
const size_t WISIM_PEERS_COUNT = sizeof(WISIM_PEERS) / sizeof(WISIM_PEERS[0]);
