#ifndef AGS_MANIFEST_H
#define AGS_MANIFEST_H

#include "ags_wire.h"

#define AGS_MAX_FILES 16384u
#define AGS_MAX_PATH 240u
#define AGS_MAX_NAME 42u
#define AGS_ID_SAMPLE 65536u
#define AGS_MANIFEST_FIXED_LEN 32u
#define AGS_MANIFEST_ENTRY_LEN 10u

/* One file of a game. The game's byte stream is all files concatenated in manifest order. */
typedef struct {
    uint32_t path;
    uint16_t path_len;
    uint64_t size;
    uint64_t offset;
} ags_file;

typedef struct {
    ags_file *files;
    size_t count;
    size_t cap;
    char *names;
    size_t names_len;
    size_t names_cap;
    uint64_t total;
} ags_manifest;

/* Reads exactly len bytes of file `index` at `offset`; returns 0 on success. */
typedef int (*ags_read_fn)(void *ctx, size_t index, uint64_t offset, void *buf, size_t len);

void ags_manifest_init(ags_manifest *m);
void ags_manifest_free(ags_manifest *m);
int ags_path_safe(const char *path, size_t len);
int ags_manifest_add(ags_manifest *m, const char *path, size_t path_len, uint64_t size);
int ags_manifest_finish(ags_manifest *m);
const char *ags_manifest_path(const ags_manifest *m, size_t index);
int ags_manifest_locate(const ags_manifest *m, uint64_t offset,
                        size_t *index, uint64_t *file_offset);
int ags_manifest_compute_id(const ags_manifest *m, ags_read_fn read, void *ctx,
                            uint8_t id[AGS_GAME_ID_LEN]);
uint32_t ags_chunk_size_for(uint64_t total);

size_t ags_manifest_wire_len(const ags_manifest *m);
size_t ags_build_manifest(uint8_t *buf, size_t cap, uint64_t sender, uint32_t seq,
                          const uint8_t *id, uint32_t chunk_size, const ags_manifest *m);
int ags_parse_manifest(const uint8_t *buf, size_t len, ags_header *h, const uint8_t **id,
                       uint32_t *chunk_size, ags_manifest *m);

#endif
