#ifndef LGS_TRANSFER_H
#define LGS_TRANSFER_H

#include "lgs_peers.h"

#define LGS_MAX_CHUNKS (1u << 20)
#define LGS_MAX_SOURCES 16u
#define LGS_MAX_INFLIGHT 4u
#define LGS_TRANSFER_TIMEOUT_MS 5000u

enum lgs_chunk_state {
    LGS_CHUNK_MISSING = 0,
    LGS_CHUNK_INFLIGHT = 1,
    LGS_CHUNK_DONE = 2
};

typedef struct {
    uint8_t state;
    uint8_t source;
    uint16_t sources;
    uint32_t start_ms;
} lgs_chunk_slot;

/* A source is one seeder connection, numbered 0..LGS_MAX_SOURCES-1 by the caller. Sources
 * are independent of the peer table so a pruned or reused peer slot cannot be confused. */
typedef struct {
    uint8_t id[LGS_GAME_ID_LEN];
    uint64_t size;
    uint32_t chunk_size;
    uint32_t chunk_count;
    uint32_t done_count;
    uint32_t hint;      /* every chunk below is in flight or done */
    uint32_t low;       /* every chunk below is done */
    uint8_t inflight[LGS_MAX_SOURCES];
    lgs_chunk_slot *chunks;
} lgs_transfer;

void lgs_transfer_init(lgs_transfer *t);
int lgs_transfer_start(lgs_transfer *t, const uint8_t *id, uint64_t size, uint32_t chunk_size);
void lgs_transfer_free(lgs_transfer *t);
void lgs_transfer_add_source(lgs_transfer *t, unsigned source,
                             const uint8_t *bitmap, size_t bitmap_len);
void lgs_transfer_drop_source(lgs_transfer *t, unsigned source);
int lgs_transfer_next(lgs_transfer *t, unsigned source, uint32_t *index);
void lgs_transfer_inflight(lgs_transfer *t, uint32_t index, unsigned source, uint32_t now_ms);
int lgs_transfer_done(lgs_transfer *t, uint32_t index);
int lgs_transfer_timeout(lgs_transfer *t, uint32_t now_ms, unsigned *source, uint32_t *index);
/* Data came from source: its chunks in flight are counted from now, so a slow seeder that keeps sending isn't timed
 * out while it works through them, only one that goes quiet for LGS_TRANSFER_TIMEOUT_MS. */
void lgs_transfer_heard(lgs_transfer *t, unsigned source, uint32_t now_ms);
int lgs_transfer_complete(const lgs_transfer *t);
uint32_t lgs_transfer_chunk_len(const lgs_transfer *t, uint32_t index);
size_t lgs_transfer_bitmap_len(const lgs_transfer *t);

#endif
