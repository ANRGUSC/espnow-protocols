#include "cohort.h"
#include <string.h>

#define ORW_TAG 0xD2
#define ORW_SEEN_CAPACITY 32

static bool valid_id(const char *id)
{
    return id[0] >= 'A' && id[0] <= 'Z' && id[1] == '\0';
}

static bool identity(const cJSON *item, char origin, int sequence)
{
    const char *id = cJSON_GetStringValue(cJSON_GetArrayItem(item, 0));
    const cJSON *number = cJSON_GetArrayItem(item, 1);
    return id && id[0] == origin && cJSON_IsNumber(number) && number->valuedouble == sequence;
}

static cJSON *packet_id(char origin, int sequence)
{
    cJSON *id = cohort_arr();
    char text[] = {origin, 0};
    cohort_add(id, cJSON_CreateString(text));
    cohort_add(id, cJSON_CreateNumber(sequence));
    return id;
}

static void increment(cJSON *state, const char *key)
{
    cohort_set_int(state, key, cohort_int(state, key, 0) + 1);
}

static cJSON *packet_action(const char *kind, char origin, int sequence)
{
    cJSON *result = cohort_action(kind);
    char text[] = {origin, 0};
    cohort_set(result, "origin", cJSON_CreateString(text));
    cohort_set_int(result, "seq", sequence);
    return result;
}

static cJSON *broadcast(char origin, int sequence, int rank)
{
    int bytes[] = {ORW_TAG, origin, sequence & 255, sequence >> 8, rank & 255, rank >> 8};
    cJSON *result = cohort_action("broadcast");
    cohort_set(result, "frame", cJSON_CreateIntArray(bytes, 6));
    return result;
}

static bool read_frame(const cJSON *frame, int packet[6])
{
    if (!cJSON_IsArray(frame) || cJSON_GetArraySize(frame) != 6) return false;
    for (int i = 0; i < 6; ++i) {
        const cJSON *value = cJSON_GetArrayItem(frame, i);
        if (!cJSON_IsNumber(value) || value->valuedouble != value->valueint
                || value->valueint < 0 || value->valueint > 255) return false;
        packet[i] = value->valueint;
    }
    return packet[0] == ORW_TAG && packet[1] >= 'A' && packet[1] <= 'Z';
}

static bool seen_packet(const cJSON *seen, char origin, int sequence)
{
    const cJSON *item;
    cJSON_ArrayForEach(item, seen) if (identity(item, origin, sequence)) return true;
    return false;
}

static cJSON *init(const cJSON *config)
{
    const char *node = cohort_string(config, "id");
    int64_t rank = cohort_int(config, "rank", -1);
    int64_t delay = cohort_int(config, "delay", 1);
    if (!valid_id(node) || rank < 0 || rank > UINT16_MAX || delay < 1 || delay > UINT16_MAX)
        return NULL;
    cJSON *state = cohort_copy(config);
    cohort_set_int(state, "delay", delay);
    cohort_set(state, "seen", cohort_arr());
    cohort_set(state, "pending", cJSON_CreateNull());
    cohort_set_int(state, "sent", 0);
    cohort_set_int(state, "delivered", 0);
    cohort_set_int(state, "suppressed", 0);
    return state;
}

static void admission(cJSON *state, const cJSON *event, cJSON *actions, int rank)
{
    int packet[6];
    if (!read_frame(cohort_get(event, "frame"), packet)) return;
    char origin = (char)packet[1];
    int seq = packet[2] + 256 * packet[3];
    int previous_rank = packet[4] + 256 * packet[5];
    cJSON *seen = cJSON_GetObjectItemCaseSensitive(state, "seen");
    const cJSON *pending = cohort_get(state, "pending");
    if (identity(pending, origin, seq) && previous_rank > 0 && previous_rank < rank) {
        cohort_set(state, "pending", cJSON_CreateNull());
        increment(state, "suppressed");
        cohort_add(actions, packet_action("suppressed", origin, seq));
        return;
    }
    if (previous_rank <= rank || seen_packet(seen, origin, seq)
            || cJSON_GetArraySize(seen) >= ORW_SEEN_CAPACITY) return;
    if (rank == 0) {
        cohort_add(seen, packet_id(origin, seq));
        increment(state, "delivered");
        cohort_add(actions, packet_action("delivered", origin, seq));
    } else if (cJSON_IsNull(pending)) {
        int64_t due = cohort_int(event, "at", 0) + cohort_int(state, "delay", 1);
        cJSON *reservation = packet_id(origin, seq);
        cohort_add(reservation, cJSON_CreateNumber((double)due));
        cohort_set(state, "pending", reservation);
        cohort_add(seen, packet_id(origin, seq));
        cJSON *callback = packet_action("timer", origin, seq);
        cohort_set_int(callback, "due", due);
        cJSON *action = cohort_action("timer");
        cohort_set_int(action, "at", due);
        cohort_set(action, "event", callback);
        cohort_add(actions, action);
    }
}

static cJSON *step(cJSON *state, const cJSON *event)
{
    cJSON *actions = cohort_arr();
    bool awake = cohort_bool(state, "awake");
    int rank = (int)cohort_int(state, "rank", 0);
    if (cohort_is(event, "wake")) {
        cohort_set(state, "awake", cJSON_CreateBool(cohort_bool(event, "awake")));
    } else if (cohort_is(event, "originate") && awake && rank != 0) {
        int64_t seq = cohort_int(event, "seq", -1);
        char origin = cohort_string(state, "id")[0];
        cJSON *seen = cJSON_GetObjectItemCaseSensitive(state, "seen");
        if (seq >= 0 && seq <= UINT16_MAX && cJSON_GetArraySize(seen) < ORW_SEEN_CAPACITY
                && !seen_packet(seen, origin, (int)seq)) {
            cohort_add(seen, packet_id(origin, (int)seq));
            increment(state, "sent");
            cohort_add(actions, broadcast(origin, (int)seq, rank));
        }
    } else if (cohort_is(event, "timer")) {
        const cJSON *pending = cohort_get(state, "pending");
        const cJSON *when = cJSON_GetArrayItem(pending, 2);
        const char *origin = cohort_string(event, "origin");
        int64_t seq = cohort_int(event, "seq", -1), due = cohort_int(event, "due", -1);
        if (valid_id(origin) && seq >= 0 && seq <= UINT16_MAX && cJSON_IsNumber(when)
                && when->valuedouble == (double)due && due <= cohort_int(event, "at", -1)
                && identity(pending, origin[0], (int)seq)) {
            cohort_set(state, "pending", cJSON_CreateNull());
            if (awake) {
                increment(state, "sent");
                cohort_add(actions, broadcast(origin[0], (int)seq, rank));
            }
        }
    } else if (cohort_is(event, "receive") && awake) {
        admission(state, event, actions, rank);
    }
    return actions;
}

static cJSON *observe(const cJSON *state)
{
    cJSON *report = cohort_obj();
    const char *keys[] = {"sent", "delivered", "suppressed", "pending"};
    for (unsigned i = 0; i < sizeof(keys) / sizeof(*keys); ++i)
        cohort_set(report, keys[i], cohort_copy(cohort_get(state, keys[i])));
    return report;
}

const cohort_protocol cohort_orw_forwarding = {"orw-forwarding", init, step, observe};
