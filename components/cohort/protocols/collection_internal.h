#ifndef COHORT_COLLECTION_INTERNAL_H
#define COHORT_COLLECTION_INTERNAL_H

#include "cohort.h"

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

enum { COL_NODES = 26, COL_WINDOW = 20, COL_MAX_PEERS = 8, COL_MAX_FRAME = 19, COL_SCALE = 100,
       COL_MAX_RANK = 60000, COL_MAX_HOPS = 15, COL_MAX_QUEUE = 16 };

typedef struct {
    uint16_t epoch, high, feedback_end;
    uint8_t feedback_count;
    uint32_t bitmap;
    uint64_t updated, feedback_at;
    bool present, feedback;
} col_peer;

typedef struct {
    char id;
    uint16_t epoch;
    uint8_t capacity;
    int32_t sequence;
    int8_t cursor;
    uint32_t ttl;
    uint64_t at;
    col_peer peers[COL_NODES];
} col_estimator;

typedef struct {
    uint16_t epoch, sequence;
} col_mark;

typedef struct {
    char origin;
    uint16_t epoch, sequence, value;
    uint8_t hops;
} col_item;

typedef struct {
    col_mark mark;
    col_item item;
    uint16_t rank;
} col_envelope;

typedef struct {
    col_mark mark;
    uint16_t value;
    uint64_t at;
} col_ad;

typedef struct {
    col_mark received[COL_NODES];
    uint32_t injected, sent, delivered, dropped, duplicates;
} col_ledger;

typedef struct {
    col_estimator estimator;
    char sink;
    uint32_t ad_ttl;
    int32_t tx, origin, advertised;
    col_ad ads[COL_NODES];
    col_ledger ledger;
} col_base;

static inline bool col_id(char id) { return id >= 'A' && id <= 'Z'; }
static inline uint8_t col_index(char id) { return (uint8_t)(id - 'A'); }
static inline char col_letter(unsigned index) { return (char)('A' + index); }
static inline uint16_t col_read(const uint8_t *raw) { return (uint16_t)(raw[0] | (raw[1] << 8)); }
static inline void col_write(uint8_t *raw, uint16_t value) { raw[0] = (uint8_t)value; raw[1] = (uint8_t)(value >> 8); }
static inline bool col_kind(const cJSON *event, const char *kind) {
    const char *value = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(event, "kind"));
    return value != NULL && strcmp(value, kind) == 0;
}

bool col_uint(const cJSON *object, const char *name, uint64_t *value);
uint64_t col_option(const cJSON *object, const char *name, uint64_t fallback);
char col_char(const cJSON *object, const char *name);
void col_add_char(cJSON *object, const char *name, char value);
void col_add_optional(cJSON *object, const char *name, int32_t value);
cJSON *col_pack(const void *data, size_t length);
bool col_load(const cJSON *state, void *data, size_t length);
void col_save(cJSON *state, const void *data, size_t length);
size_t col_frame(const cJSON *event, uint8_t raw[COL_MAX_FRAME]);
cJSON *col_radio(const char *kind, char target, const uint8_t *raw, size_t length);

bool col_estimator_init(col_estimator *state, const cJSON *config);
void col_estimator_step(col_estimator *state, const cJSON *event, cJSON *actions);
int32_t col_link_cost(const col_estimator *state, unsigned index);

bool col_base_init(col_base *base, const cJSON *config);
bool col_mark_newer(col_mark incoming, col_mark old);
void col_update_ad(col_base *base, char sender, col_ad ad);
int32_t col_fresh_cost(const col_base *base, unsigned index);
bool col_parse_ad(uint8_t tag, const uint8_t *raw, size_t length, char sender, char own, col_ad *ad);
bool col_parse_data(uint8_t tag, const uint8_t *raw, size_t length, char sender, char target,
                    bool has_cost, col_envelope *envelope);
bool col_record(col_base *base, char sender, const col_envelope *envelope);
bool col_inject(col_base *base, const cJSON *event, col_item *item);
cJSON *col_identity(const col_item *item);
cJSON *col_delivery(col_base *base, const col_item *item);
cJSON *col_drop(col_base *base, const col_item *item, const char *reason);
cJSON *col_request(col_base *base, uint8_t tag, char target, const col_item *item, int32_t rank);
void col_announce(col_base *base, cJSON *actions, uint8_t tag, uint16_t value);
void col_observe_ledger(cJSON *object, const col_ledger *ledger);

#endif
