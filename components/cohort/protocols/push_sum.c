#include "transfer_values.h"

enum { MAX_TRANSFERS = 32, MAX_MASS = INT32_MAX };

static cJSON *init(const cJSON *config) {
    const cJSON *peers = cohort_get(config, "peers");
    int64_t mass = cohort_int(config, "sum", -1);
    int64_t weight = cohort_int(config, "weight", -1);
    if (!cJSON_IsArray(peers) || cJSON_GetArraySize(peers) > 8 ||
        transfer_has_peer(peers, cohort_string(config, "id")) ||
        !transfer_between(mass, 0, MAX_MASS) || !transfer_between(weight, 1, MAX_MASS)) return NULL;
    cJSON *state = cohort_obj();
    cohort_set(state, "peers", cohort_copy(peers));
    cohort_set(state, "receipts", cohort_obj());
    cohort_set_int(state, "sum", mass);
    cohort_set_int(state, "weight", weight);
    cohort_set_int(state, "sent", 0);
    return state;
}

static void push(cJSON *state, const cJSON *event, cJSON *out) {
    int64_t sent = cohort_int(state, "sent", 0);
    int64_t mass = cohort_int(state, "sum", 0);
    int64_t weight = cohort_int(state, "weight", 0);
    const char *peer = cohort_string(event, "to");
    if (!transfer_has_peer(cohort_get(state, "peers"), peer) || sent >= MAX_TRANSFERS || weight < 2) return;
    cJSON *frame = transfer_frame("share");
    cJSON_AddNumberToObject(frame, "transfer", (double)(sent + 1));
    cJSON_AddNumberToObject(frame, "sum", (double)(mass / 2));
    cJSON_AddNumberToObject(frame, "weight", (double)(weight / 2));
    cohort_set_int(state, "sum", mass - mass / 2);
    cohort_set_int(state, "weight", weight - weight / 2);
    cohort_set_int(state, "sent", sent + 1);
    transfer_send(out, peer, frame);
}

static void receive(cJSON *state, const cJSON *event, cJSON *out) {
    const char *sender = cohort_string(event, "from");
    const cJSON *frame = cohort_get(event, "frame");
    int64_t number = cohort_int(frame, "transfer", -1);
    int64_t incoming_mass = cohort_int(frame, "sum", -1);
    int64_t incoming_weight = cohort_int(frame, "weight", -1);
    int64_t mass = cohort_int(state, "sum", 0);
    int64_t weight = cohort_int(state, "weight", 0);
    if (!transfer_has_peer(cohort_get(state, "peers"), sender) || !transfer_frame_is(frame, "share") ||
        !transfer_between(number, 1, MAX_TRANSFERS) || !transfer_between(incoming_mass, 0, MAX_MASS - mass) ||
        !transfer_between(incoming_weight, 1, MAX_MASS - weight)) return;
    cJSON *receipts = cJSON_GetObjectItemCaseSensitive(state, "receipts");
    uint32_t bit = UINT32_C(1) << (number - 1);
    uint32_t seen = (uint32_t)cohort_int(receipts, sender, 0);
    if (seen & bit) return;
    cohort_set_int(receipts, sender, (int64_t)(seen | bit));
    cohort_set_int(state, "sum", mass + incoming_mass);
    cohort_set_int(state, "weight", weight + incoming_weight);
    cJSON *accepted = cohort_action("accepted");
    cJSON_AddStringToObject(accepted, "from", sender);
    cJSON_AddNumberToObject(accepted, "transfer", (double)number);
    cJSON_AddNumberToObject(accepted, "sum", (double)incoming_mass);
    cJSON_AddNumberToObject(accepted, "weight", (double)incoming_weight);
    cohort_add(out, accepted);
}

static cJSON *step(cJSON *state, const cJSON *event) {
    cJSON *out = cohort_arr();
    if (cohort_is(event, "push")) push(state, event, out);
    if (cohort_is(event, "receive")) receive(state, event, out);
    return out;
}

static cJSON *observe(const cJSON *state) {
    cJSON *view = cohort_obj();
    cohort_set(view, "sum", cohort_copy(cohort_get(state, "sum")));
    cohort_set(view, "weight", cohort_copy(cohort_get(state, "weight")));
    cohort_set(view, "sent", cohort_copy(cohort_get(state, "sent")));
    return view;
}

const cohort_protocol cohort_push_sum = {"push-sum", init, step, observe};
