#include "ags_transfer.h"

#include "ags_port.h"
#include <string.h>

void ags_transfer_init(ags_transfer *t)
{
    memset(t, 0, sizeof(*t));
}

int ags_transfer_start(ags_transfer *t, const uint8_t *id, uint64_t size, uint32_t chunk_size)
{
    uint64_t count;
    ags_chunk_slot *chunks;

    if (t == NULL || id == NULL || size == 0u || chunk_size == 0u ||
        chunk_size > AGS_MAX_CHUNK_SIZE) {
        return -1;
    }
    count = (size + chunk_size - 1u) / chunk_size;
    if (count > AGS_MAX_CHUNKS) {
        return -1;
    }
    chunks = (ags_chunk_slot *)ags_calloc((size_t)count, sizeof(*chunks));
    if (chunks == NULL) {
        return -1;
    }
    ags_transfer_free(t);
    ags_id_copy(t->id, id);
    t->size = size;
    t->chunk_size = chunk_size;
    t->chunk_count = (uint32_t)count;
    t->chunks = chunks;
    return 0;
}

void ags_transfer_free(ags_transfer *t)
{
    ags_free(t->chunks);
    memset(t, 0, sizeof(*t));
}

void ags_transfer_add_source(ags_transfer *t, unsigned source,
                             const uint8_t *bitmap, size_t bitmap_len)
{
    uint32_t i;

    if (t->chunks == NULL || bitmap == NULL || source >= AGS_MAX_SOURCES) {
        return;
    }
    for (i = 0; i < t->chunk_count && (size_t)i / 8u < bitmap_len; i++) {
        if ((bitmap[i / 8u] & (uint8_t)(1u << (i % 8u))) != 0u) {
            t->chunks[i].sources = (uint16_t)(t->chunks[i].sources | (1u << source));
        }
    }
}

static void ags_transfer_requeue(ags_transfer *t, uint32_t index)
{
    ags_chunk_slot *slot = &t->chunks[index];

    if (t->inflight[slot->source] > 0u) {
        t->inflight[slot->source]--;
    }
    slot->state = AGS_CHUNK_MISSING;
    if (index < t->hint) {
        t->hint = index;
    }
}

/* Forget a source: clear its bits and put its in-flight chunks back in the queue. */
void ags_transfer_drop_source(ags_transfer *t, unsigned source)
{
    uint16_t mask;
    uint32_t i;

    if (t->chunks == NULL || source >= AGS_MAX_SOURCES) {
        return;
    }
    mask = (uint16_t)~(1u << source);
    for (i = 0; i < t->chunk_count; i++) {
        ags_chunk_slot *slot = &t->chunks[i];
        slot->sources = (uint16_t)(slot->sources & mask);
        if (slot->state == AGS_CHUNK_INFLIGHT && slot->source == source) {
            ags_transfer_requeue(t, i);
        }
    }
    t->inflight[source] = 0;
}

/* Lowest missing chunk this source has, while the source has pipeline room. Chunks below
 * `hint` are never missing, so with full seeders this is amortised O(1). */
int ags_transfer_next(ags_transfer *t, unsigned source, uint32_t *index)
{
    uint16_t mask;
    uint32_t i;

    if (t->chunks == NULL || index == NULL || source >= AGS_MAX_SOURCES ||
        t->inflight[source] >= AGS_MAX_INFLIGHT) {
        return -1;
    }
    while (t->hint < t->chunk_count && t->chunks[t->hint].state != AGS_CHUNK_MISSING) {
        t->hint++;
    }
    mask = (uint16_t)(1u << source);
    for (i = t->hint; i < t->chunk_count; i++) {
        const ags_chunk_slot *slot = &t->chunks[i];
        if (slot->state == AGS_CHUNK_MISSING && (slot->sources & mask) != 0u) {
            *index = i;
            return 0;
        }
    }
    return -1;
}

void ags_transfer_inflight(ags_transfer *t, uint32_t index, unsigned source, uint32_t now_ms)
{
    ags_chunk_slot *slot;

    if (t->chunks == NULL || index >= t->chunk_count || source >= AGS_MAX_SOURCES) {
        return;
    }
    slot = &t->chunks[index];
    if (slot->state != AGS_CHUNK_MISSING) {
        return;
    }
    slot->state = AGS_CHUNK_INFLIGHT;
    slot->source = (uint8_t)source;
    slot->start_ms = now_ms;
    t->inflight[source]++;
}

/* Returns 1 when the chunk was newly completed, 0 when it was already done. Data is
 * accepted from any source, including one whose request timed out. */
int ags_transfer_done(ags_transfer *t, uint32_t index)
{
    ags_chunk_slot *slot;

    if (t->chunks == NULL || index >= t->chunk_count) {
        return -1;
    }
    slot = &t->chunks[index];
    if (slot->state == AGS_CHUNK_DONE) {
        return 0;
    }
    if (slot->state == AGS_CHUNK_INFLIGHT && t->inflight[slot->source] > 0u) {
        t->inflight[slot->source]--;
    }
    slot->state = AGS_CHUNK_DONE;
    t->done_count++;
    return 1;
}

void ags_transfer_heard(ags_transfer *t, unsigned source, uint32_t now_ms)
{
    uint32_t i;

    if (t->chunks == NULL || source >= AGS_MAX_SOURCES || t->inflight[source] == 0u) {
        return;
    }
    for (i = t->low; i < t->chunk_count; i++) {
        ags_chunk_slot *slot = &t->chunks[i];
        if (slot->state == AGS_CHUNK_INFLIGHT && slot->source == source) {
            slot->start_ms = now_ms;
        }
    }
}

int ags_transfer_timeout(ags_transfer *t, uint32_t now_ms, unsigned *source, uint32_t *index)
{
    uint32_t i;

    if (t->chunks == NULL || index == NULL) {
        return -1;
    }
    while (t->low < t->chunk_count && t->chunks[t->low].state == AGS_CHUNK_DONE) {
        t->low++;
    }
    for (i = t->low; i < t->chunk_count; i++) {
        ags_chunk_slot *slot = &t->chunks[i];

        if (slot->state != AGS_CHUNK_INFLIGHT ||
            (uint32_t)(now_ms - slot->start_ms) <= AGS_TRANSFER_TIMEOUT_MS) {
            continue;
        }
        if (source != NULL) {
            *source = slot->source;
        }
        *index = i;
        ags_transfer_requeue(t, i);
        return 0;
    }
    return -1;
}

int ags_transfer_complete(const ags_transfer *t)
{
    return t->chunks != NULL && t->done_count == t->chunk_count;
}

uint32_t ags_transfer_chunk_len(const ags_transfer *t, uint32_t index)
{
    uint64_t offset = (uint64_t)index * t->chunk_size;

    if (index >= t->chunk_count) {
        return 0;
    }
    return t->size - offset < t->chunk_size ? (uint32_t)(t->size - offset) : t->chunk_size;
}

size_t ags_transfer_bitmap_len(const ags_transfer *t)
{
    return ((size_t)t->chunk_count + 7u) / 8u;
}
