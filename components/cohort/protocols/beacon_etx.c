#include "collection_internal.h"

#define BEACON_TAG 0xE1
#define WINDOW_MASK ((UINT32_C(1) << COL_WINDOW) - 1u)

static unsigned expected(unsigned end) { return end < COL_WINDOW ? end + 1 : COL_WINDOW; }

static unsigned received(uint32_t bitmap)
{
    unsigned count = 0;
    for (; bitmap != 0; bitmap &= bitmap - 1u) ++count;
    return count;
}

static bool fresh_feedback(const col_estimator *state, const col_peer *peer)
{
    return peer->feedback && state->at - peer->feedback_at < state->ttl &&
           state->sequence - peer->feedback_end < COL_WINDOW;
}

static unsigned ceil_div(unsigned n, unsigned d) { return (n + d - 1) / d; }

int32_t col_link_cost(const col_estimator *state, unsigned index)
{
    const col_peer *peer = &state->peers[index];
    if (!peer->present || !fresh_feedback(state, peer) || peer->feedback_count == 0) return -1;
    return (int32_t)ceil_div(COL_SCALE * expected(peer->high) * expected(peer->feedback_end),
                             received(peer->bitmap) * peer->feedback_count);
}

bool col_estimator_init(col_estimator *state, const cJSON *config)
{
    uint64_t epoch = col_option(config, "epoch", 1);
    uint64_t ttl = col_option(config, "ttl_ms", 25000);
    uint64_t capacity = col_option(config, "capacity", COL_MAX_PEERS);
    state->id = col_char(config, "id");
    if (!col_id(state->id) || epoch == 0 || epoch > UINT16_MAX || ttl == 0 || ttl > INT32_MAX ||
        capacity == 0 || capacity > COL_MAX_PEERS) return false;
    state->epoch = (uint16_t)epoch;
    state->ttl = (uint32_t)ttl;
    state->capacity = (uint8_t)capacity;
    state->sequence = -1;
    state->cursor = -1;
    return true;
}

static void emit_probe(col_estimator *state, cJSON *actions)
{
    if (state->sequence == UINT16_MAX) return;
    uint8_t raw[COL_MAX_FRAME] = {BEACON_TAG, (uint8_t)state->id};
    col_write(&raw[2], state->epoch);
    col_write(&raw[4], (uint16_t)++state->sequence);
    const int start = state->cursor;
    for (int offset = 1; offset <= COL_NODES && raw[6] < 2; ++offset) {
        int index = (start + offset) % COL_NODES;
        const col_peer *peer = &state->peers[index];
        if (!peer->present) continue;
        uint8_t *report = &raw[7 + 6 * raw[6]++];
        report[0] = (uint8_t)col_letter((unsigned)index);
        col_write(&report[1], peer->epoch);
        col_write(&report[3], peer->high);
        report[5] = (uint8_t)received(peer->bitmap);
        state->cursor = (int8_t)index;
    }
    cJSON_AddItemToArray(actions, col_radio("broadcast", '\0', raw, 7 + 6u * raw[6]));
}

static bool valid_probe(const uint8_t *raw, size_t length, char sender, char own)
{
    if (length < 7 || raw[0] != BEACON_TAG || raw[1] != (uint8_t)sender || !col_id(sender) ||
        sender == own || col_read(&raw[2]) == 0 || raw[6] > 2 || length != 7 + 6u * raw[6]) return false;
    if (raw[6] == 2 && raw[7] == raw[13]) return false;
    for (unsigned index = 7; index < length; index += 6) {
        if (!col_id((char)raw[index]) || raw[index] == raw[1] || col_read(&raw[index + 1]) == 0 ||
            raw[index + 5] > expected(col_read(&raw[index + 3]))) return false;
    }
    return true;
}

static void place_peer(col_estimator *state, col_peer *peer)
{
    if (peer->present) return;
    unsigned count = 0;
    col_peer *oldest = NULL;
    for (unsigned index = 0; index < COL_NODES; ++index) {
        col_peer *candidate = &state->peers[index];
        if (!candidate->present) continue;
        ++count;
        if (oldest == NULL || candidate->updated < oldest->updated) oldest = candidate;
    }
    if (count == state->capacity && oldest != NULL) oldest->present = false;
    peer->present = true;
}

static void receive_probe(col_estimator *state, char sender, const uint8_t *raw, size_t length)
{
    if (!valid_probe(raw, length, sender, state->id)) return;
    const uint16_t epoch = col_read(&raw[2]);
    const uint16_t sequence = col_read(&raw[4]);
    col_peer *peer = &state->peers[col_index(sender)];
    if (epoch < peer->epoch || (!peer->present && epoch == peer->epoch && sequence <= peer->high)) return;
    if (!peer->present || epoch > peer->epoch) {
        place_peer(state, peer);
        peer->bitmap = 1;
        peer->feedback = false;
        peer->epoch = epoch;
    } else if (sequence <= peer->high) {
        unsigned offset = peer->high - sequence;
        if (offset < COL_WINDOW) peer->bitmap |= UINT32_C(1) << offset;
        return;
    } else {
        unsigned shift = sequence - peer->high;
        peer->bitmap = shift < COL_WINDOW ? ((peer->bitmap << shift) | 1u) & WINDOW_MASK : 1;
    }
    peer->high = sequence;
    peer->updated = state->at;
    for (unsigned index = 7; index < length; index += 6) {
        uint16_t end = col_read(&raw[index + 3]);
        uint8_t count = raw[index + 5];
        if (raw[index] != (uint8_t)state->id || col_read(&raw[index + 1]) != state->epoch ||
            state->sequence < end || state->sequence - end >= COL_WINDOW) continue;
        if (!peer->feedback || end > peer->feedback_end ||
            (end == peer->feedback_end && count > peer->feedback_count)) {
            peer->feedback = true;
            peer->feedback_end = end;
            peer->feedback_count = count;
            peer->feedback_at = state->at;
        }
    }
}

void col_estimator_step(col_estimator *state, const cJSON *event, cJSON *actions)
{
    uint64_t time;
    if (!col_uint(event, "at", &time) || time < state->at) return;
    state->at = time;
    for (unsigned i = 0; i < COL_NODES; ++i) {
        col_peer *peer = &state->peers[i];
        if (peer->present && state->at - peer->updated >= state->ttl) peer->present = false;
    }
    if (col_kind(event, "probe")) {
        emit_probe(state, actions);
    } else if (col_kind(event, "receive")) {
        uint8_t raw[COL_MAX_FRAME];
        size_t length = col_frame(event, raw);
        receive_probe(state, col_char(event, "from"), raw, length);
    }
}

static cJSON *init(const cJSON *config)
{
    col_estimator state = {0};
    return col_estimator_init(&state, config) ? col_pack(&state, sizeof state) : NULL;
}

static cJSON *step(cJSON *encoded, const cJSON *event)
{
    cJSON *actions = cJSON_CreateArray();
    col_estimator state;
    if (col_load(encoded, &state, sizeof state)) {
        col_estimator_step(&state, event, actions);
        col_save(encoded, &state, sizeof state);
    }
    return actions;
}

static cJSON *ratio(unsigned numerator, unsigned denominator)
{
    int values[] = {(int)numerator, (int)denominator};
    return cJSON_CreateIntArray(values, 2);
}

static cJSON *observe(const cJSON *encoded)
{
    col_estimator state;
    if (!col_load(encoded, &state, sizeof state)) return NULL;
    cJSON *result = cJSON_CreateObject();
    cJSON_AddNumberToObject(result, "sequence", state.sequence);
    cJSON *table = cJSON_AddObjectToObject(result, "peers");
    for (unsigned i = 0; i < COL_NODES; ++i) {
        const col_peer *peer = &state.peers[i];
        if (!peer->present) continue;
        char key[] = {col_letter(i), '\0'};
        cJSON *row = cJSON_AddObjectToObject(table, key);
        unsigned incoming = received(peer->bitmap);
        bool outgoing = fresh_feedback(&state, peer);
        cJSON_AddNumberToObject(row, "epoch", peer->epoch);
        cJSON_AddNumberToObject(row, "end", peer->high);
        cJSON_AddItemToObject(row, "incoming", ratio(incoming, expected(peer->high)));
        cJSON_AddItemToObject(row, "outgoing", outgoing ? ratio(peer->feedback_count, expected(peer->feedback_end)) : cJSON_CreateNull());
        cJSON_AddNumberToObject(row, "incoming_cost", ceil_div(COL_SCALE * expected(peer->high), incoming));
        col_add_optional(row, "outgoing_cost", outgoing && peer->feedback_count > 0 ?
                         (int32_t)ceil_div(COL_SCALE * expected(peer->feedback_end), peer->feedback_count) : -1);
        col_add_optional(row, "ack_cost", col_link_cost(&state, i));
    }
    return result;
}

const cohort_protocol cohort_beacon_etx = {"beacon-etx", init, step, observe};
