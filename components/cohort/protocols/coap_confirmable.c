#include "cohort.h"

#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

/* RFC 7252 sections 4.2, 4.4-4.5 and 4.8.2. This profile uses the
 * normalized CON/ACK envelopes and one volatile outbound exchange.
 * Separate bounded tables protect receive duplicates and local ID reuse. */

static bool peer_id(const char *name, const char *self)
{
    return name[0] >= 'A' && name[0] <= 'Z' && name[1] == '\0' && strcmp(name, self) != 0;
}

static cJSON *init(const cJSON *config)
{
    int64_t lifetime = cohort_int(config, "lifetime_ms", 247000);
    int64_t base = cohort_int(config, "initial_timeout_ms", 2000);
    int64_t retries = cohort_int(config, "max_retries", 4);
    int64_t capacity = cohort_int(config, "capacity", 8);
    if (base <= 0 || base > 60000 || retries < 0 || retries > 4 ||
        ((INT64_C(1) << (retries + 1)) - 1) * base >= lifetime ||
        lifetime > UINT32_MAX || capacity <= 0 || capacity > 32) return NULL;

    cJSON *state = cohort_obj();
    cohort_set(state, "id", cohort_copy(cohort_get(config, "id")));
    cohort_set_int(state, "lifetime", lifetime);
    cohort_set_int(state, "base", base);
    cohort_set_int(state, "retries", retries);
    cohort_set_int(state, "capacity", capacity);
    cohort_set_int(state, "token", 0);
    cohort_set_int(state, "effects", 0);
    cohort_set_int(state, "completed", 0);
    cohort_set_int(state, "failed", 0);
    cohort_set(state, "out", cJSON_CreateNull());
    cohort_set(state, "recent", cohort_obj());
    cohort_set(state, "received", cohort_obj());
    return state;
}

static void count(cJSON *state, const char *name)
{
    int64_t value = cohort_int(state, name, 0);
    if (value < INT64_MAX) cohort_set_int(state, name, value + 1);
}

static cJSON *send(const char *peer, const char *type, int64_t mid, int64_t value)
{
    cJSON *packet = cohort_obj();
    cohort_set(packet, "type", cJSON_CreateString(type));
    cohort_set_int(packet, "mid", mid);
    if (value >= 0) cohort_set_int(packet, "value", value);
    cJSON *action = cohort_action("send");
    cohort_set(action, "to", cJSON_CreateString(peer));
    cohort_set(action, "frame", packet);
    return action;
}

static void finish(cJSON *state, cJSON *actions, const cJSON *out, const char *reason)
{
    cJSON *action = cohort_action(reason);
    cohort_set_int(action, "mid", cohort_int(out, "mid", -1));
    if (strcmp(reason, "completed") == 0)
        cohort_set_int(action, "attempts", cohort_int(out, "attempts", 0));
    count(state, reason);
    cohort_set(state, "out", cJSON_CreateNull());
    cohort_add(actions, action);
}

static void send_con(cJSON *state, cJSON *actions, cJSON *out, int64_t now)
{
    int64_t token = cohort_int(state, "token", 0);
    if (token == UINT32_MAX) {
        finish(state, actions, out, "failed");
        return;
    }
    int64_t previous = cohort_int(out, "attempts", 0);
    int64_t delay = cohort_int(state, "base", 0) << previous;
    int64_t expires = cohort_int(out, "expires", 0);
    int64_t due = now + (delay < expires - now ? delay : expires - now);
    cohort_set_int(out, "attempts", previous + 1);
    cohort_set_int(out, "deadline", due);
    cohort_set_int(state, "token", ++token);
    cohort_add(actions, send(cohort_string(out, "peer"), "con", cohort_int(out, "mid", 0),
                             cohort_int(out, "value", 0)));

    cJSON *timer = cohort_action("timer");
    cJSON *wake = cohort_action("timer");
    cohort_set_int(timer, "at", due);
    cohort_set_int(wake, "token", token);
    cohort_set(timer, "event", wake);
    cohort_add(actions, timer);
}

static void prune(cJSON *table, int64_t now)
{
    for (cJSON *entry = table ? table->child : NULL; entry;) {
        cJSON *next = entry->next;
        if (cohort_int(table, entry->string, 0) <= now)
            cJSON_DeleteItemFromObjectCaseSensitive(table, entry->string);
        entry = next;
    }
}

static void receive(cJSON *state, cJSON *actions, const cJSON *event, cJSON *out, int64_t now)
{
    const char *peer = cohort_string(event, "from");
    const cJSON *frame = cohort_get(event, "frame");
    int64_t mid = cohort_int(frame, "mid", -1);
    if (!peer_id(peer, cohort_string(state, "id")) || !cJSON_IsObject(frame) ||
        mid < 0 || mid > UINT16_MAX) return;

    const char *type = cohort_string(frame, "type");
    if (strcmp(type, "ack") == 0 && cJSON_GetArraySize(frame) == 2) {
        if (cJSON_IsObject(out) && cohort_int(out, "mid", -1) == mid &&
            strcmp(cohort_string(out, "peer"), peer) == 0)
            finish(state, actions, out, "completed");
        return;
    }
    int64_t value = cohort_int(frame, "value", -1);
    if (strcmp(type, "con") != 0 || cJSON_GetArraySize(frame) != 3 ||
        value < 0 || value > UINT16_MAX) return;

    cJSON *table = cJSON_GetObjectItemCaseSensitive(state, "received");
    char key[8];
    snprintf(key, sizeof key, "%c%u", peer[0], (unsigned)mid);
    if (!cohort_get(table, key)) {
        if (cJSON_GetArraySize(table) >= cohort_int(state, "capacity", 0)) return;
        cohort_set_int(table, key, now + cohort_int(state, "lifetime", 0));
        if (!cohort_get(table, key)) return;
        count(state, "effects");
        cJSON *effect = cohort_action("effect");
        cohort_set(effect, "from", cJSON_CreateString(peer));
        cohort_set_int(effect, "mid", mid);
        cohort_set_int(effect, "value", value);
        cohort_add(actions, effect);
    }
    cohort_add(actions, send(peer, "ack", mid, -1));
}

static void request(cJSON *state, cJSON *actions, const cJSON *event, const cJSON *out, int64_t now)
{
    const char *peer = cohort_string(event, "peer");
    int64_t mid = cohort_int(event, "mid", -1);
    int64_t value = cohort_int(event, "value", -1);
    if (!peer_id(peer, cohort_string(state, "id")) || mid < 0 || mid > UINT16_MAX ||
        value < 0 || value > UINT16_MAX) return;
    cJSON *table = cJSON_GetObjectItemCaseSensitive(state, "recent");
    char key[8];
    snprintf(key, sizeof key, "%c%u", peer[0], (unsigned)mid);
    if (cJSON_IsObject(out) || cohort_get(table, key) ||
        cJSON_GetArraySize(table) >= cohort_int(state, "capacity", 0)) {
        cJSON *busy = cohort_action("busy");
        cohort_set_int(busy, "mid", mid);
        cohort_add(actions, busy);
        return;
    }
    int64_t expires = now + cohort_int(state, "lifetime", 0);
    cJSON *exchange = cohort_obj();
    cohort_set(exchange, "peer", cJSON_CreateString(peer));
    cohort_set_int(exchange, "mid", mid);
    cohort_set_int(exchange, "value", value);
    cohort_set_int(exchange, "expires", expires);
    cohort_set_int(exchange, "attempts", 0);
    cohort_set(state, "out", exchange);
    cohort_set_int(table, key, expires);
    send_con(state, actions, exchange, now);
}

static cJSON *step(cJSON *state, const cJSON *event)
{
    cJSON *actions = cohort_arr();
    int64_t now = cohort_int(event, "at", 0);
    if (now < 0 || now > INT64_C(9007199254740991) - UINT32_MAX) return actions;
    prune(cJSON_GetObjectItemCaseSensitive(state, "recent"), now);
    prune(cJSON_GetObjectItemCaseSensitive(state, "received"), now);
    cJSON *out = cJSON_GetObjectItemCaseSensitive(state, "out");
    if (cJSON_IsObject(out) && now >= cohort_int(out, "expires", 0)) {
        finish(state, actions, out, "failed");
        out = NULL;
    }
    if (cohort_is(event, "request")) {
        request(state, actions, event, out, now);
    } else if (cohort_is(event, "receive")) {
        receive(state, actions, event, out, now);
    } else if (cohort_is(event, "timer") && cJSON_IsObject(out) &&
               cohort_int(event, "token", -1) == cohort_int(state, "token", 0) &&
               now >= cohort_int(out, "deadline", INT64_MAX)) {
        if (cohort_int(out, "attempts", 0) <= cohort_int(state, "retries", 0))
            send_con(state, actions, out, now);
        else
            finish(state, actions, out, "failed");
    }
    return actions;
}

static cJSON *observe(const cJSON *state)
{
    cJSON *output = cohort_obj();
    const cJSON *out = cohort_get(state, "out");
    cohort_set(output, "pending", cJSON_IsObject(out) ? cohort_copy(cohort_get(out, "mid"))
                                                     : cJSON_CreateNull());
    cohort_set_int(output, "effects", cohort_int(state, "effects", 0));
    cohort_set_int(output, "completed", cohort_int(state, "completed", 0));
    cohort_set_int(output, "failed", cohort_int(state, "failed", 0));
    cohort_set_int(output, "cached", cJSON_GetArraySize(cohort_get(state, "received")));
    return output;
}

const cohort_protocol cohort_coap_confirmable = {"coap-confirmable", init, step, observe};
