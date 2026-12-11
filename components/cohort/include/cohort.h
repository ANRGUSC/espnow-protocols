#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "cJSON.h"

typedef struct {
    const char *slug;
    cJSON *(*init)(const cJSON *config);
    cJSON *(*step)(cJSON *state, const cJSON *event);
    cJSON *(*observe)(const cJSON *state);
} cohort_protocol;

const cJSON *cohort_get(const cJSON *object, const char *key);
const char *cohort_string(const cJSON *object, const char *key);
int64_t cohort_int(const cJSON *object, const char *key, int64_t fallback);
bool cohort_bool(const cJSON *object, const char *key);
void cohort_set(cJSON *object, const char *key, cJSON *owned);
void cohort_set_int(cJSON *object, const char *key, int64_t value);
cJSON *cohort_obj(void);
cJSON *cohort_arr(void);
void cohort_add(cJSON *array, cJSON *owned);
cJSON *cohort_action(const char *kind);
cJSON *cohort_copy(const cJSON *value);
bool cohort_is(const cJSON *event, const char *kind);
size_t cohort_g_counter_pack(const cJSON *frame, uint8_t *buffer, size_t capacity);
cJSON *cohort_g_counter_unpack(const uint8_t *buffer, size_t length);

#define COHORT_PROTOCOLS(X) \
    X(beacon_etx) X(coap_confirmable) X(trickle) X(tag_aggregation) X(g_counter) \
    X(spray_and_wait) X(paged_dissemination) X(ctp_collection) X(distributed_snapshot) \
    X(stabilizing_ring) X(push_sum) X(ftsp_sync) X(sixp_schedule) X(orw_forwarding) X(bcp_collection)

#define COHORT_DECLARE(name) extern const cohort_protocol cohort_##name;
COHORT_PROTOCOLS(COHORT_DECLARE)
#undef COHORT_DECLARE
