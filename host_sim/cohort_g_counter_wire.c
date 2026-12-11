#include "cohort.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

size_t cohort_g_counter_pack(const cJSON *frame, uint8_t *buffer, size_t capacity);
cJSON *cohort_g_counter_unpack(const uint8_t *buffer, size_t length);

int main(void)
{
    cJSON *input = cJSON_Parse(
        "{\"type\":\"summary\",\"group\":4660,\"components\":[0,16909060,4294967295]}");
    uint8_t expected[] = {0xFD, 0x34, 0x12, 0x03, 0, 0, 0, 0, 4, 3, 2, 1, 255, 255, 255, 255};
    uint8_t bytes[109];
    assert(input);
    memset(bytes, 0xAA, sizeof bytes);
    assert(cohort_g_counter_pack(input, bytes, sizeof expected - 1) == 0);
    assert(bytes[0] == 0xAA);
    assert(cohort_g_counter_pack(input, bytes, sizeof bytes) == sizeof expected);
    assert(memcmp(bytes, expected, sizeof expected) == 0);
    cJSON *unpacked = cohort_g_counter_unpack(expected, sizeof expected);
    assert(unpacked && cJSON_Compare(unpacked, input, true));
    cJSON_Delete(unpacked);
    cJSON_Delete(input);
    assert(!cohort_g_counter_unpack(expected, 3));
    assert(!cohort_g_counter_unpack(expected, sizeof expected - 1));
    assert(!cohort_g_counter_unpack(bytes, sizeof expected + 1));
    expected[0] = 0xFE;
    assert(!cohort_g_counter_unpack(expected, sizeof expected));
    expected[0] = 0xFD;
    expected[3] = 0;
    assert(!cohort_g_counter_unpack(expected, 4));
    expected[3] = 27;
    assert(!cohort_g_counter_unpack(expected, sizeof expected));

    input = cJSON_Parse("{\"type\":\"summary\",\"group\":1,\"components\":[4294967296]}");
    assert(input && !cohort_g_counter_pack(input, bytes, sizeof bytes));
    cJSON_Delete(input);

    input = cJSON_Parse("{\"type\":\"summary\",\"group\":65535,\"components\":[]}");
    assert(input);
    cJSON *components = cJSON_GetObjectItemCaseSensitive(input, "components");
    assert(!cohort_g_counter_pack(input, bytes, sizeof bytes));
    for (unsigned peer = 0; peer < 26; ++peer) cohort_add(components, cJSON_CreateNumber(UINT32_MAX));
    assert(cohort_g_counter_pack(input, bytes, sizeof bytes) == 108);
    assert(bytes[0] == 0xFD && bytes[1] == 0xFF && bytes[2] == 0xFF && bytes[3] == 26);
    for (unsigned byte = 4; byte < 108; ++byte) assert(bytes[byte] == 0xFF);
    unpacked = cohort_g_counter_unpack(bytes, 108);
    assert(unpacked && cJSON_Compare(unpacked, input, true));
    cJSON_Delete(unpacked);
    cJSON_Delete(input);
    puts("G-counter wire: golden bytes, malformed frames, and 26 maximum components passed");
    return 0;
}
