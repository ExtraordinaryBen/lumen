#ifndef LGS_SHA256_H
#define LGS_SHA256_H

#include <stddef.h>
#include <stdint.h>

#define LGS_SHA256_LEN 32u

typedef struct {
    uint32_t state[8];
    uint64_t bits;
    uint8_t block[64];
    size_t used;
} lgs_sha256;

void lgs_sha256_init(lgs_sha256 *s);
void lgs_sha256_update(lgs_sha256 *s, const void *data, size_t len);
void lgs_sha256_final(lgs_sha256 *s, uint8_t out[LGS_SHA256_LEN]);

#endif
