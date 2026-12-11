#include "cohort.h"

#include <limits.h>
#include <stdint.h>
#include <string.h>

#ifdef ESP_PLATFORM
#include "esp_random.h"
#endif

/* RFC 6206 sections 4.2 and 6.5. Discrete integer millisecond decisions;
 * explicit fixture draws and generation-tagged timer requests. k=0
 * denotes infinity. Receive-side consistency compares u16 versions. */

static cJSON *init(const cJSON *config)
{
    int64_t min = cohort_int(config, "imin", -1);
    int64_t max = cohort_int(config, "imax", -1);
    int64_t k = cohort_int(config, "k", -1);
    if (min < 2 || max < min || max > UINT32_MAX || k < 0 || k > UINT16_MAX) return NULL;
    cJSON *state = cohort_obj();
    cohort_set_int(state, "imin", min);
    cohort_set_int(state, "imax", max);
    cohort_set_int(state, "k", k);
    cohort_set_int(state, "version", 0);
    cohort_set_int(state, "generation", 0);
    cohort_set_int(state, "interval", 0);
    cohort_set_int(state, "consistency", 0);
    cohort_set(state, "decided", cJSON_CreateFalse());
    cohort_set_int(state, "tx", 0);
    cohort_set_int(state, "end", 0);
    cohort_set_int(state, "announcements", 0);
    return state;
}

static cJSON *timer_action(const char *name, int64_t at, int64_t generation)
{
    cJSON *timer = cohort_action("timer");
    cJSON *event = cohort_action("timer");
    cohort_set(event, "timer", cJSON_CreateString(name));
    cohort_set_int(event, "generation", generation);
    cohort_set_int(timer, "at", at);
    cohort_set(timer, "event", event);
    return timer;
}

static int64_t choose_draw(const cJSON *event, uint32_t span)
{
    if (cohort_get(event, "draw")) return cohort_int(event, "draw", -1);
    int64_t supplied = cohort_int(event, "random", -1);
    if (supplied < 0 || supplied > UINT32_MAX) return -1;
    uint32_t sample = (uint32_t)supplied;
#ifdef ESP_PLATFORM
    /* Reject the short bucket so each offset has equally many preimages. */
    uint32_t threshold = (UINT32_MAX - span + 1u) % span;
    while (sample < threshold) sample = esp_random();
#endif
    return sample % span;
}

static void begin(cJSON *state, cJSON *actions, const cJSON *event, int64_t interval)
{
    int64_t now = cohort_int(event, "at", 0);
    int64_t half = (interval + 1) / 2;
    int64_t draw = choose_draw(event, (uint32_t)(interval - half));
    if (draw < 0 || draw >= interval - half || now < 0 || now > INT64_C(9007199254740991) - interval)
        return;
    int64_t gen = cohort_int(state, "generation", 0);
    if (gen == UINT32_MAX) {
        cohort_set_int(state, "interval", 0);
        cohort_add(actions, cohort_action("generation_exhausted"));
        return;
    }
    ++gen;
    int64_t tx = now + half + draw;
    int64_t end = now + interval;
    cohort_set_int(state, "generation", gen);
    cohort_set_int(state, "interval", interval);
    cohort_set_int(state, "consistency", 0);
    cohort_set(state, "decided", cJSON_CreateFalse());
    cohort_set_int(state, "tx", tx);
    cohort_set_int(state, "end", end);
    cohort_add(actions, timer_action("tx", tx, gen));
    cohort_add(actions, timer_action("interval", end, gen));
}

static cJSON *step(cJSON *state, const cJSON *event)
{
    cJSON *actions = cohort_arr();
    int64_t gen = cohort_int(state, "generation", 0);
    int64_t min = cohort_int(state, "imin", 0);
    int64_t max = cohort_int(state, "imax", 0);
    int64_t interval = cohort_int(state, "interval", 0);
    int64_t current = cohort_int(state, "version", 0);
    int64_t consistency = cohort_int(state, "consistency", 0);
    int64_t now = cohort_int(event, "at", 0);
    if (cohort_is(event, "start") && gen == 0) {
        int64_t initial = cohort_int(event, "interval", min);
        if (initial >= min && initial <= max) begin(state, actions, event, initial);
        return actions;
    }
    if (interval == 0) return actions;
    if (cohort_is(event, "receive")) {
        const cJSON *frame = cohort_get(event, "frame");
        int64_t version = cohort_int(frame, "version", -1);
        if (!cJSON_IsObject(frame) || cJSON_GetArraySize(frame) != 2 ||
            strcmp(cohort_string(frame, "type"), "advertisement") != 0 ||
            version < 0 || version > UINT16_MAX) return actions;
        if (version == current) {
            if (consistency < UINT16_MAX) cohort_set_int(state, "consistency", consistency + 1);
            return actions;
        }
        if (version > current) cohort_set_int(state, "version", version);
        if (interval > min) begin(state, actions, event, min);
    } else if (cohort_is(event, "reset")) {
        if (interval > min) begin(state, actions, event, min);
    } else if (cohort_is(event, "update")) {
        int64_t version = cohort_int(event, "version", -1);
        if (version > current && version <= UINT16_MAX) {
            cohort_set_int(state, "version", version);
            begin(state, actions, event, min);
        }
    } else if (cohort_is(event, "timer") && cohort_int(event, "generation", -1) == gen) {
        const char *name = cohort_string(event, "timer");
        int64_t end = cohort_int(state, "end", 0);
        if (strcmp(name, "interval") == 0 && now >= end) {
            int64_t next = interval * 2;
            begin(state, actions, event, next < max ? next : max);
        } else if (strcmp(name, "tx") == 0 && !cohort_bool(state, "decided") &&
                   now >= cohort_int(state, "tx", 0) && now < end) {
            cohort_set(state, "decided", cJSON_CreateTrue());
            int64_t k = cohort_int(state, "k", 0);
            if (k && consistency >= k) return actions;
            int64_t sent = cohort_int(state, "announcements", 0);
            if (sent < INT64_MAX) cohort_set_int(state, "announcements", sent + 1);
            cJSON *action = cohort_action("broadcast");
            cJSON *frame = cohort_obj();
            cohort_set(frame, "type", cJSON_CreateString("advertisement"));
            cohort_set_int(frame, "version", current);
            cohort_set(action, "frame", frame);
            cohort_add(actions, action);
        }
    }
    return actions;
}

static cJSON *observe(const cJSON *state)
{
    cJSON *result = cohort_obj();
    static const char *names[] = {"version", "generation", "interval", "consistency",
                                  "decided", "announcements"};
    for (unsigned i = 0; i < sizeof names / sizeof names[0]; ++i)
        cohort_set(result, names[i], cohort_copy(cohort_get(state, names[i])));
    return result;
}

const cohort_protocol cohort_trickle = {"trickle", init, step, observe};
