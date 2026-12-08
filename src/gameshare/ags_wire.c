#include "ags_wire.h"

#include <string.h>

static int ags_check_len(size_t have, size_t need)
{
    return have >= need && need <= AGS_MAX_PACKET;
}

void ags_put16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v & 0xffu);
    p[1] = (uint8_t)((v >> 8) & 0xffu);
}

void ags_put32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v & 0xffu);
    p[1] = (uint8_t)((v >> 8) & 0xffu);
    p[2] = (uint8_t)((v >> 16) & 0xffu);
    p[3] = (uint8_t)((v >> 24) & 0xffu);
}

void ags_put64(uint8_t *p, uint64_t v)
{
    ags_put32(p, (uint32_t)(v & 0xffffffffu));
    ags_put32(p + 4, (uint32_t)((v >> 32) & 0xffffffffu));
}

uint16_t ags_get16(const uint8_t *p)
{
    return (uint16_t)((uint16_t)p[0] | (uint16_t)((uint16_t)p[1] << 8));
}

uint32_t ags_get32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

uint64_t ags_get64(const uint8_t *p)
{
    return (uint64_t)ags_get32(p) | ((uint64_t)ags_get32(p + 4) << 32);
}

uint32_t ags_crc32(const void *data, size_t len)
{
    uint32_t table[256];
    const uint8_t *p = (const uint8_t *)data;
    uint32_t crc = 0xffffffffu;
    size_t i;
    size_t j;

    for (i = 0; i < 256u; i++) {
        uint32_t c = (uint32_t)i;
        for (j = 0; j < 8u; j++) {
            c = (c & 1u) ? (0xedb88320u ^ (c >> 1)) : (c >> 1);
        }
        table[i] = c;
    }
    for (i = 0; i < len; i++) {
        crc = table[(crc ^ p[i]) & 0xffu] ^ (crc >> 8);
    }
    return ~crc;
}

int ags_id_equal(const uint8_t *a, const uint8_t *b)
{
    return memcmp(a, b, AGS_GAME_ID_LEN) == 0;
}

void ags_id_copy(uint8_t *dst, const uint8_t *src)
{
    memcpy(dst, src, AGS_GAME_ID_LEN);
}

size_t ags_id_hex(char out[AGS_GAME_ID_LEN * 2u + 1u], const uint8_t *id)
{
    static const char digits[] = "0123456789abcdef";
    size_t i;

    for (i = 0; i < AGS_GAME_ID_LEN; i++) {
        out[i * 2u] = digits[id[i] >> 4];
        out[i * 2u + 1u] = digits[id[i] & 0x0fu];
    }
    out[AGS_GAME_ID_LEN * 2u] = '\0';
    return AGS_GAME_ID_LEN * 2u;
}

int ags_id_from_hex(uint8_t id[AGS_GAME_ID_LEN], const char *hex)
{
    static const char digits[] = "0123456789abcdef";
    size_t i;

    if (hex == NULL || strlen(hex) != AGS_GAME_ID_LEN * 2u) {
        return -1;
    }
    for (i = 0; i < AGS_GAME_ID_LEN; i++) {
        int hi = -1;
        int lo = -1;
        int d;
        for (d = 0; d < 16; d++) {
            if (hex[i * 2u] == digits[d]) {
                hi = d;
            }
            if (hex[i * 2u + 1u] == digits[d]) {
                lo = d;
            }
        }
        if (hi < 0 || lo < 0) {
            return -1;
        }
        id[i] = (uint8_t)((hi << 4) | lo);
    }
    return 0;
}

uint8_t *ags_packet_init(uint8_t *buf, size_t cap, uint8_t type, uint64_t sender, uint32_t seq)
{
    if (buf == NULL || cap < AGS_HEADER_LEN) {
        return NULL;
    }
    memset(buf, 0, AGS_HEADER_LEN);
    memcpy(buf, "AGS1", 4);
    buf[4] = AGS_VERSION;
    buf[5] = type;
    ags_put64(buf + 12, sender);
    ags_put32(buf + 20, seq);
    return buf + AGS_HEADER_LEN;
}

void ags_packet_finish(uint8_t *buf, size_t len)
{
    ags_put32(buf + 8, (uint32_t)len);
}

void ags_packet_set_flags(uint8_t *buf, uint16_t flags)
{
    ags_put16(buf + 6, flags);
}

int ags_header_read(const uint8_t *buf, size_t len, ags_header *out)
{
    if (buf == NULL || out == NULL || !ags_check_len(len, AGS_HEADER_LEN)) {
        return -1;
    }
    if (memcmp(buf, "AGS1", 4) != 0 || buf[4] != AGS_VERSION) {
        return -1;
    }
    out->magic[0] = buf[0];
    out->magic[1] = buf[1];
    out->magic[2] = buf[2];
    out->magic[3] = buf[3];
    out->version = buf[4];
    out->type = buf[5];
    out->flags = ags_get16(buf + 6);
    out->length = ags_get32(buf + 8);
    out->sender = ags_get64(buf + 12);
    out->seq = ags_get32(buf + 20);
    if (out->length != len || out->length > AGS_MAX_PACKET) {
        return -1;
    }
    return 0;
}

size_t ags_build_hello(uint8_t *buf, size_t cap, uint64_t sender, uint32_t seq,
                       uint16_t port, uint16_t caps, const char *name)
{
    uint8_t *p = ags_packet_init(buf, cap, AGS_MSG_HELLO, sender, seq);
    size_t len = AGS_HEADER_LEN + AGS_HELLO_PAYLOAD_LEN;

    if (p == NULL || len > cap) {
        return 0;
    }
    memset(p, 0, AGS_HELLO_PAYLOAD_LEN);
    ags_put16(p, port);
    ags_put16(p + 2, caps);
    if (name != NULL) {
        size_t n = strlen(name);
        if (n >= AGS_NAME_LEN) {
            n = AGS_NAME_LEN - 1u;
        }
        memcpy(p + 8, name, n);
    }
    ags_packet_finish(buf, len);
    return len;
}

int ags_parse_hello(const uint8_t *buf, size_t len, ags_header *h,
                    uint16_t *port, uint16_t *caps, char name[AGS_NAME_LEN])
{
    const uint8_t *p;

    if (ags_header_read(buf, len, h) != 0 || h->type != AGS_MSG_HELLO ||
        !ags_check_len(len, AGS_HEADER_LEN + AGS_HELLO_PAYLOAD_LEN)) {
        return -1;
    }
    p = buf + AGS_HEADER_LEN;
    if (port != NULL) {
        *port = ags_get16(p);
    }
    if (caps != NULL) {
        *caps = ags_get16(p + 2);
    }
    if (name != NULL) {
        memcpy(name, p + 8, AGS_NAME_LEN - 1u);
        name[AGS_NAME_LEN - 1u] = '\0';
    }
    return 0;
}

static void ags_game_write(uint8_t *p, const ags_game *g)
{
    memcpy(p, g->id, AGS_GAME_ID_LEN);
    memset(p + AGS_GAME_ID_LEN, 0, AGS_TITLE_LEN);
    if (g->title[0] != '\0') {
        size_t n = strlen(g->title);
        if (n >= AGS_TITLE_LEN) {
            n = AGS_TITLE_LEN - 1u;
        }
        memcpy(p + AGS_GAME_ID_LEN, g->title, n);
    }
    ags_put64(p + AGS_GAME_ID_LEN + AGS_TITLE_LEN, g->size);
    ags_put32(p + AGS_GAME_ID_LEN + AGS_TITLE_LEN + 8u, g->flags);
    ags_put32(p + AGS_GAME_ID_LEN + AGS_TITLE_LEN + 12u, g->chunk_size);
    ags_put32(p + AGS_GAME_ID_LEN + AGS_TITLE_LEN + 16u, g->title_id);
    ags_put32(p + AGS_GAME_ID_LEN + AGS_TITLE_LEN + 20u, g->content_type);
}

static void ags_game_read(const uint8_t *p, ags_game *g)
{
    memcpy(g->id, p, AGS_GAME_ID_LEN);
    memcpy(g->title, p + AGS_GAME_ID_LEN, AGS_TITLE_LEN);
    g->title[AGS_TITLE_LEN - 1u] = '\0';
    g->size = ags_get64(p + AGS_GAME_ID_LEN + AGS_TITLE_LEN);
    g->flags = ags_get32(p + AGS_GAME_ID_LEN + AGS_TITLE_LEN + 8u);
    g->chunk_size = ags_get32(p + AGS_GAME_ID_LEN + AGS_TITLE_LEN + 12u);
    g->title_id = ags_get32(p + AGS_GAME_ID_LEN + AGS_TITLE_LEN + 16u);
    g->content_type = ags_get32(p + AGS_GAME_ID_LEN + AGS_TITLE_LEN + 20u);
}

size_t ags_build_inventory(uint8_t *buf, size_t cap, uint64_t sender, uint32_t seq,
                           uint8_t page, uint8_t pages,
                           const ags_game *games, size_t count)
{
    uint8_t *p = ags_packet_init(buf, cap, AGS_MSG_INVENTORY, sender, seq);
    size_t len;
    size_t i;

    if (p == NULL || count > AGS_INV_MAX) {
        return 0;
    }
    len = AGS_HEADER_LEN + AGS_INV_PAGE_LEN + count * AGS_GAME_REC_LEN;
    if (len > cap || len > AGS_MAX_PACKET) {
        return 0;
    }
    memset(p, 0, AGS_INV_PAGE_LEN);
    p[0] = page;
    p[1] = pages;
    ags_put16(p + 2, (uint16_t)count);
    for (i = 0; i < count; i++) {
        ags_game_write(p + AGS_INV_PAGE_LEN + i * AGS_GAME_REC_LEN, &games[i]);
    }
    ags_packet_finish(buf, len);
    return len;
}

int ags_parse_inventory(const uint8_t *buf, size_t len, ags_header *h,
                        uint8_t *page, uint8_t *pages,
                        ags_game games[AGS_INV_MAX], size_t *count)
{
    const uint8_t *p;
    size_t n;
    size_t i;

    if (ags_header_read(buf, len, h) != 0 || h->type != AGS_MSG_INVENTORY ||
        !ags_check_len(len, AGS_HEADER_LEN + AGS_INV_PAGE_LEN)) {
        return -1;
    }
    p = buf + AGS_HEADER_LEN;
    n = ags_get16(p + 2);
    if (n > AGS_INV_MAX ||
        !ags_check_len(len, AGS_HEADER_LEN + AGS_INV_PAGE_LEN + n * AGS_GAME_REC_LEN)) {
        return -1;
    }
    if (page != NULL) {
        *page = p[0];
    }
    if (pages != NULL) {
        *pages = p[1];
    }
    for (i = 0; i < n; i++) {
        ags_game_read(p + AGS_INV_PAGE_LEN + i * AGS_GAME_REC_LEN, &games[i]);
    }
    if (count != NULL) {
        *count = n;
    }
    return 0;
}

size_t ags_build_bye(uint8_t *buf, size_t cap, uint64_t sender, uint32_t seq)
{
    uint8_t *p = ags_packet_init(buf, cap, AGS_MSG_BYE, sender, seq);

    if (p == NULL) {
        return 0;
    }
    ags_packet_finish(buf, AGS_HEADER_LEN);
    return AGS_HEADER_LEN;
}

size_t ags_build_want(uint8_t *buf, size_t cap, uint64_t sender, uint32_t seq,
                      const uint8_t *id, uint64_t size, uint32_t chunk_size, uint32_t flags)
{
    uint8_t *p = ags_packet_init(buf, cap, AGS_MSG_WANT, sender, seq);
    size_t len = AGS_HEADER_LEN + AGS_WANT_PAYLOAD_LEN;

    if (p == NULL || id == NULL || len > cap) {
        return 0;
    }
    memset(p, 0, AGS_WANT_PAYLOAD_LEN);
    memcpy(p, id, AGS_GAME_ID_LEN);
    ags_put64(p + 16, size);
    ags_put32(p + 24, chunk_size);
    ags_put32(p + 28, flags);
    ags_packet_finish(buf, len);
    return len;
}

int ags_parse_want(const uint8_t *buf, size_t len, ags_header *h, const uint8_t **id,
                   uint64_t *size, uint32_t *chunk_size, uint32_t *flags)
{
    const uint8_t *p;

    if (ags_header_read(buf, len, h) != 0 || h->type != AGS_MSG_WANT ||
        !ags_check_len(len, AGS_HEADER_LEN + AGS_WANT_PAYLOAD_LEN)) {
        return -1;
    }
    p = buf + AGS_HEADER_LEN;
    if (id != NULL) {
        *id = p;
    }
    if (size != NULL) {
        *size = ags_get64(p + 16);
    }
    if (chunk_size != NULL) {
        *chunk_size = ags_get32(p + 24);
    }
    if (flags != NULL) {
        *flags = ags_get32(p + 28);
    }
    return 0;
}

size_t ags_build_have(uint8_t *buf, size_t cap, uint64_t sender, uint32_t seq,
                      const uint8_t *id, uint64_t size, uint32_t chunk_size,
                      const uint8_t *bitmap, uint32_t chunk_count)
{
    uint8_t *p = ags_packet_init(buf, cap, AGS_MSG_HAVE, sender, seq);
    size_t bitmap_len = ((size_t)chunk_count + 7u) / 8u;
    size_t len;

    if (p == NULL || id == NULL || bitmap == NULL) {
        return 0;
    }
    len = AGS_HEADER_LEN + AGS_HAVE_FIXED_LEN + bitmap_len;
    if (len > cap || len > AGS_MAX_PACKET) {
        return 0;
    }
    memset(p, 0, AGS_HAVE_FIXED_LEN);
    memcpy(p, id, AGS_GAME_ID_LEN);
    ags_put64(p + 16, size);
    ags_put32(p + 24, chunk_size);
    ags_put32(p + 28, chunk_count);
    memcpy(p + AGS_HAVE_FIXED_LEN, bitmap, bitmap_len);
    ags_packet_finish(buf, len);
    return len;
}

int ags_parse_have(const uint8_t *buf, size_t len, ags_header *h, const uint8_t **id,
                   uint64_t *size, uint32_t *chunk_size, uint32_t *chunk_count,
                   const uint8_t **bitmap, size_t *bitmap_len)
{
    const uint8_t *p;
    uint32_t count;
    size_t bytes;

    if (ags_header_read(buf, len, h) != 0 || h->type != AGS_MSG_HAVE ||
        !ags_check_len(len, AGS_HEADER_LEN + AGS_HAVE_FIXED_LEN)) {
        return -1;
    }
    p = buf + AGS_HEADER_LEN;
    count = ags_get32(p + 28);
    bytes = ((size_t)count + 7u) / 8u;
    if (!ags_check_len(len, AGS_HEADER_LEN + AGS_HAVE_FIXED_LEN + bytes)) {
        return -1;
    }
    if (id != NULL) {
        *id = p;
    }
    if (size != NULL) {
        *size = ags_get64(p + 16);
    }
    if (chunk_size != NULL) {
        *chunk_size = ags_get32(p + 24);
    }
    if (chunk_count != NULL) {
        *chunk_count = count;
    }
    if (bitmap != NULL) {
        *bitmap = p + AGS_HAVE_FIXED_LEN;
    }
    if (bitmap_len != NULL) {
        *bitmap_len = bytes;
    }
    return 0;
}

size_t ags_build_chunk_req(uint8_t *buf, size_t cap, uint64_t sender, uint32_t seq,
                           const uint8_t *id, uint32_t index)
{
    uint8_t *p = ags_packet_init(buf, cap, AGS_MSG_CHUNK_REQ, sender, seq);
    size_t len = AGS_HEADER_LEN + AGS_CHUNK_REQ_PAYLOAD_LEN;

    if (p == NULL || id == NULL || len > cap) {
        return 0;
    }
    memset(p, 0, AGS_CHUNK_REQ_PAYLOAD_LEN);
    memcpy(p, id, AGS_GAME_ID_LEN);
    ags_put32(p + 16, index);
    ags_packet_finish(buf, len);
    return len;
}

int ags_parse_chunk_req(const uint8_t *buf, size_t len, ags_header *h,
                        const uint8_t **id, uint32_t *index)
{
    const uint8_t *p;

    if (ags_header_read(buf, len, h) != 0 || h->type != AGS_MSG_CHUNK_REQ ||
        !ags_check_len(len, AGS_HEADER_LEN + AGS_CHUNK_REQ_PAYLOAD_LEN)) {
        return -1;
    }
    p = buf + AGS_HEADER_LEN;
    if (id != NULL) {
        *id = p;
    }
    if (index != NULL) {
        *index = ags_get32(p + 16);
    }
    return 0;
}

size_t ags_build_chunk_data(uint8_t *buf, size_t cap, uint64_t sender, uint32_t seq,
                            const uint8_t *id, uint32_t index,
                            const uint8_t *data, size_t data_len)
{
    uint8_t *p = ags_packet_init(buf, cap, AGS_MSG_CHUNK_DATA, sender, seq);
    size_t len = AGS_HEADER_LEN + AGS_CHUNK_DATA_FIXED_LEN + data_len;

    if (p == NULL || id == NULL || (data_len > 0u && data == NULL) || len > cap ||
        len > AGS_MAX_PACKET) {
        return 0;
    }
    memset(p, 0, AGS_CHUNK_DATA_FIXED_LEN);
    memcpy(p, id, AGS_GAME_ID_LEN);
    ags_put32(p + 16, index);
    ags_put32(p + 20, (uint32_t)data_len);
    ags_put32(p + 24, ags_crc32(data, data_len));
    if (data_len > 0u) {
        memcpy(p + AGS_CHUNK_DATA_FIXED_LEN, data, data_len);
    }
    ags_packet_finish(buf, len);
    return len;
}

int ags_parse_chunk_data(const uint8_t *buf, size_t len, ags_header *h,
                         const uint8_t **id, uint32_t *index, const uint8_t **data,
                         size_t *data_len)
{
    const uint8_t *p;
    uint32_t n;

    if (ags_header_read(buf, len, h) != 0 || h->type != AGS_MSG_CHUNK_DATA ||
        !ags_check_len(len, AGS_HEADER_LEN + AGS_CHUNK_DATA_FIXED_LEN)) {
        return -1;
    }
    p = buf + AGS_HEADER_LEN;
    n = ags_get32(p + 20);
    if (!ags_check_len(len, AGS_HEADER_LEN + AGS_CHUNK_DATA_FIXED_LEN + (size_t)n) ||
        ags_get32(p + 24) != ags_crc32(p + AGS_CHUNK_DATA_FIXED_LEN, n)) {
        return -1;
    }
    if (id != NULL) {
        *id = p;
    }
    if (index != NULL) {
        *index = ags_get32(p + 16);
    }
    if (data != NULL) {
        *data = p + AGS_CHUNK_DATA_FIXED_LEN;
    }
    if (data_len != NULL) {
        *data_len = n;
    }
    return 0;
}

size_t ags_build_status(uint8_t *buf, size_t cap, uint64_t sender, uint32_t seq,
                        const uint8_t *id, uint64_t received, uint64_t total,
                        uint32_t chunks_done, uint32_t peers)
{
    uint8_t *p = ags_packet_init(buf, cap, AGS_MSG_STATUS, sender, seq);
    size_t len = AGS_HEADER_LEN + AGS_STATUS_PAYLOAD_LEN;

    if (p == NULL || id == NULL || len > cap) {
        return 0;
    }
    memset(p, 0, AGS_STATUS_PAYLOAD_LEN);
    memcpy(p, id, AGS_GAME_ID_LEN);
    ags_put64(p + 16, received);
    ags_put64(p + 24, total);
    ags_put32(p + 32, chunks_done);
    ags_put32(p + 36, peers);
    ags_packet_finish(buf, len);
    return len;
}

int ags_parse_status(const uint8_t *buf, size_t len, ags_header *h, const uint8_t **id,
                     uint64_t *received, uint64_t *total, uint32_t *chunks_done,
                     uint32_t *peers)
{
    const uint8_t *p;

    if (ags_header_read(buf, len, h) != 0 || h->type != AGS_MSG_STATUS ||
        !ags_check_len(len, AGS_HEADER_LEN + AGS_STATUS_PAYLOAD_LEN)) {
        return -1;
    }
    p = buf + AGS_HEADER_LEN;
    if (id != NULL) {
        *id = p;
    }
    if (received != NULL) {
        *received = ags_get64(p + 16);
    }
    if (total != NULL) {
        *total = ags_get64(p + 24);
    }
    if (chunks_done != NULL) {
        *chunks_done = ags_get32(p + 32);
    }
    if (peers != NULL) {
        *peers = ags_get32(p + 36);
    }
    return 0;
}

size_t ags_build_cancel(uint8_t *buf, size_t cap, uint64_t sender, uint32_t seq,
                        const uint8_t *id, uint32_t reason)
{
    uint8_t *p = ags_packet_init(buf, cap, AGS_MSG_CANCEL, sender, seq);
    size_t len = AGS_HEADER_LEN + AGS_CANCEL_PAYLOAD_LEN;

    if (p == NULL || id == NULL || len > cap) {
        return 0;
    }
    memset(p, 0, AGS_CANCEL_PAYLOAD_LEN);
    memcpy(p, id, AGS_GAME_ID_LEN);
    ags_put32(p + 16, reason);
    ags_packet_finish(buf, len);
    return len;
}

int ags_parse_cancel(const uint8_t *buf, size_t len, ags_header *h, const uint8_t **id,
                     uint32_t *reason)
{
    const uint8_t *p;

    if (ags_header_read(buf, len, h) != 0 || h->type != AGS_MSG_CANCEL ||
        !ags_check_len(len, AGS_HEADER_LEN + AGS_CANCEL_PAYLOAD_LEN)) {
        return -1;
    }
    p = buf + AGS_HEADER_LEN;
    if (id != NULL) {
        *id = p;
    }
    if (reason != NULL) {
        *reason = ags_get32(p + 16);
    }
    return 0;
}

size_t ags_build_cover_req(uint8_t *buf, size_t cap, uint64_t sender, uint32_t seq, uint32_t title_id)
{
    uint8_t *p = ags_packet_init(buf, cap, AGS_MSG_COVER_REQ, sender, seq);
    size_t len = AGS_HEADER_LEN + AGS_COVER_REQ_PAYLOAD_LEN;

    if (p == NULL || len > cap) {
        return 0;
    }
    ags_put32(p, title_id);
    ags_put32(p + 4, 0u);
    ags_packet_finish(buf, len);
    return len;
}

int ags_parse_cover_req(const uint8_t *buf, size_t len, ags_header *h, uint32_t *title_id)
{
    if (ags_header_read(buf, len, h) != 0 || h->type != AGS_MSG_COVER_REQ ||
        !ags_check_len(len, AGS_HEADER_LEN + AGS_COVER_REQ_PAYLOAD_LEN)) {
        return -1;
    }
    *title_id = ags_get32(buf + AGS_HEADER_LEN);
    return 0;
}

size_t ags_build_cover_data(uint8_t *buf, size_t cap, uint64_t sender, uint32_t seq, uint32_t title_id,
                            uint32_t format, const uint8_t *data, size_t data_len)
{
    uint8_t *p = ags_packet_init(buf, cap, AGS_MSG_COVER_DATA, sender, seq);
    size_t len;

    if (format == AGS_COVER_NONE) {
        data_len = 0u;
    }
    len = AGS_HEADER_LEN + AGS_COVER_DATA_FIXED_LEN + data_len;
    if (p == NULL || data_len > AGS_MAX_COVER || len > cap || (data_len > 0u && data == NULL)) {
        return 0;
    }
    ags_put32(p, title_id);
    ags_put32(p + 4, format);
    if (data_len > 0u) {
        memcpy(p + AGS_COVER_DATA_FIXED_LEN, data, data_len);
    }
    ags_packet_finish(buf, len);
    return len;
}

int ags_parse_cover_data(const uint8_t *buf, size_t len, ags_header *h, uint32_t *title_id, uint32_t *format,
                         const uint8_t **data, size_t *data_len)
{
    if (ags_header_read(buf, len, h) != 0 || h->type != AGS_MSG_COVER_DATA ||
        len < AGS_HEADER_LEN + AGS_COVER_DATA_FIXED_LEN || h->length != len ||
        len - AGS_HEADER_LEN - AGS_COVER_DATA_FIXED_LEN > AGS_MAX_COVER) {
        return -1;
    }
    *title_id = ags_get32(buf + AGS_HEADER_LEN);
    *format = ags_get32(buf + AGS_HEADER_LEN + 4);
    *data = buf + AGS_HEADER_LEN + AGS_COVER_DATA_FIXED_LEN;
    *data_len = len - AGS_HEADER_LEN - AGS_COVER_DATA_FIXED_LEN;
    if (*format > AGS_COVER_PNG || (*format == AGS_COVER_NONE) != (*data_len == 0u)) {
        return -1;
    }
    return 0;
}
