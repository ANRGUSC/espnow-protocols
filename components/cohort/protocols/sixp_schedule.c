#include "cohort.h"
#include <string.h>

enum { REQUEST = 0xD8, OFFER, CONFIRM, MAX_CELLS = 4 };

static bool allowed(int slot, int channel)
{
    return slot >= 0 && slot < 32 && channel >= 0 && channel < 16;
}

static bool read_frame(const cJSON *frame, int bytes[5])
{
    if (!cJSON_IsArray(frame) || cJSON_GetArraySize(frame) != 5) return false;
    for (int i = 0; i < 5; ++i) {
        const cJSON *field = cJSON_GetArrayItem(frame, i);
        if (!cJSON_IsNumber(field) || field->valueint != field->valuedouble
                || field->valueint < 0 || field->valueint > 255) return false;
        bytes[i] = field->valueint;
    }
    if (bytes[0] == REQUEST) return bytes[3] == 0 && bytes[4] == 0;
    return (bytes[0] == OFFER || bytes[0] == CONFIRM) && allowed(bytes[3], bytes[4]);
}

static cJSON *send(const cJSON *state, int kind, int slot, int channel)
{
    int bytes[] = {kind, (int)cohort_int(state, "generation", 0),
                   (int)cohort_int(state, "sequence", 0), slot, channel};
    cJSON *action = cohort_action("send");
    cohort_set(action, "to", cohort_copy(cohort_get(state, "peer")));
    cohort_set(action, "frame", cJSON_CreateIntArray(bytes, 5));
    return action;
}

static cJSON *timer(cJSON *state, int64_t now)
{
    int64_t deadline = now + cohort_int(state, "timeout", 10);
    cohort_set_int(state, "deadline", deadline);
    cJSON *event = cohort_action("timer");
    cohort_set(event, "generation", cohort_copy(cohort_get(state, "generation")));
    cohort_set(event, "sequence", cohort_copy(cohort_get(state, "sequence")));
    cJSON *action = cohort_action("timer");
    cohort_set(action, "event", event);
    cohort_set_int(action, "at", deadline);
    return action;
}

static void clear_pending(cJSON *state)
{
    cohort_set_int(state, "deadline", -1);
    cohort_set_int(state, "offer_slot", -1);
}

static void finish(cJSON *state)
{
    clear_pending(state);
    cohort_set_int(state, "sequence", cohort_int(state, "sequence", 0) + 1);
}

static bool available(const cJSON *cells, int slot)
{
    const cJSON *cell;
    if (cJSON_GetArraySize(cells) >= MAX_CELLS) return false;
    cJSON_ArrayForEach(cell, cells) if (cohort_int(cell, "slot", -1) == slot) return false;
    return true;
}

static void install(cJSON *state, cJSON *actions, int slot, int channel, const char *direction)
{
    cJSON *row = cohort_obj();
    cohort_set(row, "direction", cJSON_CreateString(direction));
    cohort_set_int(row, "slot", slot);
    cohort_set_int(row, "channel", channel);
    cohort_add(cJSON_GetObjectItemCaseSensitive(state, "cells"), row);
    cJSON *action = cohort_action("installed");
    cohort_set(action, "direction", cJSON_CreateString(direction));
    int coordinates[] = {slot, channel};
    cohort_set(action, "cell", cJSON_CreateIntArray(coordinates, 2));
    cohort_add(actions, action);
    finish(state);
}

static cJSON *init(const cJSON *config)
{
    int64_t generation = cohort_int(config, "generation", 0);
    int64_t interval = cohort_int(config, "timeout", 10);
    const cJSON *candidates = cohort_get(config, "candidates");
    if (generation < 0 || generation > 255 || interval < 1 || interval > 65535
            || cJSON_GetArraySize(candidates) > 32) return NULL;
    const cJSON *candidate;
    cJSON_ArrayForEach(candidate, candidates) {
        const cJSON *slot = cJSON_GetArrayItem(candidate, 0);
        const cJSON *channel = cJSON_GetArrayItem(candidate, 1);
        if (cJSON_GetArraySize(candidate) != 2 || !cJSON_IsNumber(slot) || !cJSON_IsNumber(channel)
                || slot->valueint != slot->valuedouble || channel->valueint != channel->valuedouble
                || !allowed(slot->valueint, channel->valueint)) return NULL;
    }
    cJSON *state = cohort_copy(config);
    cohort_set_int(state, "generation", generation);
    cohort_set_int(state, "timeout", interval);
    cohort_set_int(state, "sequence", 0);
    cohort_set(state, "cells", cohort_arr());
    clear_pending(state);
    return state;
}

static cJSON *step(cJSON *state, const cJSON *event)
{
    cJSON *actions = cohort_arr();
    const cJSON *cells = cohort_get(state, "cells");
    const char *direction = strcmp(cohort_string(state, "role"), "tx") == 0 ? "tx" : "rx";
    bool tx = direction[0] == 't';
    int64_t generation = cohort_int(state, "generation", 0);
    int64_t sequence = cohort_int(state, "sequence", 0);
    int64_t deadline = cohort_int(state, "deadline", -1);
    int64_t now = cohort_int(event, "at", 0);
    if (cohort_is(event, "slot")) {
        int64_t asn = cohort_int(event, "asn", -1);
        if (asn >= 0 && asn < INT64_C(1099511627776)) {
            const cJSON *cell;
            cJSON_ArrayForEach(cell, cells) {
                if (cohort_int(cell, "slot", -1) != asn % 32) continue;
                cJSON *action = cohort_action("cell-opportunity");
                cohort_set(action, "direction", cJSON_CreateString(direction));
                cohort_set_int(action, "slot", asn % 32);
                cohort_set_int(action, "channel", (asn + cohort_int(cell, "channel", 0)) % 16);
                cohort_add(actions, action);
            }
        }
    } else if (cohort_is(event, "maintenance")) {
        int64_t next = cohort_int(event, "generation", -1);
        if (next > generation && next <= 255) {
            cohort_set_int(state, "generation", next);
            cohort_set_int(state, "sequence", 0);
            cohort_set(state, "cells", cohort_arr());
            clear_pending(state);
        }
    } else if (cohort_is(event, "timer")) {
        if (deadline >= 0 && now >= deadline && cohort_int(event, "generation", -1) == generation
                && cohort_int(event, "sequence", -1) == sequence) {
            finish(state);
            cohort_add(actions, cohort_action("timeout"));
        }
    } else if (sequence < 255 && cohort_is(event, "add") && tx && deadline < 0
               && cJSON_GetArraySize(cells) < MAX_CELLS) {
        cohort_add(actions, send(state, REQUEST, 0, 0));
        cohort_add(actions, timer(state, now));
    } else if (sequence < 255 && cohort_is(event, "receive")
               && strcmp(cohort_string(event, "from"), cohort_string(state, "peer")) == 0) {
        int frame[5];
        if (!read_frame(cohort_get(event, "frame"), frame) || frame[1] != generation
                || frame[2] != sequence || (deadline >= 0 && now >= deadline)) return actions;
        int offer_slot = (int)cohort_int(state, "offer_slot", -1);
        int offer_channel = (int)cohort_int(state, "offer_channel", -1);
        if (!tx && frame[0] == REQUEST) {
            if (offer_slot >= 0) {
                cohort_add(actions, send(state, OFFER, offer_slot, offer_channel));
                return actions;
            }
            int best = 32 * 16;
            const cJSON *candidate;
            cJSON_ArrayForEach(candidate, cohort_get(state, "candidates")) {
                int slot = cJSON_GetArrayItem(candidate, 0)->valueint;
                int channel = cJSON_GetArrayItem(candidate, 1)->valueint;
                int order = 16 * slot + channel;
                if (order < best && available(cells, slot)) best = order;
            }
            if (best < 32 * 16) {
                cohort_set_int(state, "offer_slot", best / 16);
                cohort_set_int(state, "offer_channel", best % 16);
                cohort_add(actions, send(state, OFFER, best / 16, best % 16));
                cohort_add(actions, timer(state, now));
            }
        } else if (tx && frame[0] == OFFER && deadline >= 0 && available(cells, frame[3])) {
            cohort_add(actions, send(state, CONFIRM, frame[3], frame[4]));
            install(state, actions, frame[3], frame[4], direction);
        } else if (!tx && frame[0] == CONFIRM && frame[3] == offer_slot && frame[4] == offer_channel) {
            install(state, actions, frame[3], frame[4], direction);
        }
    }
    return actions;
}

static cJSON *observe(const cJSON *state)
{
    cJSON *view = cohort_obj();
    cohort_set(view, "generation", cohort_copy(cohort_get(state, "generation")));
    cohort_set(view, "sequence", cohort_copy(cohort_get(state, "sequence")));
    cohort_set(view, "pending", cJSON_CreateBool(cohort_int(state, "deadline", -1) >= 0));
    cohort_set(view, "cells", cohort_copy(cohort_get(state, "cells")));
    return view;
}

const cohort_protocol cohort_sixp_schedule = {"sixp-schedule", init, step, observe};
