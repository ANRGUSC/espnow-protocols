#include "collection_internal.h"

#define ADVERTISEMENT 0xE4
#define DATA 0xE5

typedef struct {
    col_base base;
    uint8_t length, head, capacity, penalty, rate;
    col_item queue[COL_MAX_QUEUE];
} bcp_state;

static void accept(bcp_state *state, cJSON *actions, const col_item *item)
{
    if (state->base.estimator.id == state->base.sink) {
        cJSON_AddItemToArray(actions, col_delivery(&state->base, item));
    } else if (state->length == state->capacity) {
        cJSON_AddItemToArray(actions, col_drop(&state->base, item, "queue-full"));
    } else {
        unsigned tail = (state->head + state->length) % COL_MAX_QUEUE;
        state->queue[tail] = *item;
        ++state->length;
    }
}

static void service(bcp_state *state, cJSON *actions)
{
    if (state->length == 0) return;
    cJSON *choice = cohort_action("choice");
    cJSON *scores = cJSON_AddArrayToObject(choice, "scores");
    int64_t highest = 0;
    char best = '\0';
    for (unsigned i = 0; i < COL_NODES; ++i) {
        int32_t cost = col_fresh_cost(&state->base, i);
        if (cost < 0) continue;
        uint16_t backlog = state->base.ads[i].value;
        int64_t score = ((int64_t)COL_SCALE * (state->length - backlog) - (int64_t)state->penalty * cost) * state->rate;
        cJSON *candidate = cJSON_CreateObject();
        col_add_char(candidate, "peer", col_letter(i));
        cJSON_AddNumberToObject(candidate, "backlog", backlog);
        cJSON_AddNumberToObject(candidate, "etx", cost);
        cJSON_AddNumberToObject(candidate, "score", (double)score);
        cJSON_AddItemToArray(scores, candidate);
        if (score > highest) {
            best = col_letter(i);
            highest = score;
        }
    }
    col_add_char(choice, "peer", best);
    cJSON_AddNumberToObject(choice, "backlog", state->length);
    cJSON_AddItemToArray(actions, choice);
    if (best != '\0') {
        cJSON_AddItemToArray(actions, col_request(&state->base, DATA, best, &state->queue[state->head], -1));
        state->head = (state->head + 1) % COL_MAX_QUEUE;
        --state->length;
    }
}

static cJSON *init(const cJSON *config)
{
    bcp_state state = {0};
    uint64_t capacity = col_option(config, "queue_capacity", COL_MAX_QUEUE);
    uint64_t penalty = col_option(config, "penalty", 1);
    uint64_t rate = col_option(config, "rate", 1);
    if (!col_base_init(&state.base, config) || capacity == 0 || capacity > COL_MAX_QUEUE ||
        penalty > UINT8_MAX || rate == 0 || rate > UINT8_MAX) return NULL;
    state.capacity = (uint8_t)capacity;
    state.penalty = (uint8_t)penalty;
    state.rate = (uint8_t)rate;
    return col_pack(&state, sizeof state);
}

static cJSON *step(cJSON *stored, const cJSON *event)
{
    cJSON *actions = cJSON_CreateArray();
    bcp_state state;
    if (!col_load(stored, &state, sizeof state)) return actions;
    col_estimator_step(&state.base.estimator, event, actions);
    if (col_kind(event, "receive")) {
        char sender = col_char(event, "from");
        uint8_t raw[COL_MAX_FRAME];
        size_t length = col_frame(event, raw);
        col_ad ad;
        if (col_parse_ad(ADVERTISEMENT, raw, length, sender, state.base.estimator.id, &ad) &&
            ad.value <= COL_MAX_QUEUE && (sender != state.base.sink || ad.value == 0)) col_update_ad(&state.base, sender, ad);
        col_envelope received;
        if (col_parse_data(DATA, raw, length, sender, state.base.estimator.id, false, &received) &&
            col_record(&state.base, sender, &received)) accept(&state, actions, &received.item);
    } else if (col_kind(event, "inject")) {
        col_item item;
        if (col_inject(&state.base, event, &item)) accept(&state, actions, &item);
    } else if (col_kind(event, "advertise")) {
        col_announce(&state.base, actions, ADVERTISEMENT, state.length);
    } else if (col_kind(event, "service")) {
        service(&state, actions);
    }
    col_save(stored, &state, sizeof state);
    return actions;
}

static cJSON *observe(const cJSON *stored)
{
    bcp_state state;
    if (!col_load(stored, &state, sizeof state)) return NULL;
    cJSON *result = cJSON_CreateObject();
    cJSON *queued = cJSON_AddArrayToObject(result, "queued");
    for (unsigned i = 0; i < state.length; ++i) {
        cJSON_AddItemToArray(queued, col_identity(&state.queue[(state.head + i) % COL_MAX_QUEUE]));
    }
    col_observe_ledger(result, &state.base.ledger);
    return result;
}

const cohort_protocol cohort_bcp_collection = {"bcp-collection", init, step, observe};
