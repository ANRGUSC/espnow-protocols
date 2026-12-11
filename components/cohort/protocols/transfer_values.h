#ifndef COHORT_TRANSFER_VALUES_H
#define COHORT_TRANSFER_VALUES_H

#include "cohort.h"
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

static inline bool transfer_between(int64_t value, int64_t low, int64_t high) {
    return low <= value && value <= high;
}

static inline bool transfer_text_is(const cJSON *value, const char *text) {
    return cJSON_IsString(value) && strcmp(value->valuestring, text) == 0;
}

static inline bool transfer_has_peer(const cJSON *peers, const char *peer) {
    const cJSON *item;
    cJSON_ArrayForEach(item, peers) {
        if (transfer_text_is(item, peer)) return true;
    }
    return false;
}

static inline int64_t transfer_value(const cJSON *item, int64_t fallback) {
    if (!cJSON_IsNumber(item) || !(item->valuedouble >= -9007199254740991.0 &&
                                   item->valuedouble <= 9007199254740991.0)) return fallback;
    int64_t number = (int64_t)item->valuedouble;
    return item->valuedouble == (double)number ? number : fallback;
}

static inline int64_t transfer_at(const cJSON *array, int index, int64_t fallback) {
    return transfer_value(cJSON_GetArrayItem(array, index), fallback);
}

static inline cJSON *transfer_frame(const char *type) {
    cJSON *frame = cohort_obj();
    cJSON_AddStringToObject(frame, "type", type);
    return frame;
}

static inline bool transfer_frame_is(const cJSON *frame, const char *type) {
    return strcmp(cohort_string(frame, "type"), type) == 0;
}

static inline void transfer_send(cJSON *actions, const char *to, cJSON *frame) {
    cJSON *send = cohort_action(to ? "send" : "broadcast");
    if (to) cJSON_AddStringToObject(send, "to", to);
    cJSON_AddItemToObject(send, "frame", frame);
    cohort_add(actions, send);
}

#endif
