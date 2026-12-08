#ifndef AGS_TRANSFER_H
#define AGS_TRANSFER_H

#include "ags_peers.h"

#define AGS_MAX_CHUNKS (1u << 20)
#define AGS_MAX_SOURCES 16u
#define AGS_MAX_INFLIGHT 4u
#define AGS_TRANSFER_TIMEOUT_MS 5000u

enum ags_chunk_state {
    AGS_CHUNK_MISSING = 0,
    AGS_CHUNK_INFLIGHT = 1,
    AGS_CHUNK_DONE = 2
};

typedef struct {
    uint8_t state;
    uint8_t source;
    uint16_t sources;
    uint32_t start_ms;
} ags_chunk_slot;

/* A source is one seeder connection, numbered 0..AGS_MAX_SOURCES-1 by the caller. Sources
 * are independent of the peer table so a pruned or reused peer slot cannot be confused. */
typedef struct {
    uint8_t id[AGS_GAME_ID_LEN];
    uint64_t size;
    uint32_t chunk_size;
    uint32_t chunk_count;
    uint32_t done_count;
    uint32_t hint;      /* every chunk below is in flight or done */
    uint32_t low;       /* every chunk below is done */
    uint8_t inflight[AGS_MAX_SOURCES];
    ags_chunk_slot *chunks;
} ags_transfer;

void ags_transfer_init(ags_transfer *t);
int ags_transfer_start(ags_transfer *t, const uint8_t *id, uint64_t size, uint32_t chunk_size);
void ags_transfer_free(ags_transfer *t);
void ags_transfer_add_source(ags_transfer *t, unsigned source,
                             const uint8_t *bitmap, size_t bitmap_len);
void ags_transfer_drop_source(ags_transfer *t, unsigned source);
int ags_transfer_next(ags_transfer *t, unsigned source, uint32_t *index);
void ags_transfer_inflight(ags_transfer *t, uint32_t index, unsigned source, uint32_t now_ms);
int ags_transfer_done(ags_transfer *t, uint32_t index);
int ags_transfer_timeout(ags_transfer *t, uint32_t now_ms, unsigned *source, uint32_t *index);
/* Data came from source: its chunks in flight are counted from now, so a slow seeder that keeps sending isn't timed
 * out while it works through them, only one that goes quiet for AGS_TRANSFER_TIMEOUT_MS. */
void ags_transfer_heard(ags_transfer *t, unsigned source, uint32_t now_ms);
int ags_transfer_complete(const ags_transfer *t);
uint32_t ags_transfer_chunk_len(const ags_transfer *t, uint32_t index);
size_t ags_transfer_bitmap_len(const ags_transfer *t);

#endif
