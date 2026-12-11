#include "collection_internal.h"

#define ADVERTISEMENT 0xE2
#define DATA 0xE3

typedef struct {
    col_base base;
    uint16_t hysteresis;
    char parent;
    int32_t cost;
    col_mark invalid[COL_NODES];
} ctp_state;

static void select_parent(ctp_state *state, cJSON *actions)
{
    if (state->base.estimator.id == state->base.sink) return;
    char best = '\0';
    int32_t cheapest = -1;
    int32_t incumbent = -1;
    for (unsigned i = 0; i < COL_NODES; ++i) {
        const col_ad *ad = &state->base.ads[i];
        char node = col_letter(i);
        int32_t link = col_fresh_cost(&state->base, i);
        if (link < 0 || !col_mark_newer(ad->mark, state->invalid[i]) ||
            (ad->value == 0) != (node == state->base.sink)) continue;
        int32_t total = ad->value + link;
        if (total > COL_MAX_RANK) continue;
        if (node == state->parent) incumbent = total;
        if (cheapest < 0 || total < cheapest) {
            best = node;
            cheapest = total;
        }
    }
    if (incumbent >= 0 && incumbent < cheapest + state->hysteresis) {
        best = state->parent;
        cheapest = incumbent;
    }
    if (best == state->parent && cheapest == state->cost) return;
    state->parent = best;
    state->cost = cheapest;
    cJSON *chosen = cohort_action("route");
    col_add_char(chosen, "parent", best);
    col_add_optional(chosen, "cost", cheapest);
    cJSON_AddItemToArray(actions, chosen);
}

static void advertise(ctp_state *state, cJSON *actions)
{
    col_announce(&state->base, actions, ADVERTISEMENT, state->cost < 0 ? UINT16_MAX : (uint16_t)state->cost);
}

static cJSON *forward(ctp_state *state, const col_item *item)
{
    if (state->base.estimator.id == state->base.sink) return col_delivery(&state->base, item);
    if (state->parent == '\0') return col_drop(&state->base, item, "no-route");
    return col_request(&state->base, DATA, state->parent, item, state->cost);
}

static void receive_data(ctp_state *state, cJSON *actions, char sender, const col_envelope *frame)
{
    if (!col_record(&state->base, sender, frame)) return;
    if (state->cost >= 0 && state->cost < frame->rank && frame->rank <= COL_MAX_RANK) {
        cJSON_AddItemToArray(actions, forward(state, &frame->item));
        return;
    }
    unsigned i = col_index(sender);
    state->invalid[i] = state->base.ads[i].mark;
    cJSON_AddItemToArray(actions, col_drop(&state->base, &frame->item, "inconsistent-gradient"));
    select_parent(state, actions);
    advertise(state, actions);
}

static cJSON *init(const cJSON *config)
{
    ctp_state state = {0};
    uint64_t margin = col_option(config, "hysteresis", 150);
    if (!col_base_init(&state.base, config) || margin > COL_MAX_RANK) return NULL;
    state.hysteresis = (uint16_t)margin;
    state.cost = state.base.estimator.id == state.base.sink ? 0 : -1;
    return col_pack(&state, sizeof state);
}

static cJSON *step(cJSON *stored, const cJSON *event)
{
    cJSON *actions = cJSON_CreateArray();
    ctp_state state;
    if (!col_load(stored, &state, sizeof state)) return actions;
    col_estimator_step(&state.base.estimator, event, actions);
    col_envelope received;
    char sender = '\0';
    bool data = false;
    if (col_kind(event, "receive")) {
        sender = col_char(event, "from");
        uint8_t raw[COL_MAX_FRAME];
        size_t length = col_frame(event, raw);
        col_ad ad;
        if (col_parse_ad(ADVERTISEMENT, raw, length, sender, state.base.estimator.id, &ad) &&
            (ad.value <= COL_MAX_RANK || ad.value == UINT16_MAX)) col_update_ad(&state.base, sender, ad);
        data = col_parse_data(DATA, raw, length, sender, state.base.estimator.id, true, &received);
    }
    select_parent(&state, actions);
    if (data) receive_data(&state, actions, sender, &received);
    else if (col_kind(event, "advertise")) advertise(&state, actions);
    else if (col_kind(event, "inject")) {
        col_item item;
        if (col_inject(&state.base, event, &item)) cJSON_AddItemToArray(actions, forward(&state, &item));
    }
    col_save(stored, &state, sizeof state);
    return actions;
}

static cJSON *observe(const cJSON *stored)
{
    ctp_state state;
    if (!col_load(stored, &state, sizeof state)) return NULL;
    cJSON *result = cJSON_CreateObject();
    col_add_char(result, "parent", state.parent);
    col_add_optional(result, "cost", state.cost);
    col_observe_ledger(result, &state.base.ledger);
    return result;
}

const cohort_protocol cohort_ctp_collection = {"ctp-collection", init, step, observe};
