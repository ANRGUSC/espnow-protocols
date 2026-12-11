#include "cohort.h"

#include <limits.h>
#include <stdint.h>
#include <string.h>

/* Shapiro et al., RR-7506, section 3.1.2. Fixed canonical roster, u32
 * components, u16 group and a signed-64-safe sum. Authentication and
 * restoration of durable replica identity are obligations of the runtime. */

static bool letter(const char *name)
{
    return name[0] >= 'A' && name[0] <= 'Z' && name[1] == '\0';
}

static int64_t number(const cJSON *value)
{
    double n = cJSON_IsNumber(value) ? value->valuedouble : -1;
    if (!(n >= 0 && n <= UINT32_MAX)) return -1;
    int64_t word = (int64_t)n;
    return (double)word == n ? word : -1;
}

static int index_of(const char *roster, const char *id)
{
    if (!letter(id)) return -1;
    const char *match = strchr(roster, id[0]);
    return match ? (int)(match - roster) : -1;
}

static cJSON *init(const cJSON *config)
{
    const cJSON *replicas = cohort_get(config, "replicas");
    const cJSON *initial = cohort_get(config, "initial");
    int count = cJSON_GetArraySize(replicas);
    int64_t group = cohort_int(config, "group", 0);
    int64_t period = cohort_int(config, "period_ms", 1000);
    if (!cJSON_IsArray(replicas) || count < 1 || count > 26 || group < 0 || group > UINT16_MAX ||
        period < 1 || period > UINT32_MAX ||
        (initial && (!cJSON_IsArray(initial) || cJSON_GetArraySize(initial) != count))) return NULL;

    char roster[27] = {0};
    int64_t words[26];
    for (int i = 0; i < count; ++i) {
        const char *name = cJSON_GetStringValue(cJSON_GetArrayItem(replicas, i));
        if (!name || !letter(name) || (i && name[0] <= roster[i - 1])) return NULL;
        roster[i] = name[0];
        words[i] = initial ? number(cJSON_GetArrayItem(initial, i)) : 0;
        if (words[i] < 0) return NULL;
    }
    int index = index_of(roster, cohort_string(config, "id"));
    if (index < 0) return NULL;
    cJSON *state = cohort_obj();
    cJSON *vector = cohort_arr();
    for (int i = 0; i < count; ++i) cohort_add(vector, cJSON_CreateNumber((double)words[i]));
    cohort_set(state, "components", vector);
    cohort_set(state, "replicas", cJSON_CreateString(roster));
    cohort_set_int(state, "index", index);
    cohort_set_int(state, "group", group);
    cohort_set_int(state, "period", period);
    cohort_set_int(state, "token", 0);
    cohort_set_int(state, "due", -1);
    return state;
}

static cJSON *timer_action(cJSON *state, int64_t now)
{
    int64_t token = cohort_int(state, "token", 0);
    int64_t period = cohort_int(state, "period", 0);
    if (token == UINT32_MAX || now < 0 || now > INT64_C(9007199254740991) - period) {
        cohort_set_int(state, "due", -1);
        return cohort_action("generation_exhausted");
    }
    int64_t at = now + period;
    cohort_set_int(state, "token", ++token);
    cohort_set_int(state, "due", at);
    cJSON *action = cohort_action("timer");
    cJSON *event = cohort_action("timer");
    cohort_set_int(event, "token", token);
    cohort_set_int(action, "at", at);
    cohort_set(action, "event", event);
    return action;
}

static void merge(cJSON *state, const cJSON *event)
{
    int own = (int)cohort_int(state, "index", 0);
    int sender = index_of(cohort_string(state, "replicas"), cohort_string(event, "from"));
    const cJSON *frame = cohort_get(event, "frame");
    const cJSON *offered = cohort_get(frame, "components");
    cJSON *vector = cJSON_GetObjectItemCaseSensitive(state, "components");
    int count = cJSON_GetArraySize(vector);
    if (sender < 0 || sender == own || !cJSON_IsObject(frame) || cJSON_GetArraySize(frame) != 3 ||
        strcmp(cohort_string(frame, "type"), "summary") != 0 ||
        cohort_int(frame, "group", -1) != cohort_int(state, "group", 0) ||
        !cJSON_IsArray(offered) || cJSON_GetArraySize(offered) != count) return;

    int64_t values[26];
    for (int i = 0; i < count; ++i) {
        values[i] = number(cJSON_GetArrayItem(offered, i));
        if (values[i] < 0) return;
    }
    if (values[own] > number(cJSON_GetArrayItem(vector, own))) return;
    cJSON *item = NULL;
    int index = 0;
    cJSON_ArrayForEach(item, vector) {
        if (values[index] > number(item)) cJSON_SetNumberValue(item, (double)values[index]);
        ++index;
    }
}

static cJSON *step(cJSON *state, const cJSON *event)
{
    cJSON *actions = cohort_arr();
    int64_t now = cohort_int(event, "at", 0);
    int64_t token = cohort_int(state, "token", 0);
    int64_t due = cohort_int(state, "due", -1);
    if (cohort_is(event, "start") && token == 0) {
        cohort_add(actions, timer_action(state, now));
    } else if (cohort_is(event, "increment")) {
        const cJSON *arg = cohort_get(event, "amount");
        int64_t amount = arg ? number(arg) : 1;
        int index = (int)cohort_int(state, "index", 0);
        cJSON *component = cJSON_GetArrayItem(cohort_get(state, "components"), index);
        int64_t value = number(component);
        if (amount < 1) return actions;
        if (amount > (int64_t)UINT32_MAX - value) {
            cohort_add(actions, cohort_action("overflow"));
        } else {
            cJSON_SetNumberValue(component, (double)(value + amount));
        }
    } else if (cohort_is(event, "receive")) {
        merge(state, event);
    } else if (cohort_is(event, "timer") && due >= 0 && now >= due &&
               cohort_int(event, "token", -1) == token) {
        cJSON *output = cohort_action("broadcast");
        cJSON *frame = cohort_obj();
        cohort_set(frame, "type", cJSON_CreateString("summary"));
        cohort_set_int(frame, "group", cohort_int(state, "group", 0));
        cohort_set(frame, "components", cohort_copy(cohort_get(state, "components")));
        cohort_set(output, "frame", frame);
        cohort_add(actions, output);
        cohort_add(actions, timer_action(state, now));
    }
    return actions;
}

static cJSON *observe(const cJSON *state)
{
    cJSON *result = cohort_obj();
    const cJSON *vector = cohort_get(state, "components");
    int64_t total = 0;
    cJSON *item = NULL;
    cJSON_ArrayForEach(item, vector) total += number(item);
    cohort_set(result, "components", cohort_copy(vector));
    cohort_set_int(result, "value", total);
    return result;
}

const cohort_protocol cohort_g_counter = {"g-counter", init, step, observe};

/* The board envelope is fixed-width so 26 maximum components fit the radio.
 * Host conformance still uses the normalized JSON projection above. */
#define G_COUNTER_WIRE_TAG UINT8_C(0xfd)
#define G_COUNTER_WIRE_HEADER 4u
#define G_COUNTER_WIRE_MAX_REPLICAS 26u

size_t cohort_g_counter_pack(const cJSON *frame, uint8_t *buffer, size_t capacity)
{
    if (!buffer || !cJSON_IsObject(frame) || cJSON_GetArraySize(frame) != 3 ||
        strcmp(cohort_string(frame, "type"), "summary") != 0) return 0;
    int64_t group = cohort_int(frame, "group", -1);
    const cJSON *vector = cohort_get(frame, "components");
    int count = cJSON_GetArraySize(vector);
    if (group < 0 || group > UINT16_MAX || !cJSON_IsArray(vector) ||
        count < 1 || count > (int)G_COUNTER_WIRE_MAX_REPLICAS) return 0;
    size_t length = G_COUNTER_WIRE_HEADER + (size_t)count * 4u;
    if (capacity < length) return 0;
    uint32_t checked[G_COUNTER_WIRE_MAX_REPLICAS];
    for (int i = 0; i < count; ++i) {
        int64_t value = number(cJSON_GetArrayItem(vector, i));
        if (value < 0) return 0;
        checked[i] = (uint32_t)value;
    }
    buffer[0] = G_COUNTER_WIRE_TAG;
    buffer[1] = (uint8_t)group;
    buffer[2] = (uint8_t)((uint32_t)group >> 8);
    buffer[3] = (uint8_t)count;
    for (int i = 0; i < count; ++i) {
        size_t at = G_COUNTER_WIRE_HEADER + (size_t)i * 4u;
        uint32_t value = checked[i];
        for (unsigned byte = 0; byte < 4; ++byte)
            buffer[at + byte] = (uint8_t)(value >> (byte * 8u));
    }
    return length;
}

cJSON *cohort_g_counter_unpack(const uint8_t *buffer, size_t length)
{
    if (!buffer || length < G_COUNTER_WIRE_HEADER || buffer[0] != G_COUNTER_WIRE_TAG)
        return NULL;
    unsigned count = buffer[3];
    if (count < 1 || count > G_COUNTER_WIRE_MAX_REPLICAS ||
        length != G_COUNTER_WIRE_HEADER + (size_t)count * 4u) return NULL;

    cJSON *frame = cohort_obj();
    cJSON *vector = cohort_arr();
    for (unsigned i = 0; i < count; ++i) {
        size_t at = G_COUNTER_WIRE_HEADER + (size_t)i * 4u;
        uint32_t value = 0;
        for (unsigned byte = 0; byte < 4; ++byte)
            value |= (uint32_t)buffer[at + byte] << (byte * 8u);
        cohort_add(vector, cJSON_CreateNumber((double)value));
    }
    uint16_t group = (uint16_t)((unsigned)buffer[1] | (unsigned)buffer[2] << 8);
    cohort_set(frame, "type", cJSON_CreateString("summary"));
    cohort_set_int(frame, "group", group);
    cohort_set(frame, "components", vector);
    if (cJSON_GetArraySize(cohort_get(frame, "components")) != (int)count ||
        !cohort_get(frame, "type") || !cohort_get(frame, "group")) {
        cJSON_Delete(frame);
        return NULL;
    }
    return frame;
}
