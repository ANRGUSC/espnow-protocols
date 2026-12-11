#include "transfer_values.h"

enum { MAX_PAGES = 4, MAX_CHUNKS = 4, MAX_VERSION = 65535 };

static uint16_t page_crc(const cJSON *page) {
    uint16_t crc = UINT16_C(0xffff);
    const cJSON *byte;
    cJSON_ArrayForEach(byte, page) {
        crc ^= (uint16_t)(transfer_value(byte, 0) << 8);
        for (int bit = 0; bit < 8; ++bit) {
            uint16_t polynomial = crc & UINT16_C(0x8000) ? UINT16_C(0x1021) : 0;
            crc = (uint16_t)((crc << 1) ^ polynomial);
        }
    }
    return crc;
}

static cJSON *init(const cJSON *config) {
    const char *publisher = cohort_string(config, "publisher");
    bool source = strcmp(cohort_string(config, "id"), publisher) == 0;
    int64_t version = source ? cohort_int(config, "version", 0) : 0;
    const cJSON *pages = cohort_get(config, "pages");
    int count = source ? cJSON_GetArraySize(pages) : 0;
    if (source) {
        if (!cJSON_IsArray(pages) || !transfer_between(count, 1, MAX_PAGES) ||
            !transfer_between(version, 1, MAX_VERSION)) return NULL;
        const cJSON *page;
        cJSON_ArrayForEach(page, pages) {
            if (!cJSON_IsArray(page) || !transfer_between(cJSON_GetArraySize(page), 1, MAX_CHUNKS)) return NULL;
            const cJSON *byte;
            cJSON_ArrayForEach(byte, page) {
                if (!transfer_between(transfer_value(byte, -1), 0, 255)) return NULL;
            }
        }
    }
    cJSON *state = cohort_obj();
    cJSON *lengths = cohort_arr();
    cJSON *checksums = cohort_arr();
    for (int index = 0; index < count; ++index) {
        const cJSON *page = cJSON_GetArrayItem(pages, index);
        cohort_add(lengths, cJSON_CreateNumber(cJSON_GetArraySize(page)));
        cohort_add(checksums, cJSON_CreateNumber(page_crc(page)));
    }
    cJSON_AddStringToObject(state, "publisher", publisher);
    cJSON_AddBoolToObject(state, "source", source);
    cohort_set_int(state, "version", version);
    cohort_set_int(state, "validated", (1U << count) - 1U);
    cohort_set(state, "lengths", lengths);
    cohort_set(state, "checksums", checksums);
    cohort_set(state, "chunks", source ? cohort_copy(pages) : cohort_arr());
    return state;
}

static void serve(const cJSON *state, const cJSON *event, cJSON *out) {
    int64_t version = cohort_int(state, "version", 0);
    if (cohort_is(event, "announce")) {
        cJSON *manifest = transfer_frame("manifest");
        cohort_set_int(manifest, "version", version);
        cohort_set(manifest, "lengths", cohort_copy(cohort_get(state, "lengths")));
        cohort_set(manifest, "checksums", cohort_copy(cohort_get(state, "checksums")));
        transfer_send(out, NULL, manifest);
        return;
    }
    const cJSON *frame = cohort_get(event, "frame");
    const cJSON *pages = cohort_get(state, "chunks");
    const char *sender = cohort_string(event, "from");
    int64_t page = cohort_int(frame, "page", -1);
    int64_t missing = cohort_int(frame, "missing", -1);
    if (!cohort_is(event, "receive") || !*sender || !transfer_frame_is(frame, "request") ||
        cohort_int(frame, "version", -1) != version || !transfer_between(page, 0, cJSON_GetArraySize(pages) - 1)) return;
    const cJSON *chunks = cJSON_GetArrayItem(pages, (int)page);
    int count = cJSON_GetArraySize(chunks);
    if (!transfer_between(missing, 1, (1U << count) - 1U)) return;
    for (int index = 0; index < count; ++index) {
        if (!(missing & (1U << index))) continue;
        cJSON *chunk = transfer_frame("chunk");
        cohort_set_int(chunk, "version", version);
        cohort_set_int(chunk, "page", page);
        cohort_set_int(chunk, "index", index);
        cohort_set_int(chunk, "byte", transfer_at(chunks, index, 0));
        transfer_send(out, sender, chunk);
    }
}

static cJSON *empty_page(int length) {
    cJSON *page = cohort_arr();
    for (int index = 0; index < length; ++index) cohort_add(page, cJSON_CreateNull());
    return page;
}

static void accept_manifest(cJSON *state, const cJSON *frame) {
    int64_t version = cohort_int(frame, "version", 0);
    const cJSON *lengths = cohort_get(frame, "lengths");
    const cJSON *checksums = cohort_get(frame, "checksums");
    int count = cJSON_GetArraySize(lengths);
    if (!transfer_between(version, cohort_int(state, "version", 0) + 1, MAX_VERSION) ||
        !cJSON_IsArray(lengths) || !cJSON_IsArray(checksums) || !transfer_between(count, 1, MAX_PAGES) ||
        count != cJSON_GetArraySize(checksums)) return;
    for (int page = 0; page < count; ++page) {
        if (!transfer_between(transfer_at(lengths, page, -1), 1, MAX_CHUNKS) ||
            !transfer_between(transfer_at(checksums, page, -1), 0, 65535)) return;
    }
    cJSON *staging = cohort_arr();
    for (int page = 0; page < count; ++page) {
        cohort_add(staging, empty_page((int)transfer_at(lengths, page, 0)));
    }
    cohort_set_int(state, "version", version);
    cohort_set_int(state, "validated", 0);
    cohort_set(state, "lengths", cohort_copy(lengths));
    cohort_set(state, "checksums", cohort_copy(checksums));
    cohort_set(state, "chunks", staging);
}

static void ask_for_missing(const cJSON *state, cJSON *out) {
    const cJSON *pages = cohort_get(state, "chunks");
    unsigned validated = (unsigned)cohort_int(state, "validated", 0);
    int count = cJSON_GetArraySize(pages);
    for (int page = 0; page < count; ++page) {
        if (validated & (1U << page)) continue;
        const cJSON *chunks = cJSON_GetArrayItem(pages, page);
        unsigned missing = 0;
        for (int chunk = 0; chunk < cJSON_GetArraySize(chunks); ++chunk) {
            if (cJSON_IsNull(cJSON_GetArrayItem(chunks, chunk))) missing |= 1U << chunk;
        }
        cJSON *request = transfer_frame("request");
        cohort_set_int(request, "version", cohort_int(state, "version", 0));
        cohort_set_int(request, "page", page);
        cohort_set_int(request, "missing", missing);
        transfer_send(out, cohort_string(state, "publisher"), request);
        return;
    }
}

static void accept_chunk(cJSON *state, const cJSON *frame, cJSON *out) {
    int64_t version = cohort_int(state, "version", 0);
    unsigned validated = (unsigned)cohort_int(state, "validated", 0);
    cJSON *pages = cJSON_GetObjectItemCaseSensitive(state, "chunks");
    int count = cJSON_GetArraySize(pages);
    int64_t page = cohort_int(frame, "page", -1);
    int64_t index = cohort_int(frame, "index", -1);
    int64_t value = cohort_int(frame, "byte", -1);
    if (cohort_int(frame, "version", -1) != version || !transfer_between(page, 0, count - 1) ||
        (validated & (1U << page)) || !transfer_between(value, 0, 255)) return;
    cJSON *chunks = cJSON_GetArrayItem(pages, (int)page);
    int length = cJSON_GetArraySize(chunks);
    if (!transfer_between(index, 0, length - 1) || !cJSON_IsNull(cJSON_GetArrayItem(chunks, (int)index))) return;
    cJSON_ReplaceItemInArray(chunks, (int)index, cJSON_CreateNumber((double)value));
    const cJSON *byte;
    cJSON_ArrayForEach(byte, chunks) {
        if (cJSON_IsNull(byte)) return;
    }
    const cJSON *checksums = cohort_get(state, "checksums");
    bool matches = page_crc(chunks) == transfer_at(checksums, (int)page, -1);
    cJSON *result = cohort_action(matches ? "page-validated" : "page-rejected");
    cohort_set_int(result, "page", page);
    cohort_set_int(result, "version", version);
    cohort_add(out, result);
    if (!matches) {
        cJSON_ReplaceItemInArray(pages, (int)page, empty_page(length));
        return;
    }
    validated |= 1U << page;
    cohort_set_int(state, "validated", validated);
    if (validated == (1U << count) - 1U) {
        cJSON *staged = cohort_action("staged");
        cohort_set_int(staged, "version", version);
        cohort_set_int(staged, "pages", count);
        cohort_add(out, staged);
    }
}

static cJSON *step(cJSON *state, const cJSON *event) {
    cJSON *out = cohort_arr();
    if (cohort_bool(state, "source")) {
        serve(state, event, out);
    } else if (cohort_is(event, "timer")) {
        ask_for_missing(state, out);
    } else if (cohort_is(event, "receive") &&
               strcmp(cohort_string(event, "from"), cohort_string(state, "publisher")) == 0) {
        const cJSON *frame = cohort_get(event, "frame");
        if (transfer_frame_is(frame, "manifest")) accept_manifest(state, frame);
        if (transfer_frame_is(frame, "chunk")) accept_chunk(state, frame, out);
    }
    return out;
}

static cJSON *observe(const cJSON *state) {
    unsigned validated = (unsigned)cohort_int(state, "validated", 0);
    int pages = cJSON_GetArraySize(cohort_get(state, "chunks"));
    cJSON *view = cohort_obj();
    cJSON *accepted = cohort_arr();
    for (int page = 0; page < pages; ++page) {
        if (validated & (1U << page)) cohort_add(accepted, cJSON_CreateNumber(page));
    }
    cohort_set(view, "version", cohort_copy(cohort_get(state, "version")));
    cohort_set(view, "validated", accepted);
    cJSON_AddBoolToObject(view, "staged", pages > 0 && validated == (1U << pages) - 1U);
    return view;
}

const cohort_protocol cohort_paged_dissemination = {"paged-dissemination", init, step, observe};
