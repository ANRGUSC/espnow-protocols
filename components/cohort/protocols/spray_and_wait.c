#include "cohort.h"

#include <stdint.h>
#include <string.h>

/* Spyropoulos, Psounis and Raghavendra (2005), definition 3.2.
 * Reservation deducts permissions before the send. ACK removes transport
 * metadata only; missing ACK never refunds. Each peer grant has one
 * identity in this fresh, single-message execution. */

static bool letter(const char *id)
{
    return id[0] >= 'A' && id[0] <= 'Z' && id[1] == '\0';
}

static bool word(int64_t value)
{
    return value >= 0 && value <= UINT16_MAX;
}

static cJSON *init(const cJSON *config)
{
    const char *own = cohort_string(config, "id");
    const char *source = cohort_string(config, "source");
    const char *dest = cohort_string(config, "destination");
    int64_t budget = cohort_int(config, "budget", 0);
    int64_t message = cohort_int(config, "message", -1);
    if (!letter(own) || !letter(source) || !letter(dest) || strcmp(source, dest) == 0 ||
        budget < 1 || budget > UINT8_MAX || !word(message)) return NULL;
    bool is_source = strcmp(own, source) == 0;
    int64_t payload = is_source ? cohort_int(config, "value", -1) : -1;
    if (is_source && !word(payload)) return NULL;

    cJSON *state = cohort_obj();
    cohort_set(state, "id", cJSON_CreateString(own));
    cohort_set(state, "source", cJSON_CreateString(source));
    cohort_set(state, "dest", cJSON_CreateString(dest));
    cohort_set_int(state, "budget", budget);
    cohort_set_int(state, "message", message);
    cohort_set_int(state, "payload", payload);
    cohort_set_int(state, "held", is_source ? budget : 0);
    cohort_set(state, "pending", cohort_obj());
    cohort_set(state, "spent", cohort_obj());
    cohort_set(state, "accepted", cohort_obj());
    cohort_set(state, "delivered", cJSON_CreateFalse());
    return state;
}

static void send(cJSON *actions, const char *peer, cJSON *frame)
{
    cJSON *action = cohort_action("send");
    cohort_set(action, "to", cJSON_CreateString(peer));
    cohort_set(action, "frame", frame);
    cohort_add(actions, action);
}

static void contact(cJSON *state, cJSON *actions, const cJSON *event)
{
    const char *peer = cohort_string(event, "peer");
    if (!letter(peer) || strcmp(peer, cohort_string(state, "id")) == 0) return;
    cJSON *pending = cJSON_GetObjectItemCaseSensitive(state, "pending");
    const cJSON *saved = cohort_get(pending, peer);
    if (saved) {
        send(actions, peer, cohort_copy(saved));
        return;
    }
    cJSON *spent = cJSON_GetObjectItemCaseSensitive(state, "spent");
    int64_t held = cohort_int(state, "held", 0);
    if (!held || cohort_get(spent, peer)) return;
    bool direct = strcmp(peer, cohort_string(state, "dest")) == 0;
    if (!direct && (strcmp(peer, cohort_string(state, "source")) == 0 ||
                    cohort_bool(event, "peer_has_copy") || held <= 1)) return;
    const char *kind = direct ? "deliver" : "grant";
    int64_t count = direct ? 1 : held / 2;
    cJSON *frame = cohort_obj();
    cohort_set(frame, "type", cJSON_CreateString(kind));
    cohort_set_int(frame, "message", cohort_int(state, "message", 0));
    cohort_set_int(frame, "count", count);
    cohort_set_int(frame, "value", cohort_int(state, "payload", -1));
    cJSON *credit = cJSON_GetObjectItemCaseSensitive(state, "held");
    cohort_set(pending, peer, cohort_copy(frame));
    cohort_set(spent, peer, cJSON_CreateTrue());
    if (!cohort_get(pending, peer) || !cohort_get(spent, peer)) {
        cJSON_DeleteItemFromObjectCaseSensitive(pending, peer);
        cJSON_DeleteItemFromObjectCaseSensitive(spent, peer);
        cJSON_Delete(frame);
        return;
    }
    cJSON_SetNumberValue(credit, (double)(held - count));
    send(actions, peer, frame);
}

static void ack(cJSON *actions, const char *peer, int64_t message, const char *kind)
{
    cJSON *frame = cohort_obj();
    cohort_set(frame, "type", cJSON_CreateString("ack"));
    cohort_set_int(frame, "message", message);
    cohort_set(frame, "transfer", cJSON_CreateString(kind));
    send(actions, peer, frame);
}

static void receive(cJSON *state, cJSON *actions, const cJSON *event)
{
    const char *peer = cohort_string(event, "from");
    const char *own = cohort_string(state, "id");
    const char *dest = cohort_string(state, "dest");
    const cJSON *frame = cohort_get(event, "frame");
    int64_t message = cohort_int(state, "message", -1);
    if (!letter(peer) || strcmp(peer, own) == 0 || !cJSON_IsObject(frame) ||
        cohort_int(frame, "message", -1) != message) return;

    const char *kind = cohort_string(frame, "type");
    if (strcmp(kind, "ack") == 0) {
        cJSON *pending = cJSON_GetObjectItemCaseSensitive(state, "pending");
        const cJSON *grant = cohort_get(pending, peer);
        if (grant && cJSON_GetArraySize(frame) == 3 &&
            strcmp(cohort_string(frame, "transfer"), cohort_string(grant, "type")) == 0)
            cJSON_DeleteItemFromObjectCaseSensitive(pending, peer);
        return;
    }

    bool direct = strcmp(kind, "deliver") == 0;
    int64_t count = cohort_int(frame, "count", -1);
    int64_t value = cohort_int(frame, "value", -1);
    if ((!direct && strcmp(kind, "grant") != 0) || cJSON_GetArraySize(frame) != 4 ||
        !word(value) || strcmp(peer, dest) == 0 || direct != (strcmp(own, dest) == 0) ||
        (direct ? count != 1 : count < 1 || count > cohort_int(state, "budget", 0) / 2)) return;

    cJSON *accepted = cJSON_GetObjectItemCaseSensitive(state, "accepted");
    const cJSON *saved = cohort_get(accepted, peer);
    if (saved) {
        if (cJSON_Compare(saved, frame, 1)) ack(actions, peer, message, kind);
        return;
    }
    if (!direct && (strcmp(own, cohort_string(state, "source")) == 0 ||
                    cJSON_GetArraySize(accepted) > 0)) return;
    int64_t current = cohort_int(state, "payload", -1);
    if (current >= 0 && current != value) return;

    cohort_set(accepted, peer, cohort_copy(frame));
    if (!cohort_get(accepted, peer)) return;
    cJSON *payload = cJSON_GetObjectItemCaseSensitive(state, "payload");
    cJSON_SetNumberValue(payload, (double)value);
    if (!direct) {
        cJSON *credit = cJSON_GetObjectItemCaseSensitive(state, "held");
        cJSON_SetNumberValue(credit, (double)(cohort_int(state, "held", 0) + count));
    } else if (!cohort_bool(state, "delivered")) {
        cJSON *delivered = cJSON_GetObjectItemCaseSensitive(state, "delivered");
        cJSON_SetBoolValue(delivered, 1);
        cJSON *result = cohort_action("delivered");
        cohort_set_int(result, "value", value);
        cohort_add(actions, result);
    }
    ack(actions, peer, message, kind);
}

static cJSON *step(cJSON *state, const cJSON *event)
{
    cJSON *actions = cohort_arr();
    if (cohort_is(event, "contact"))
        contact(state, actions, event);
    else if (cohort_is(event, "receive"))
        receive(state, actions, event);
    return actions;
}

static cJSON *counts(const cJSON *records)
{
    cJSON *result = cohort_obj();
    cJSON *record = NULL;
    cJSON_ArrayForEach(record, records)
        cohort_set_int(result, record->string, cohort_int(record, "count", 0));
    return result;
}

static cJSON *observe(const cJSON *state)
{
    cJSON *result = cohort_obj();
    cohort_set_int(result, "held", cohort_int(state, "held", 0));
    cohort_set(result, "delivered", cohort_copy(cohort_get(state, "delivered")));
    cohort_set(result, "pending", counts(cohort_get(state, "pending")));
    cohort_set(result, "accepted", counts(cohort_get(state, "accepted")));
    return result;
}

const cohort_protocol cohort_spray_and_wait = {"spray-and-wait", init, step, observe};
