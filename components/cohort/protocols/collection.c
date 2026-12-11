#include "collection_internal.h"

#include <stdlib.h>

bool col_uint(const cJSON *object, const char *name, uint64_t *value)
{
    const cJSON *field = cJSON_GetObjectItemCaseSensitive(object, name);
    if (!cJSON_IsNumber(field) || !(field->valuedouble >= 0.0 && field->valuedouble <= 9007199254740991.0)) return false;
    *value = (uint64_t)field->valuedouble;
    return (double)*value == field->valuedouble;
}

uint64_t col_option(const cJSON *object, const char *name, uint64_t fallback)
{
    if (cJSON_GetObjectItemCaseSensitive(object, name) == NULL) return fallback;
    uint64_t value;
    return col_uint(object, name, &value) ? value : UINT64_MAX;
}

char col_char(const cJSON *object, const char *name)
{
    const char *text = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(object, name));
    return text != NULL && text[0] != '\0' && text[1] == '\0' ? text[0] : '\0';
}

void col_add_char(cJSON *object, const char *name, char value)
{
    char text[] = {value, '\0'};
    if (value != '\0') cJSON_AddStringToObject(object, name, text);
    else cJSON_AddNullToObject(object, name);
}

void col_add_optional(cJSON *object, const char *name, int32_t value)
{
    if (value < 0) cJSON_AddNullToObject(object, name);
    else cJSON_AddNumberToObject(object, name, value);
}

/* The common runner owns cJSON state. Keep the bounded C state in that handle
 * using a private encoding that is never emitted or compared in fixtures. */
static void encode(char *encoded, const void *data, size_t length)
{
    static const char hex[] = "0123456789abcdef";
    const unsigned char *bytes = data;
    for (size_t i = 0; i < length; ++i) {
        encoded[2 * i] = hex[bytes[i] >> 4];
        encoded[2 * i + 1] = hex[bytes[i] & 15u];
    }
    encoded[2 * length] = '\0';
}

static int digit(char value)
{
    if (value >= '0' && value <= '9') return value - '0';
    if (value >= 'a' && value <= 'f') return value - 'a' + 10;
    return -1;
}

cJSON *col_pack(const void *data, size_t length)
{
    char *text = malloc(2 * length + 1);
    if (text == NULL) return NULL;
    encode(text, data, length);
    cJSON *result = cJSON_CreateString(text);
    free(text);
    return result;
}

bool col_load(const cJSON *state, void *data, size_t length)
{
    const char *text = cJSON_GetStringValue(state);
    if (text == NULL || strlen(text) != 2 * length) return false;
    unsigned char *bytes = data;
    for (size_t i = 0; i < length; ++i) {
        int high = digit(text[2 * i]);
        int low = digit(text[2 * i + 1]);
        if (high < 0 || low < 0) return false;
        bytes[i] = (unsigned char)((high << 4) | low);
    }
    return true;
}

void col_save(cJSON *state, const void *data, size_t length)
{
    if (cJSON_IsString(state) && state->valuestring != NULL && strlen(state->valuestring) == 2 * length) {
        encode(state->valuestring, data, length);
    }
}

size_t col_frame(const cJSON *event, uint8_t raw[COL_MAX_FRAME])
{
    const cJSON *frame = cJSON_GetObjectItemCaseSensitive(event, "frame");
    if (!cJSON_IsArray(frame)) return 0;
    const cJSON *item = NULL;
    size_t size = 0;
    cJSON_ArrayForEach(item, frame) {
        if (size >= COL_MAX_FRAME || !cJSON_IsNumber(item) ||
            !(item->valuedouble >= 0.0 && item->valuedouble <= 255.0) ||
            (double)(uint8_t)item->valuedouble != item->valuedouble) return 0;
        raw[size++] = (uint8_t)item->valuedouble;
    }
    return size;
}

cJSON *col_radio(const char *kind, char target, const uint8_t *raw, size_t length)
{
    cJSON *action = cohort_action(kind);
    if (target != '\0') col_add_char(action, "to", target);
    cJSON *frame = cJSON_AddArrayToObject(action, "frame");
    for (size_t i = 0; i < length; ++i) cJSON_AddItemToArray(frame, cJSON_CreateNumber(raw[i]));
    return action;
}

bool col_base_init(col_base *base, const cJSON *config)
{
    uint64_t ttl = col_option(config, "adv_ttl_ms", 25000);
    base->sink = cJSON_GetObjectItemCaseSensitive(config, "sink") == NULL ? 'D' : col_char(config, "sink");
    if (!col_estimator_init(&base->estimator, config) || !col_id(base->sink) || ttl == 0 || ttl > INT32_MAX) return false;
    base->ad_ttl = (uint32_t)ttl;
    base->tx = base->origin = base->advertised = -1;
    return true;
}

bool col_mark_newer(col_mark incoming, col_mark old)
{
    return incoming.epoch > old.epoch || (incoming.epoch == old.epoch && incoming.sequence > old.sequence);
}

void col_update_ad(col_base *base, char sender, col_ad ad)
{
    col_ad *current = &base->ads[col_index(sender)];
    if (col_mark_newer(ad.mark, current->mark)) {
        ad.at = base->estimator.at;
        *current = ad;
    }
}

int32_t col_fresh_cost(const col_base *base, unsigned index)
{
    const col_ad *ad = &base->ads[index];
    const col_peer *peer = &base->estimator.peers[index];
    if (ad->mark.epoch == 0 || ad->mark.epoch != peer->epoch || base->estimator.at - ad->at >= base->ad_ttl) return -1;
    return col_link_cost(&base->estimator, index);
}

bool col_parse_ad(uint8_t tag, const uint8_t *raw, size_t length, char sender, char own, col_ad *ad)
{
    if (length != 8 || raw[0] != tag || !col_id(sender) || raw[1] != (uint8_t)sender || sender == own) return false;
    uint16_t epoch = col_read(&raw[2]);
    if (epoch == 0) return false;
    *ad = (col_ad){.mark = {epoch, col_read(&raw[4])}, .value = col_read(&raw[6])};
    return true;
}

bool col_parse_data(uint8_t tag, const uint8_t *raw, size_t length, char sender, char target,
                    bool has_cost, col_envelope *envelope)
{
    if (length != (has_cost ? 17u : 15u) || raw[0] != tag || !col_id(sender) || raw[1] != (uint8_t)sender ||
        raw[6] != (uint8_t)target || sender == target || !col_id((char)raw[7]) || raw[14] == 0 || raw[14] > COL_MAX_HOPS) return false;
    uint16_t epoch = col_read(&raw[2]), origin_epoch = col_read(&raw[8]);
    if (epoch == 0 || origin_epoch == 0) return false;
    *envelope = (col_envelope){.mark = {epoch, col_read(&raw[4])},
        .item = {(char)raw[7], origin_epoch, col_read(&raw[10]), col_read(&raw[12]), raw[14]},
        .rank = has_cost ? col_read(&raw[15]) : 0};
    return true;
}

bool col_record(col_base *base, char sender, const col_envelope *envelope)
{
    col_mark *previous = &base->ledger.received[col_index(sender)];
    if (!col_mark_newer(envelope->mark, *previous)) {
        if (base->ledger.duplicates != UINT32_MAX) ++base->ledger.duplicates;
        return false;
    }
    *previous = envelope->mark;
    return true;
}

bool col_inject(col_base *base, const cJSON *event, col_item *item)
{
    uint64_t value;
    if (base->origin == UINT16_MAX || !col_uint(event, "value", &value) || value > UINT16_MAX) return false;
    ++base->ledger.injected;
    *item = (col_item){base->estimator.id, base->estimator.epoch, (uint16_t)++base->origin, (uint16_t)value, 0};
    return true;
}

cJSON *col_identity(const col_item *item)
{
    cJSON *id = cJSON_CreateArray();
    char origin[] = {item->origin, '\0'};
    cJSON_AddItemToArray(id, cJSON_CreateString(origin));
    cJSON_AddItemToArray(id, cJSON_CreateNumber(item->epoch));
    cJSON_AddItemToArray(id, cJSON_CreateNumber(item->sequence));
    return id;
}

cJSON *col_delivery(col_base *base, const col_item *item)
{
    if (base->ledger.delivered != UINT32_MAX) ++base->ledger.delivered;
    cJSON *action = cohort_action("deliver");
    cJSON_AddItemToObject(action, "item", col_identity(item));
    cJSON_AddNumberToObject(action, "value", item->value);
    return action;
}

cJSON *col_drop(col_base *base, const col_item *item, const char *reason)
{
    if (base->ledger.dropped != UINT32_MAX) ++base->ledger.dropped;
    cJSON *action = cohort_action("drop");
    cJSON_AddItemToObject(action, "item", col_identity(item));
    cJSON_AddStringToObject(action, "reason", reason);
    return action;
}

cJSON *col_request(col_base *base, uint8_t tag, char target, const col_item *item, int32_t rank)
{
    if (item->hops == COL_MAX_HOPS) return col_drop(base, item, "hop-limit");
    if (base->tx == UINT16_MAX) return col_drop(base, item, "sequence-exhausted");
    uint8_t raw[17] = {tag, (uint8_t)base->estimator.id};
    col_write(&raw[2], base->estimator.epoch);
    col_write(&raw[4], (uint16_t)++base->tx);
    raw[6] = (uint8_t)target;
    raw[7] = (uint8_t)item->origin;
    col_write(&raw[8], item->epoch);
    col_write(&raw[10], item->sequence);
    col_write(&raw[12], item->value);
    raw[14] = (uint8_t)(item->hops + 1);
    if (rank >= 0) col_write(&raw[15], (uint16_t)rank);
    ++base->ledger.sent;
    return col_radio("send", target, raw, rank >= 0 ? 17 : 15);
}

void col_announce(col_base *base, cJSON *actions, uint8_t tag, uint16_t value)
{
    if (base->advertised == UINT16_MAX) return;
    uint8_t raw[8] = {tag, (uint8_t)base->estimator.id};
    col_write(&raw[2], base->estimator.epoch);
    col_write(&raw[4], (uint16_t)++base->advertised);
    col_write(&raw[6], value);
    cJSON_AddItemToArray(actions, col_radio("broadcast", '\0', raw, sizeof raw));
}

void col_observe_ledger(cJSON *object, const col_ledger *ledger)
{
    cJSON_AddNumberToObject(object, "injected", ledger->injected);
    cJSON_AddNumberToObject(object, "sent", ledger->sent);
    cJSON_AddNumberToObject(object, "delivered", ledger->delivered);
    cJSON_AddNumberToObject(object, "dropped", ledger->dropped);
    cJSON_AddNumberToObject(object, "duplicates", ledger->duplicates);
}
