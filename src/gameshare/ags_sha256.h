#ifndef AGS_SHA256_H
#define AGS_SHA256_H

#include <stddef.h>
#include <stdint.h>

#define AGS_SHA256_LEN 32u

typedef struct {
    uint32_t state[8];
    uint64_t bits;
    uint8_t block[64];
    size_t used;
} ags_sha256;

void ags_sha256_init(ags_sha256 *s);
void ags_sha256_update(ags_sha256 *s, const void *data, size_t len);
void ags_sha256_final(ags_sha256 *s, uint8_t out[AGS_SHA256_LEN]);

#endif
