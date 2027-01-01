#ifndef LGS_MANIFEST_H
#define LGS_MANIFEST_H

#include "lgs_wire.h"

#define LGS_MAX_FILES 16384u
#define LGS_MAX_PATH 240u
#define LGS_MAX_NAME 42u
#define LGS_ID_SAMPLE 65536u
#define LGS_MANIFEST_FIXED_LEN 32u
#define LGS_MANIFEST_ENTRY_LEN 10u

/* One file of a game. The game's byte stream is all files concatenated in manifest order. */
typedef struct {
    uint32_t path;
    uint16_t path_len;
    uint64_t size;
    uint64_t offset;
    /* For a file in a package's disc (lgs_disc.h), the sector it starts at. */
    uint32_t sector;
} lgs_file;

typedef struct {
    lgs_file *files;
    size_t count;
    size_t cap;
    char *names;
    size_t names_len;
    size_t names_cap;
    uint64_t total;
} lgs_manifest;

/* Reads exactly len bytes of file `index` at `offset`; returns 0 on success. */
typedef int (*lgs_read_fn)(void *ctx, size_t index, uint64_t offset, void *buf, size_t len);

void lgs_manifest_init(lgs_manifest *m);
void lgs_manifest_free(lgs_manifest *m);
int lgs_path_safe(const char *path, size_t len);
int lgs_manifest_add(lgs_manifest *m, const char *path, size_t path_len, uint64_t size);
int lgs_manifest_finish(lgs_manifest *m);
const char *lgs_manifest_path(const lgs_manifest *m, size_t index);
int lgs_manifest_locate(const lgs_manifest *m, uint64_t offset,
                        size_t *index, uint64_t *file_offset);
int lgs_manifest_compute_id(const lgs_manifest *m, lgs_read_fn read, void *ctx,
                            uint8_t id[LGS_GAME_ID_LEN]);
uint32_t lgs_chunk_size_for(uint64_t total);

size_t lgs_manifest_wire_len(const lgs_manifest *m);
size_t lgs_build_manifest(uint8_t *buf, size_t cap, uint64_t sender, uint32_t seq,
                          const uint8_t *id, uint32_t chunk_size, const lgs_manifest *m);
int lgs_parse_manifest(const uint8_t *buf, size_t len, lgs_header *h, const uint8_t **id,
                       uint32_t *chunk_size, lgs_manifest *m);

#endif
