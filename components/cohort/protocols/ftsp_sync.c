#include "transfer_values.h"

enum { MAX_TICK = 100000, MAX_SEQUENCE = 65535, SAMPLES = 4, MIN_SPACING = 10, MAX_DELAY = 100 };

typedef struct {
    int64_t local;
    int64_t root;
} sample;

typedef struct {
    int64_t slope;
    int64_t denominator;
    int64_t sum_x;
    int64_t sum_y;
} clock_fit;

static cJSON *init(const cJSON *config) {
    const char *node = cohort_string(config, "id");
    const char *root = cohort_string(config, "root");
    const cJSON *peers = cohort_get(config, "peers");
    int64_t offset = cohort_int(config, "offset", 0);
    int64_t ppm = cohort_int(config, "ppm", 0);
    int64_t holdover = cohort_int(config, "holdover", 2000);
    if (!*node || !*root || (peers && (!cJSON_IsArray(peers) || cJSON_GetArraySize(peers) > 8 ||
        transfer_has_peer(peers, node))) || !transfer_between(offset, 0, MAX_TICK) ||
        !transfer_between(ppm, -100000, 100000) || !transfer_between(holdover, 0, MAX_TICK)) return NULL;
    cJSON *state = cohort_obj();
    cJSON_AddStringToObject(state, "root", root);
    cJSON_AddBoolToObject(state, "source", strcmp(node, root) == 0);
    cohort_set(state, "peers", peers ? cohort_copy(peers) : cohort_arr());
    cohort_set(state, "samples", cohort_arr());
    cohort_set_int(state, "offset", offset);
    cohort_set_int(state, "ppm", ppm);
    cohort_set_int(state, "holdover", holdover);
    cohort_set_int(state, "sequence", 0);
    cohort_set_int(state, "relayed", 0);
    return state;
}

static int read_samples(const cJSON *state, sample *samples) {
    const cJSON *array = cohort_get(state, "samples");
    int count = cJSON_GetArraySize(array);
    for (int i = 0; i < count; ++i) {
        const cJSON *pair = cJSON_GetArrayItem(array, i);
        samples[i] = (sample){transfer_at(pair, 0, 0), transfer_at(pair, 1, 0)};
    }
    return count;
}

static bool fit(const sample *samples, int count, clock_fit *fit) {
    int64_t sum_x = 0, sum_y = 0, sum_xx = 0, sum_xy = 0;
    for (int i = 0; i < count; ++i) {
        int64_t x = samples[i].local - samples[0].local;
        int64_t y = samples[i].root - samples[0].root;
        sum_x += x;
        sum_y += y;
        sum_xx += x * x;
        sum_xy += x * y;
    }
    int64_t denominator = count * sum_xx - sum_x * sum_x;
    int64_t slope = count * sum_xy - sum_x * sum_y;
    if (denominator <= 0 || !transfer_between(10 * slope, 9 * denominator, 11 * denominator)) return false;
    *fit = (clock_fit){slope, denominator, sum_x, sum_y};
    return true;
}

static int64_t local_at(const cJSON *state, const cJSON *event) {
    const cJSON *raw = cohort_get(event, "local_tick");
    if (raw) return transfer_value(raw, -1);
    int64_t at = cohort_int(event, "at", -1);
    if (!transfer_between(at, 0, 2 * MAX_TICK)) return -1;
    return cohort_int(state, "offset", 0) + at * (1000000 + cohort_int(state, "ppm", 0)) / 1000000;
}

static bool estimate(const cJSON *state, int64_t local, int64_t *reference) {
    if (!transfer_between(local, 0, MAX_TICK)) return false;
    if (cohort_bool(state, "source")) {
        *reference = local;
        return true;
    }
    sample samples[SAMPLES];
    int count = read_samples(state, samples);
    clock_fit model;
    if (count < 2 || !transfer_between(local - samples[count - 1].local, 0, cohort_int(state, "holdover", 0)) ||
        !fit(samples, count, &model)) return false;
    int64_t numerator = model.sum_y * model.denominator +
        model.slope * (count * (local - samples[0].local) - model.sum_x);
    int64_t denominator = count * model.denominator;
    int64_t floor = numerator / denominator - (numerator < 0 && numerator % denominator != 0);
    *reference = samples[0].root + floor;
    return true;
}

static void receive(cJSON *state, const cJSON *event, int64_t local, cJSON *out) {
    const cJSON *frame = cohort_get(event, "frame");
    int64_t seq = cohort_int(frame, "sequence", 0);
    int64_t stamp = cohort_int(frame, "root_tick", -1);
    int64_t delay = cohort_int(event, "delay", 0);
    if (!transfer_has_peer(cohort_get(state, "peers"), cohort_string(event, "from")) ||
        !transfer_frame_is(frame, "sync") || strcmp(cohort_string(frame, "root"), cohort_string(state, "root")) != 0 ||
        !transfer_between(seq, cohort_int(state, "sequence", 0) + 1, MAX_SEQUENCE) ||
        !transfer_between(delay, 0, MAX_DELAY) || !transfer_between(stamp, 0, MAX_TICK - delay) ||
        !transfer_between(local, 0, MAX_TICK)) return;
    int64_t reference = stamp + delay;
    sample samples[SAMPLES + 1];
    int count = read_samples(state, samples);
    if (count && (local - samples[count - 1].local < MIN_SPACING || reference <= samples[count - 1].root)) return;
    samples[count++] = (sample){local, reference};
    int begin = count > SAMPLES ? 1 : 0;
    clock_fit model;
    if (count - begin > 1 && !fit(samples + begin, count - begin, &model)) return;
    cJSON *recent = cohort_arr();
    for (int i = begin; i < count; ++i) {
        cJSON *pair = cohort_arr();
        cohort_add(pair, cJSON_CreateNumber((double)samples[i].local));
        cohort_add(pair, cJSON_CreateNumber((double)samples[i].root));
        cohort_add(recent, pair);
    }
    cohort_set(state, "samples", recent);
    cohort_set_int(state, "sequence", seq);
    cJSON *result = cohort_action("sample");
    cohort_set_int(result, "sequence", seq);
    cohort_set_int(result, "local_tick", local);
    cohort_set_int(result, "root_tick", reference);
    cohort_add(out, result);
}

static cJSON *step(cJSON *state, const cJSON *event) {
    cJSON *out = cohort_arr();
    bool source = cohort_bool(state, "source");
    int64_t local = local_at(state, event);
    if (cohort_is(event, "receive") && !source) {
        receive(state, event, local, out);
        return out;
    }
    int64_t reference;
    bool available = estimate(state, local, &reference);
    if (cohort_is(event, "query")) {
        cJSON *report = cohort_action("clock");
        cohort_set_int(report, "local_tick", local);
        cohort_set(report, "root_tick", available ? cJSON_CreateNumber((double)reference) : cJSON_CreateNull());
        cohort_add(out, report);
    } else if (cohort_is(event, "beacon") && available && transfer_between(reference, 0, MAX_TICK)) {
        int64_t seq = cohort_int(state, "sequence", 0);
        if (source) {
            if (seq == MAX_SEQUENCE) return out;
            cohort_set_int(state, "sequence", ++seq);
        } else if (seq == cohort_int(state, "relayed", 0)) {
            return out;
        }
        cohort_set_int(state, "relayed", seq);
        cJSON *frame = transfer_frame("sync");
        cJSON_AddStringToObject(frame, "root", cohort_string(state, "root"));
        cohort_set_int(frame, "sequence", seq);
        cohort_set_int(frame, "root_tick", reference);
        transfer_send(out, NULL, frame);
    }
    return out;
}

static cJSON *observe(const cJSON *state) {
    cJSON *view = cohort_obj();
    cohort_set(view, "sequence", cohort_copy(cohort_get(state, "sequence")));
    cohort_set(view, "relayed", cohort_copy(cohort_get(state, "relayed")));
    cohort_set(view, "samples", cohort_copy(cohort_get(state, "samples")));
    return view;
}

const cohort_protocol cohort_ftsp_sync = {"ftsp-sync", init, step, observe};
