/* Replay pinned PyWiSim inputs through the firmware's C transition functions. */
#include "cohort.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef COHORT_ONE
static const cohort_protocol *const protocols[] = {&COHORT_ONE};
#else
#define COHORT_REGISTER(name) &cohort_##name,
static const cohort_protocol *const protocols[] = {COHORT_PROTOCOLS(COHORT_REGISTER)};
#undef COHORT_REGISTER
#endif

static cJSON *read_case_file(const char *path)
{
    FILE *file = fopen(path, "rb");
    if (!file) return NULL;
    char *buffer = NULL;
    cJSON *fixture = NULL;
    if (fseek(file, 0, SEEK_END) == 0) {
        long length = ftell(file);
        if (length > 0 && length <= 4 * 1024 * 1024 && fseek(file, 0, SEEK_SET) == 0) {
            buffer = malloc((size_t)length + 1);
            if (buffer && fread(buffer, 1, (size_t)length, file) == (size_t)length) {
                buffer[length] = '\0';
                fixture = cJSON_ParseWithLengthOpts(buffer, (size_t)length + 1, NULL, true);
            }
        }
    }
    free(buffer);
    fclose(file);
    return fixture;
}

static bool compare(const cJSON *actual, const cJSON *expected, const char *label, unsigned index)
{
    if (cJSON_Compare(actual, expected, true)) return true;
    char *a = cJSON_PrintUnformatted(actual);
    char *e = cJSON_PrintUnformatted(expected);
    fprintf(stderr, "%s[%u]\n  expected %s\n  actual   %s\n",
            label, index, e ? e : "(missing)", a ? a : "(missing)");
    cJSON_free(a);
    cJSON_free(e);
    return false;
}

static bool replay_case(const cohort_protocol *protocol, const cJSON *fixture)
{
    cJSON *states = cohort_obj();
    const cJSON *node;
    bool matched = true;
    cJSON_ArrayForEach(node, cohort_get(fixture, "nodes")) {
        cJSON *config = cohort_copy(node);
        cohort_set(config, "id", cJSON_CreateString(node->string));
        cJSON *state = protocol->init(config);
        cJSON_Delete(config);
        if (!state) { matched = false; break; }
        cohort_set(states, node->string, state);
    }
    int64_t previous = 0;
    unsigned index = 0;
    const cJSON *event;
    cJSON_ArrayForEach(event, cohort_get(fixture, "events")) {
        if (!matched) break;
        const char *id = cohort_string(event, "node");
        cJSON *state = cJSON_GetObjectItemCaseSensitive(states, id);
        int64_t timestamp = cohort_int(event, "at", -1);
        if (!state || timestamp < previous) { matched = false; break; }
        previous = timestamp;
        cJSON *input = cohort_copy(event);
        cJSON_DeleteItemFromObjectCaseSensitive(input, "expect");
        cJSON *actions = protocol->step(state, input);
        matched = compare(actions, cohort_get(event, "expect"), "event", ++index);
        cJSON_Delete(actions);
        cJSON_Delete(input);
    }
    const cJSON *expected;
    cJSON_ArrayForEach(expected, cohort_get(fixture, "final")) {
        if (!matched) break;
        const cJSON *state = cohort_get(states, expected->string);
        if (!state) { matched = false; break; }
        cJSON *summary = protocol->observe(state);
        matched = compare(summary, expected, expected->string, index);
        cJSON_Delete(summary);
    }
    cJSON_Delete(states);
    if (!matched) fprintf(stderr, "%s / %s failed\n", protocol->slug, cohort_string(fixture, "name"));
    return matched;
}

static bool replay(const char *path)
{
    cJSON *file = read_case_file(path);
    const cohort_protocol *protocol = NULL;
    const char *slug = cohort_string(file, "protocol");
    for (size_t i = 0; i < sizeof(protocols) / sizeof(*protocols); ++i)
        if (!strcmp(protocols[i]->slug, slug)) protocol = protocols[i];
    const cJSON *cases = cohort_get(file, "cases");
    bool passed = protocol && cohort_int(file, "version", 0) == 1 && cJSON_GetArraySize(cases) > 0;
    if (!passed) fprintf(stderr, "unsupported or missing fixture: %s\n", path);
    const cJSON *fixture;
    cJSON_ArrayForEach(fixture, cases) {
        if (!passed) break;
        passed = replay_case(protocol, fixture);
    }
    if (passed) printf("%s: %d cases passed\n", slug, cJSON_GetArraySize(cases));
    cJSON_Delete(file);
    return passed;
}

int main(int argc, char **argv)
{
    if (argc < 2) {
        fprintf(stderr, "usage: cohort-replay fixture.json [fixture.json ...]\n");
        return 2;
    }
    bool passed = true;
    for (int i = 1; i < argc; ++i) if (!replay(argv[i])) passed = false;
    return passed ? 0 : 1;
}
