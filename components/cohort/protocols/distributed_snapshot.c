#include "transfer_values.h"
#include <stdlib.h>

enum { WINDOW = 8, MAX_PEERS = 8, MAX_SEQUENCE = 65535 };

static bool valid_peers(const cJSON *peers, const char *node) {
    if (!cJSON_IsArray(peers) || cJSON_GetArraySize(peers) > MAX_PEERS) return false;
    const cJSON *peer;
    cJSON_ArrayForEach(peer, peers) {
        if (!cJSON_IsString(peer) || strcmp(peer->valuestring, node) == 0) return false;
        for (const cJSON *earlier = peers->child; earlier != peer; earlier = earlier->next) {
            if (transfer_text_is(earlier, peer->valuestring)) return false;
        }
    }
    return true;
}

static cJSON *init(const cJSON *config) {
    const char *node = cohort_string(config, "id");
    const cJSON *incoming = cohort_get(config, "incoming");
    const cJSON *outgoing = cohort_get(config, "outgoing");
    int64_t snapshot = cohort_int(config, "snapshot", 0);
    if (!valid_peers(incoming, node) || !valid_peers(outgoing, node) ||
        !transfer_between(snapshot, 1, MAX_SEQUENCE)) return NULL;
    cJSON *state = cohort_obj(), *tx = cohort_obj(), *lanes = cohort_obj();
    const cJSON *peer;
    cJSON_ArrayForEach(peer, outgoing) cohort_set_int(tx, peer->valuestring, 1);
    cJSON_ArrayForEach(peer, incoming) {
        cJSON *lane = cohort_obj();
        cohort_set_int(lane, "expected", 1);
        cohort_set(lane, "pending", cohort_arr());
        cohort_set(lanes, peer->valuestring, lane);
    }
    cohort_set(state, "outgoing", cohort_copy(outgoing));
    cohort_set(state, "tx", tx);
    cohort_set(state, "lanes", lanes);
    cohort_set(state, "channels", cohort_obj());
    cohort_set(state, "closed", cohort_obj());
    cJSON_AddNullToObject(state, "local");
    cJSON_AddStringToObject(state, "status", "idle");
    cJSON_AddBoolToObject(state, "fifo", !cohort_get(config, "fifo") || cohort_bool(config, "fifo"));
    cohort_set_int(state, "snapshot", snapshot);
    cohort_set_int(state, "sent", 0);
    cohort_set_int(state, "received", 0);
    return state;
}

static bool status_is(const cJSON *state, const char *status) {
    return strcmp(cohort_string(state, "status"), status) == 0;
}

static void send_frame(cJSON *state, cJSON *out, const char *peer, const char *type, const char *field, int64_t value) {
    cJSON *tx = cJSON_GetObjectItemCaseSensitive(state, "tx");
    int64_t sequence = cohort_int(tx, peer, 0);
    cJSON *frame = transfer_frame(type);
    cohort_set_int(frame, "sequence", sequence);
    cohort_set_int(frame, field, value);
    cohort_set_int(tx, peer, sequence + 1);
    transfer_send(out, peer, frame);
}

static void fail(cJSON *state, cJSON *out, const char *reason) {
    cohort_set(state, "status", cJSON_CreateString("failed"));
    cJSON *error = cohort_action("snapshot-error");
    cohort_set_int(error, "snapshot", cohort_int(state, "snapshot", 0));
    cJSON_AddStringToObject(error, "reason", reason);
    cohort_add(out, error);
}

static void capture(cJSON *state, cJSON *out) {
    cJSON *local = cohort_obj();
    cohort_set_int(local, "sent", cohort_int(state, "sent", 0));
    cohort_set_int(local, "received", cohort_int(state, "received", 0));
    cohort_set(state, "local", local);
    cJSON *channels = cJSON_GetObjectItemCaseSensitive(state, "channels");
    const cJSON *peer;
    cJSON_ArrayForEach(peer, cohort_get(state, "lanes")) cohort_set(channels, peer->string, cohort_arr());
    const cJSON *tx = cohort_get(state, "tx");
    const cJSON *outgoing = cohort_get(state, "outgoing");
    cJSON_ArrayForEach(peer, outgoing) {
        if (cohort_int(tx, peer->valuestring, 0) > MAX_SEQUENCE) {
            fail(state, out, "sequence-exhausted");
            return;
        }
    }
    cohort_set(state, "status", cJSON_CreateString("recording"));
    int64_t snapshot = cohort_int(state, "snapshot", 0);
    cJSON_ArrayForEach(peer, outgoing) send_frame(state, out, peer->valuestring, "marker", "snapshot", snapshot);
}

static void complete(cJSON *state, cJSON *out) {
    if (!status_is(state, "recording") || cJSON_GetArraySize(cohort_get(state, "closed")) !=
        cJSON_GetArraySize(cohort_get(state, "lanes"))) return;
    cohort_set(state, "status", cJSON_CreateString("complete"));
    cJSON *result = cohort_action("snapshot");
    cohort_set_int(result, "snapshot", cohort_int(state, "snapshot", 0));
    cohort_set(result, "local", cohort_copy(cohort_get(state, "local")));
    cohort_set(result, "channels", cohort_copy(cohort_get(state, "channels")));
    cohort_add(out, result);
}

static void deliver(cJSON *state, cJSON *out, const char *peer, const cJSON *frame) {
    cJSON *closed = cJSON_GetObjectItemCaseSensitive(state, "closed");
    if (transfer_frame_is(frame, "data")) {
        cohort_set_int(state, "received", cohort_int(state, "received", 0) + 1);
        if (status_is(state, "recording") && !cohort_bool(closed, peer)) {
            cJSON *channels = cJSON_GetObjectItemCaseSensitive(state, "channels");
            cJSON *channel = cJSON_GetObjectItemCaseSensitive(channels, peer);
            if (cJSON_GetArraySize(channel) >= WINDOW) fail(state, out, "capture-full");
            else cohort_add(channel, cohort_copy(cohort_get(frame, "value")));
        }
        return;
    }
    if (cohort_int(frame, "snapshot", 0) != cohort_int(state, "snapshot", 0)) return;
    if (status_is(state, "idle")) capture(state, out);
    if (status_is(state, "recording")) {
        cohort_set(closed, peer, cJSON_CreateTrue());
        complete(state, out);
    }
}

static int queued_index(const cJSON *queue, int64_t sequence) {
    int index = 0;
    const cJSON *entry;
    cJSON_ArrayForEach(entry, queue) {
        if (cohort_int(entry, "sequence", 0) == sequence) return index;
        ++index;
    }
    return -1;
}

static void receive(cJSON *state, cJSON *out, const char *peer, const cJSON *frame) {
    cJSON *lanes = cJSON_GetObjectItemCaseSensitive(state, "lanes");
    cJSON *lane = cJSON_GetObjectItemCaseSensitive(lanes, peer);
    if (!lane) return;
    int64_t sequence = cohort_int(frame, "sequence", 0);
    const char *field = transfer_frame_is(frame, "data") ? "value" :
                        transfer_frame_is(frame, "marker") ? "snapshot" : NULL;
    if (!field || !transfer_between(sequence, 1, MAX_SEQUENCE) ||
        !transfer_between(cohort_int(frame, field, -1), 0, MAX_SEQUENCE)) return;
    if (!cohort_bool(state, "fifo")) {
        deliver(state, out, peer, frame);
        return;
    }
    int64_t expected = cohort_int(lane, "expected", 0);
    if (!transfer_between(sequence, expected, expected + WINDOW)) return;
    cJSON *queue = cJSON_GetObjectItemCaseSensitive(lane, "pending");
    if (queued_index(queue, sequence) < 0) {
        cJSON *queued = transfer_frame(cohort_string(frame, "type"));
        cohort_set_int(queued, "sequence", sequence);
        cohort_set_int(queued, field, cohort_int(frame, field, 0));
        cohort_add(queue, queued);
    }
    int index;
    while ((index = queued_index(queue, expected)) >= 0) {
        cJSON *next = cJSON_DetachItemFromArray(queue, index);
        deliver(state, out, peer, next);
        cJSON_Delete(next);
        cohort_set_int(lane, "expected", ++expected);
    }
}

static cJSON *step(cJSON *state, const cJSON *event) {
    cJSON *out = cohort_arr();
    if (cohort_is(event, "send-data")) {
        const char *peer = cohort_string(event, "to");
        int64_t sequence = cohort_int(cohort_get(state, "tx"), peer, 0);
        int64_t value = cohort_int(event, "value", -1);
        if (transfer_between(sequence, 1, MAX_SEQUENCE) && transfer_between(value, 0, MAX_SEQUENCE)) {
            cohort_set_int(state, "sent", cohort_int(state, "sent", 0) + 1);
            send_frame(state, out, peer, "data", "value", value);
        }
    } else if (cohort_is(event, "start") && status_is(state, "idle")) {
        capture(state, out);
        complete(state, out);
    } else if (cohort_is(event, "receive")) {
        receive(state, out, cohort_string(event, "from"), cohort_get(event, "frame"));
    }
    return out;
}

static int by_peer_name(const void *left, const void *right) {
    return strcmp(*(const char *const *)left, *(const char *const *)right);
}

static cJSON *observe(const cJSON *state) {
    cJSON *view = cohort_obj(), *closed = cohort_arr();
    const char *names[MAX_PEERS];
    int count = 0;
    const cJSON *peer;
    cJSON_ArrayForEach(peer, cohort_get(state, "closed")) names[count++] = peer->string;
    qsort(names, (size_t)count, sizeof(names[0]), by_peer_name);
    for (int i = 0; i < count; ++i) cohort_add(closed, cJSON_CreateString(names[i]));
    cohort_set(view, "status", cohort_copy(cohort_get(state, "status")));
    cohort_set(view, "local", cohort_copy(cohort_get(state, "local")));
    cohort_set(view, "channels", cohort_copy(cohort_get(state, "channels")));
    cohort_set(view, "closed", closed);
    cohort_set(view, "sent", cohort_copy(cohort_get(state, "sent")));
    cohort_set(view, "received", cohort_copy(cohort_get(state, "received")));
    return view;
}

const cohort_protocol cohort_distributed_snapshot = {"distributed-snapshot", init, step, observe};
