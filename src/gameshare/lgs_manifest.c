#include "lgs_manifest.h"
#include "lgs_sha256.h"

#include "lgs_port.h"
#include <string.h>

void lgs_manifest_init(lgs_manifest *m)
{
    memset(m, 0, sizeof(*m));
}

void lgs_manifest_free(lgs_manifest *m)
{
    lgs_free(m->files);
    lgs_free(m->names);
    memset(m, 0, sizeof(*m));
}

/* Relative, '/'-separated, FATX-compatible: no empty, "." or ".." components, no drive or
 * backslash, printable ASCII only, components no longer than LGS_MAX_NAME. */
int lgs_path_safe(const char *path, size_t len)
{
    size_t i;
    size_t start = 0;

    if (path == NULL || len == 0u || len > LGS_MAX_PATH) {
        return 0;
    }
    for (i = 0; i <= len; i++) {
        size_t n;

        if (i < len && path[i] != '/') {
            unsigned char c = (unsigned char)path[i];
            if (c < 0x20u || c > 0x7eu || c == '\\' || c == ':' || c == '*' || c == '?' ||
                c == '"' || c == '<' || c == '>' || c == '|') {
                return 0;
            }
            continue;
        }
        n = i - start;
        if (n == 0u || n > LGS_MAX_NAME ||
            (n == 1u && path[start] == '.') ||
            (n == 2u && path[start] == '.' && path[start + 1u] == '.')) {
            return 0;
        }
        start = i + 1u;
    }
    return 1;
}

int lgs_manifest_add(lgs_manifest *m, const char *path, size_t path_len, uint64_t size)
{
    lgs_file *f;

    if (!lgs_path_safe(path, path_len) || m->count >= LGS_MAX_FILES) {
        return -1;
    }
    if (m->count == m->cap) {
        size_t cap = m->cap == 0u ? 64u : m->cap * 2u;
        lgs_file *files = (lgs_file *)lgs_realloc(m->files, cap * sizeof(*files));
        if (files == NULL) {
            return -1;
        }
        m->files = files;
        m->cap = cap;
    }
    if (m->names_len + path_len + 1u > m->names_cap) {
        size_t cap = m->names_cap == 0u ? 4096u : m->names_cap;
        char *names;
        while (m->names_len + path_len + 1u > cap) {
            cap *= 2u;
        }
        names = (char *)lgs_realloc(m->names, cap);
        if (names == NULL) {
            return -1;
        }
        m->names = names;
        m->names_cap = cap;
    }
    f = &m->files[m->count++];
    f->path = (uint32_t)m->names_len;
    f->path_len = (uint16_t)path_len;
    f->size = size;
    f->offset = 0;
    f->sector = 0;
    memcpy(m->names + m->names_len, path, path_len);
    m->names[m->names_len + path_len] = '\0';
    m->names_len += path_len + 1u;
    return 0;
}

const char *lgs_manifest_path(const lgs_manifest *m, size_t index)
{
    return m->names + m->files[index].path;
}

static int lgs_fold(int c)
{
    return c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : c;
}

/* Canonical order: ASCII case-folded bytes. FATX is case-insensitive, so paths that differ
 * only by case are duplicates. */
static int lgs_path_cmp(const lgs_manifest *m, const lgs_file *a, const lgs_file *b)
{
    const char *pa = m->names + a->path;
    const char *pb = m->names + b->path;
    size_t i;

    for (i = 0;; i++) {
        int ca = lgs_fold((unsigned char)pa[i]);
        int cb = lgs_fold((unsigned char)pb[i]);
        if (ca != cb || ca == 0) {
            return ca - cb;
        }
    }
}

int lgs_manifest_finish(lgs_manifest *m)
{
    lgs_file *tmp;
    size_t width;
    size_t i;
    uint64_t offset = 0;

    if (m->count == 0u) {
        return -1;
    }
    tmp = (lgs_file *)lgs_malloc(m->count * sizeof(*tmp));
    if (tmp == NULL) {
        return -1;
    }
    for (width = 1; width < m->count; width *= 2u) {
        for (i = 0; i < m->count; i += width * 2u) {
            size_t lo = i;
            size_t mid = i + width < m->count ? i + width : m->count;
            size_t hi = i + width * 2u < m->count ? i + width * 2u : m->count;
            size_t a = lo;
            size_t b = mid;
            size_t k = lo;
            while (a < mid && b < hi) {
                tmp[k++] = lgs_path_cmp(m, &m->files[b], &m->files[a]) < 0 ?
                           m->files[b++] : m->files[a++];
            }
            while (a < mid) {
                tmp[k++] = m->files[a++];
            }
            while (b < hi) {
                tmp[k++] = m->files[b++];
            }
        }
        memcpy(m->files, tmp, m->count * sizeof(*tmp));
    }
    lgs_free(tmp);
    for (i = 0; i < m->count; i++) {
        if (i > 0u && lgs_path_cmp(m, &m->files[i - 1u], &m->files[i]) == 0) {
            return -1;
        }
        if (m->files[i].size > UINT64_MAX - offset) {
            return -1;
        }
        m->files[i].offset = offset;
        offset += m->files[i].size;
    }
    m->total = offset;
    return 0;
}

int lgs_manifest_locate(const lgs_manifest *m, uint64_t offset,
                        size_t *index, uint64_t *file_offset)
{
    size_t lo = 0;
    size_t hi = m->count;

    if (offset >= m->total) {
        return -1;
    }
    /* First file whose end is past offset; zero-length files are skipped naturally. */
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2u;
        if (m->files[mid].offset + m->files[mid].size > offset) {
            hi = mid;
        } else {
            lo = mid + 1u;
        }
    }
    *index = lo;
    *file_offset = offset - m->files[lo].offset;
    return 0;
}

/* id = SHA-256("LGSID2" | file list | first and last LGS_ID_SAMPLE bytes of each file)[0:16].
 * Cheap enough for the console (a few MB read per game) and distinguishes builds whose
 * file names and sizes match. The CRC32 per chunk covers transport corruption. */
int lgs_manifest_compute_id(const lgs_manifest *m, lgs_read_fn read, void *ctx,
                            uint8_t id[LGS_GAME_ID_LEN])
{
    lgs_sha256 sha;
    uint8_t digest[LGS_SHA256_LEN];
    uint8_t tmp[8];
    uint8_t *buf;
    size_t i;

    buf = (uint8_t *)lgs_malloc(LGS_ID_SAMPLE);
    if (buf == NULL) {
        return -1;
    }
    lgs_sha256_init(&sha);
    lgs_sha256_update(&sha, "LGSID2", 6u);
    lgs_put32(tmp, (uint32_t)m->count);
    lgs_sha256_update(&sha, tmp, 4u);
    for (i = 0; i < m->count; i++) {
        const lgs_file *f = &m->files[i];
        lgs_put16(tmp, f->path_len);
        lgs_sha256_update(&sha, tmp, 2u);
        lgs_sha256_update(&sha, m->names + f->path, f->path_len);
        lgs_put64(tmp, f->size);
        lgs_sha256_update(&sha, tmp, 8u);
    }
    for (i = 0; i < m->count; i++) {
        uint64_t size = m->files[i].size;
        size_t head = size < LGS_ID_SAMPLE ? (size_t)size : LGS_ID_SAMPLE;
        size_t tail = size - head < LGS_ID_SAMPLE ? (size_t)(size - head) : LGS_ID_SAMPLE;

        if (head > 0u) {
            if (read(ctx, i, 0u, buf, head) != 0) {
                lgs_free(buf);
                return -1;
            }
            lgs_sha256_update(&sha, buf, head);
        }
        if (tail > 0u) {
            if (read(ctx, i, size - tail, buf, tail) != 0) {
                lgs_free(buf);
                return -1;
            }
            lgs_sha256_update(&sha, buf, tail);
        }
    }
    lgs_free(buf);
    lgs_sha256_final(&sha, digest);
    memcpy(id, digest, LGS_GAME_ID_LEN);
    return 0;
}

/* Smallest power-of-two chunk >= LGS_MIN_CHUNK_SIZE that keeps the count at or below
 * LGS_TARGET_CHUNKS; capped at LGS_MAX_CHUNK_SIZE so a CHUNK_DATA frame fits. */
uint32_t lgs_chunk_size_for(uint64_t total)
{
    uint32_t size = LGS_MIN_CHUNK_SIZE;

    while (size < LGS_MAX_CHUNK_SIZE && (total + size - 1u) / size > LGS_TARGET_CHUNKS) {
        size *= 2u;
    }
    return size;
}

size_t lgs_manifest_wire_len(const lgs_manifest *m)
{
    size_t len = LGS_HEADER_LEN + LGS_MANIFEST_FIXED_LEN;
    size_t i;

    for (i = 0; i < m->count; i++) {
        len += LGS_MANIFEST_ENTRY_LEN + m->files[i].path_len;
    }
    return len;
}

size_t lgs_build_manifest(uint8_t *buf, size_t cap, uint64_t sender, uint32_t seq,
                          const uint8_t *id, uint32_t chunk_size, const lgs_manifest *m)
{
    uint8_t *p = lgs_packet_init(buf, cap, LGS_MSG_MANIFEST, sender, seq);
    size_t len = lgs_manifest_wire_len(m);
    size_t i;

    if (p == NULL || id == NULL || len > cap || len > LGS_MAX_PACKET) {
        return 0;
    }
    memcpy(p, id, LGS_GAME_ID_LEN);
    lgs_put64(p + 16, m->total);
    lgs_put32(p + 24, chunk_size);
    lgs_put32(p + 28, (uint32_t)m->count);
    p += LGS_MANIFEST_FIXED_LEN;
    for (i = 0; i < m->count; i++) {
        const lgs_file *f = &m->files[i];
        lgs_put64(p, f->size);
        lgs_put16(p + 8, f->path_len);
        memcpy(p + LGS_MANIFEST_ENTRY_LEN, m->names + f->path, f->path_len);
        p += LGS_MANIFEST_ENTRY_LEN + f->path_len;
    }
    lgs_packet_finish(buf, len);
    return len;
}

/* Fills an initialised, empty manifest. Paths are validated and the declared total must
 * match the sum of file sizes. */
int lgs_parse_manifest(const uint8_t *buf, size_t len, lgs_header *h, const uint8_t **id,
                       uint32_t *chunk_size, lgs_manifest *m)
{
    const uint8_t *p;
    const uint8_t *end = buf + len;
    uint64_t total;
    uint32_t count;
    uint32_t i;

    if (lgs_header_read(buf, len, h) != 0 || h->type != LGS_MSG_MANIFEST ||
        len < LGS_HEADER_LEN + LGS_MANIFEST_FIXED_LEN) {
        return -1;
    }
    p = buf + LGS_HEADER_LEN;
    total = lgs_get64(p + 16);
    count = lgs_get32(p + 28);
    if (count == 0u || count > LGS_MAX_FILES) {
        return -1;
    }
    if (id != NULL) {
        *id = p;
    }
    if (chunk_size != NULL) {
        *chunk_size = lgs_get32(p + 24);
    }
    p += LGS_MANIFEST_FIXED_LEN;
    for (i = 0; i < count; i++) {
        uint64_t size;
        uint16_t path_len;

        if ((size_t)(end - p) < LGS_MANIFEST_ENTRY_LEN) {
            lgs_manifest_free(m);
            return -1;
        }
        size = lgs_get64(p);
        path_len = lgs_get16(p + 8);
        p += LGS_MANIFEST_ENTRY_LEN;
        if ((size_t)(end - p) < path_len ||
            lgs_manifest_add(m, (const char *)p, path_len, size) != 0) {
            lgs_manifest_free(m);
            return -1;
        }
        p += path_len;
    }
    if (p != end || lgs_manifest_finish(m) != 0 || m->total != total) {
        lgs_manifest_free(m);
        return -1;
    }
    return 0;
}
