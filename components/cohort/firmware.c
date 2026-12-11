/* ESP-NOW runtime for the same transition functions used by host replay. */
#include "cohort_firmware.h"
#include "wisim.h"
#include "esp_random.h"
#include "esp_timer.h"
#include <string.h>

#define JSON_RADIO_TAG 0xFE
#define TIMER_CAPACITY 24

static const cohort_protocol *active_protocol;
static cJSON *state;
static int64_t start_ms;
static unsigned outstanding_timers;

static int64_t now(void)
{
    return esp_timer_get_time() / 1000 - start_ms;
}

static void dispatch(cJSON *event);

static void timer(void *owned)
{
    --outstanding_timers;
    dispatch(owned);
}

static void queue_timer(int64_t deadline, cJSON *event)
{
    int64_t delay = deadline - now();
    if (delay < 1) delay = 1;
    if (outstanding_timers >= TIMER_CAPACITY || delay > UINT32_MAX
            || wisim_schedule((uint32_t)delay, timer, event) != 0) {
        wisim_log("timer request could not be scheduled");
        cJSON_Delete(event);
    } else {
        ++outstanding_timers;
    }
}

static size_t encode_frame(const cJSON *frame, uint8_t *bytes)
{
    if (active_protocol == &cohort_g_counter)
        return cohort_g_counter_pack(frame, bytes, WISIM_MAX_PAYLOAD);
    if (cJSON_IsArray(frame)) {
        size_t length = 0;
        const cJSON *value;
        cJSON_ArrayForEach(value, frame) {
            if (length >= WISIM_MAX_PAYLOAD || !cJSON_IsNumber(value)
                    || value->valuedouble != value->valueint
                    || value->valueint < 0 || value->valueint > UINT8_MAX) return 0;
            bytes[length++] = (uint8_t)value->valueint;
        }
        return length;
    }
    if (!cJSON_IsObject(frame)) return 0;
    char *payload = cJSON_PrintUnformatted(frame);
    if (!payload) return 0;
    size_t length = strlen(payload);
    if (length + 1 > WISIM_MAX_PAYLOAD) length = 0;
    if (length) {
        bytes[0] = JSON_RADIO_TAG;
        memcpy(bytes + 1, payload, length);
    }
    cJSON_free(payload);
    return length ? length + 1 : 0;
}

static void dispatch(cJSON *event)
{
    if (!event || !state) { cJSON_Delete(event); return; }
    char self[] = {wisim_self(), 0};
    cohort_set(event, "node", cJSON_CreateString(self));
    cohort_set_int(event, "at", now());
    if (!cohort_get(event, "random")) cohort_set_int(event, "random", esp_random());
    cJSON *actions = active_protocol->step(state, event);
    const cJSON *action;
    cJSON_ArrayForEach(action, actions) {
        if (cohort_is(action, "timer")) {
            const cJSON *next = cohort_get(action, "event");
            queue_timer(cohort_int(action, "at", now()), next ? cohort_copy(next) : cohort_action("timer"));
        } else if (cohort_is(action, "send") || cohort_is(action, "broadcast")) {
            uint8_t buffer[WISIM_MAX_PAYLOAD];
            size_t length = encode_frame(cohort_get(action, "frame"), buffer);
            if (!length) {
                wisim_log("protocol frame is unsupported or exceeds radio payload size");
                continue;
            }
            int result = cohort_is(action, "broadcast") ? wisim_broadcast(buffer, length)
                : wisim_unicast(cohort_string(action, "to")[0], buffer, length);
            if (result != 0) wisim_log("radio did not admit protocol request (%d)", result);
        } else {
            char *summary = cJSON_PrintUnformatted(action);
            if (summary) {
                wisim_log("%s", summary);
                cJSON_free(summary);
            }
        }
    }
    cJSON_Delete(actions);
    cJSON_Delete(event);
}

static void receive(char sender, const uint8_t *bytes, size_t length)
{
    if (!state || !length || length > WISIM_MAX_PAYLOAD) return;
    cJSON *frame;
    if (active_protocol == &cohort_g_counter) {
        frame = cohort_g_counter_unpack(bytes, length);
        if (!frame) return;
    } else if (bytes[0] == JSON_RADIO_TAG) {
        char text[WISIM_MAX_PAYLOAD] = {0};
        memcpy(text, bytes + 1, length - 1);
        frame = cJSON_ParseWithLengthOpts(text, length, NULL, true);
        if (!cJSON_IsObject(frame)) { cJSON_Delete(frame); return; }
    } else {
        frame = cohort_arr();
        for (size_t i = 0; i < length; ++i) cohort_add(frame, cJSON_CreateNumber(bytes[i]));
    }
    cJSON *event = cohort_action("receive");
    char peer[] = {sender, 0};
    cohort_set(event, "from", cJSON_CreateString(peer));
    cohort_set(event, "frame", frame);
    dispatch(event);
}

static void start_demo(void *argument)
{
    const cohort_demo *demo = argument;
    cJSON *parameters = cJSON_Parse(demo->config_json);
    start_ms = esp_timer_get_time() / 1000;
    state = active_protocol->init(parameters);
    cJSON_Delete(parameters);
    if (!state) return;
    cJSON *events = cJSON_Parse(demo->events_json);
    const cJSON *event;
    cJSON_ArrayForEach(event, events) queue_timer(cohort_int(event, "at", 0), cohort_copy(event));
    cJSON_Delete(events);
}

void cohort_run_firmware(const cohort_protocol *protocol, const cohort_demo *demos, size_t count)
{
    active_protocol = protocol;
    wisim_config_t config = {.channel = 1, .on_recv = receive};
    if (wisim_begin(&config) != 0) return;
    for (size_t i = 0; i < count; ++i) {
        if (demos[i].node != wisim_self()) continue;
        if (wisim_schedule(50, start_demo, (void *)&demos[i]) != 0)
            wisim_log("could not start protocol demo");
        return;
    }
    wisim_log("no demo role for this board");
}
