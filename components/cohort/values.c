#include "cohort.h"
#include <string.h>

const cJSON *cohort_get(const cJSON *object, const char *key)
{
    return cJSON_GetObjectItemCaseSensitive(object, key);
}

const char *cohort_string(const cJSON *object, const char *key)
{
    const char *value = cJSON_GetStringValue(cohort_get(object, key));
    return value ? value : "";
}

int64_t cohort_int(const cJSON *object, const char *key, int64_t fallback)
{
    const cJSON *item = cohort_get(object, key);
    if (!cJSON_IsNumber(item)) return fallback;
    double value = item->valuedouble;
    if (!(value >= -9007199254740991.0 && value <= 9007199254740991.0)) return fallback;
    int64_t integer = (int64_t)value;
    return (double)integer == value ? integer : fallback;
}

bool cohort_bool(const cJSON *object, const char *key)
{
    return cJSON_IsTrue(cohort_get(object, key));
}

void cohort_set(cJSON *object, const char *key, cJSON *owned)
{
    if (!owned) return;
    bool accepted = cohort_get(object, key)
        ? cJSON_ReplaceItemInObjectCaseSensitive(object, key, owned)
        : cJSON_AddItemToObject(object, key, owned);
    if (!accepted) cJSON_Delete(owned);
}

void cohort_set_int(cJSON *object, const char *key, int64_t value)
{
    cohort_set(object, key, cJSON_CreateNumber((double)value));
}

cJSON *cohort_obj(void) { return cJSON_CreateObject(); }
cJSON *cohort_arr(void) { return cJSON_CreateArray(); }

void cohort_add(cJSON *array, cJSON *owned)
{
    if (owned && !cJSON_AddItemToArray(array, owned)) cJSON_Delete(owned);
}

cJSON *cohort_action(const char *kind)
{
    cJSON *action = cohort_obj();
    cohort_set(action, "kind", cJSON_CreateString(kind));
    return action;
}

cJSON *cohort_copy(const cJSON *value)
{
    return value ? cJSON_Duplicate(value, true) : cJSON_CreateNull();
}

bool cohort_is(const cJSON *event, const char *kind)
{
    return strcmp(cohort_string(event, "kind"), kind) == 0;
}
