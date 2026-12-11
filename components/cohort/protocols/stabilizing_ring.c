#include "transfer_values.h"

enum { MAX_SEQUENCE = 65535 };

static cJSON *init(const cJSON *config) {
    cJSON *state = cohort_obj();
    int64_t count = cohort_int(config, "size", 0);
    int64_t modulus = cohort_int(config, "modulus", 0);
    int64_t value = cohort_int(config, "value", -1);
    const char *mode = cohort_string(config, "mode");
    bool atomic = !*mode || strcmp(mode, "atomic") == 0;
    bool cached = strcmp(mode, "cached") == 0;
    if (!(2 <= count && count <= modulus && modulus <= 256 &&
          transfer_between(value, 0, modulus - 1) && (atomic || cached))) {
        cJSON_Delete(state);
        return NULL;
    }
    cJSON_AddStringToObject(state, "predecessor", cohort_string(config, "predecessor"));
    cJSON_AddBoolToObject(state, "bottom", cohort_bool(config, "bottom"));
    cJSON_AddBoolToObject(state, "cached", cached);
    cohort_set_int(state, "modulus", modulus);
    cohort_set_int(state, "value", value);
    cohort_set_int(state, "moves", 0);
    cohort_set_int(state, "sequence", 0);
    cohort_set_int(state, "cached_sequence", 0);
    cJSON_AddNullToObject(state, "cached_value");
    return state;
}

static cJSON *step(cJSON *state, const cJSON *event) {
    cJSON *out = cohort_arr();
    bool cached = cohort_bool(state, "cached");
    bool bottom = cohort_bool(state, "bottom");
    int64_t modulus = cohort_int(state, "modulus", 0);
    int64_t value = cohort_int(state, "value", -1);
    int64_t sequence = cohort_int(state, "sequence", 0);
    if (cohort_is(event, "advertise") && cached && sequence < MAX_SEQUENCE) {
        cJSON *frame = transfer_frame("register");
        cohort_set_int(state, "sequence", sequence + 1);
        cJSON_AddNumberToObject(frame, "sequence", (double)(sequence + 1));
        cJSON_AddNumberToObject(frame, "value", (double)value);
        transfer_send(out, NULL, frame);
    }
    if (cohort_is(event, "receive") && cached &&
        strcmp(cohort_string(event, "from"), cohort_string(state, "predecessor")) == 0) {
        const cJSON *frame = cohort_get(event, "frame");
        int64_t received = cohort_int(frame, "sequence", 0);
        int64_t remote = cohort_int(frame, "value", -1);
        if (transfer_frame_is(frame, "register") && transfer_between(remote, 0, modulus - 1) &&
            transfer_between(received, cohort_int(state, "cached_sequence", 0) + 1, MAX_SEQUENCE)) {
            cohort_set_int(state, "cached_sequence", received);
            cohort_set_int(state, "cached_value", remote);
        }
    }
    if (cohort_is(event, "activate")) {
        int64_t read = cached ? cohort_int(state, "cached_value", -1) : cohort_int(event, "read", -1);
        if (transfer_between(read, 0, modulus - 1) && (read == value) == bottom) {
            int64_t next = bottom ? (value + 1) % modulus : read;
            cJSON *move = cohort_action("move");
            cohort_set_int(state, "value", next);
            cohort_set_int(state, "moves", cohort_int(state, "moves", 0) + 1);
            cJSON_AddNumberToObject(move, "before", (double)value);
            cJSON_AddNumberToObject(move, "read", (double)read);
            cJSON_AddNumberToObject(move, "after", (double)next);
            cohort_add(out, move);
        }
    }
    return out;
}

static cJSON *observe(const cJSON *state) {
    cJSON *view = cohort_obj();
    cohort_set(view, "value", cohort_copy(cohort_get(state, "value")));
    cohort_set(view, "moves", cohort_copy(cohort_get(state, "moves")));
    cohort_set(view, "cached_value", cohort_copy(cohort_get(state, "cached_value")));
    return view;
}

const cohort_protocol cohort_stabilizing_ring = {"stabilizing-ring", init, step, observe};
