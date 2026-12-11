#include "cohort.h"

#include <limits.h>
#include <stdint.h>
#include <string.h>

/* Madden et al., OSDI 2002, section 4.1. The controller opens a fixed
 * collection tree at each monotone epoch. Complete reports carry a signed
 * partial sum and exact subtree size; a missed child yields no root result. */

static bool letter(const char *name)
{
    return name && name[0] >= 'A' && name[0] <= 'Z' && name[1] == '\0';
}

static cJSON *init(const cJSON *config)
{
    const char *own = cohort_string(config, "id");
    const char *parent = cohort_string(config, "parent");
    const cJSON *children = cohort_get(config, "children");
    if (!letter(own) || (*parent && (!letter(parent) || strcmp(own, parent) == 0)) ||
        (children && !cJSON_IsObject(children))) return NULL;
    int64_t subtree = 1;
    cJSON *child = NULL;
    cJSON_ArrayForEach(child, children) {
        const char *name = child->string;
        int64_t count = cohort_int(children, name, -1);
        if (!letter(name) || strcmp(own, name) == 0 || strcmp(parent, name) == 0 ||
            count < 1 || count > 25) return NULL;
        subtree += count;
        if (subtree > 26) return NULL;
    }
    cJSON *state = cohort_obj();
    cohort_set(state, "parent", cJSON_CreateString(parent));
    cohort_set(state, "children", children ? cohort_copy(children) : cohort_obj());
    cohort_set_int(state, "epoch", -1);
    cohort_set_int(state, "sample", 0);
    cohort_set(state, "status", cJSON_CreateString("idle"));
    cohort_set(state, "partial", cohort_obj());
    cohort_set(state, "result", cJSON_CreateNull());
    return state;
}

static cJSON *missing(const cJSON *state)
{
    const cJSON *children = cohort_get(state, "children");
    const cJSON *partial = cohort_get(state, "partial");
    cJSON *names = cohort_arr();
    char name[2] = "A";
    for (; name[0] <= 'Z'; ++name[0])
        if (cohort_get(children, name) && !cohort_get(partial, name))
            cohort_add(names, cJSON_CreateString(name));
    return names;
}

static void expire(cJSON *state, cJSON *actions)
{
    cJSON *output = cohort_action("incomplete");
    cohort_set_int(output, "epoch", cohort_int(state, "epoch", -1));
    cohort_set(output, "missing", missing(state));
    cohort_add(actions, output);
    cohort_set(state, "status", cJSON_CreateString("incomplete"));
}

static void finish(cJSON *state, cJSON *actions)
{
    const cJSON *partial = cohort_get(state, "partial");
    if (cJSON_GetArraySize(partial) != cJSON_GetArraySize(cohort_get(state, "children"))) return;
    int64_t total = cohort_int(state, "sample", 0);
    int64_t count = 1;
    cJSON *child = NULL;
    cJSON_ArrayForEach(child, partial) {
        total += cohort_int(child, "sum", 0);
        count += cohort_int(child, "count", 0);
    }
    cJSON *result = cohort_obj();
    cohort_set_int(result, "sum", total);
    cohort_set_int(result, "count", count);
    cohort_set(state, "result", result);
    cohort_set(state, "status", cJSON_CreateString("complete"));
    const char *parent = cohort_string(state, "parent");
    cJSON *output = cohort_action(*parent ? "send" : "result");
    cJSON *payload = *parent ? cohort_obj() : output;
    cohort_set_int(payload, "epoch", cohort_int(state, "epoch", 0));
    cohort_set_int(payload, "sum", total);
    cohort_set_int(payload, "count", count);
    if (*parent) {
        cohort_set(payload, "type", cJSON_CreateString("aggregate"));
        cohort_set(output, "to", cJSON_CreateString(parent));
        cohort_set(output, "frame", payload);
    }
    cohort_add(actions, output);
}

static cJSON *step(cJSON *state, const cJSON *event)
{
    cJSON *actions = cohort_arr();
    int64_t current = cohort_int(state, "epoch", -1);
    int64_t epoch = cohort_int(event, "epoch", -1);
    bool open = strcmp(cohort_string(state, "status"), "open") == 0;
    if (cohort_is(event, "open")) {
        int64_t sample = cohort_int(event, "sample", INT64_MIN);
        if (epoch <= current || epoch > UINT32_MAX || sample < INT16_MIN || sample > INT16_MAX) return actions;
        if (open) expire(state, actions);
        cohort_set_int(state, "epoch", epoch);
        cohort_set_int(state, "sample", sample);
        cohort_set(state, "partial", cohort_obj());
        cohort_set(state, "result", cJSON_CreateNull());
        cohort_set(state, "status", cJSON_CreateString("open"));
        finish(state, actions);
    } else if (open && cohort_is(event, "close") && epoch == current) {
        expire(state, actions);
    } else if (open && cohort_is(event, "receive")) {
        const char *sender = cohort_string(event, "from");
        cJSON *partial = cJSON_GetObjectItemCaseSensitive(state, "partial");
        int64_t expected = cohort_int(cohort_get(state, "children"), sender, -1);
        const cJSON *frame = cohort_get(event, "frame");
        int64_t total = cohort_int(frame, "sum", INT64_MIN);
        if (expected < 1 || cohort_get(partial, sender) || !cJSON_IsObject(frame) ||
            cJSON_GetArraySize(frame) != 4 || strcmp(cohort_string(frame, "type"), "aggregate") != 0 ||
            cohort_int(frame, "epoch", -1) != current || cohort_int(frame, "count", -1) != expected ||
            total < expected * INT16_MIN || total > expected * INT16_MAX) return actions;
        cohort_set(partial, sender, cohort_copy(frame));
        finish(state, actions);
    }
    return actions;
}

static cJSON *observe(const cJSON *state)
{
    cJSON *output = cohort_obj();
    int64_t epoch = cohort_int(state, "epoch", -1);
    cohort_set(output, "epoch", epoch < 0 ? cJSON_CreateNull() : cJSON_CreateNumber((double)epoch));
    const char *status = cohort_string(state, "status");
    cohort_set(output, "status", cJSON_CreateString(status));
    cohort_set(output, "result", cohort_copy(cohort_get(state, "result")));
    cohort_set(output, "missing", strcmp(status, "open") == 0 || strcmp(status, "incomplete") == 0
                                     ? missing(state) : cohort_arr());
    return output;
}

const cohort_protocol cohort_tag_aggregation = {"tag-aggregation", init, step, observe};
