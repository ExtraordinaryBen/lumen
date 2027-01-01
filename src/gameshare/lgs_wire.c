#include "lgs_wire.h"

#include <string.h>

static int lgs_check_len(size_t have, size_t need)
{
    return have >= need && need <= LGS_MAX_PACKET;
}

void lgs_put16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v & 0xffu);
    p[1] = (uint8_t)((v >> 8) & 0xffu);
}

void lgs_put32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v & 0xffu);
    p[1] = (uint8_t)((v >> 8) & 0xffu);
    p[2] = (uint8_t)((v >> 16) & 0xffu);
    p[3] = (uint8_t)((v >> 24) & 0xffu);
}

void lgs_put64(uint8_t *p, uint64_t v)
{
    lgs_put32(p, (uint32_t)(v & 0xffffffffu));
    lgs_put32(p + 4, (uint32_t)((v >> 32) & 0xffffffffu));
}

uint16_t lgs_get16(const uint8_t *p)
{
    return (uint16_t)((uint16_t)p[0] | (uint16_t)((uint16_t)p[1] << 8));
}

uint32_t lgs_get32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

uint64_t lgs_get64(const uint8_t *p)
{
    return (uint64_t)lgs_get32(p) | ((uint64_t)lgs_get32(p + 4) << 32);
}

uint32_t lgs_crc32(const void *data, size_t len)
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

int lgs_id_equal(const uint8_t *a, const uint8_t *b)
{
    return memcmp(a, b, LGS_GAME_ID_LEN) == 0;
}

void lgs_id_copy(uint8_t *dst, const uint8_t *src)
{
    memcpy(dst, src, LGS_GAME_ID_LEN);
}

size_t lgs_id_hex(char out[LGS_GAME_ID_LEN * 2u + 1u], const uint8_t *id)
{
    static const char digits[] = "0123456789abcdef";
    size_t i;

    for (i = 0; i < LGS_GAME_ID_LEN; i++) {
        out[i * 2u] = digits[id[i] >> 4];
        out[i * 2u + 1u] = digits[id[i] & 0x0fu];
    }
    out[LGS_GAME_ID_LEN * 2u] = '\0';
    return LGS_GAME_ID_LEN * 2u;
}

int lgs_id_from_hex(uint8_t id[LGS_GAME_ID_LEN], const char *hex)
{
    static const char digits[] = "0123456789abcdef";
    size_t i;

    if (hex == NULL || strlen(hex) != LGS_GAME_ID_LEN * 2u) {
        return -1;
    }
    for (i = 0; i < LGS_GAME_ID_LEN; i++) {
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

uint8_t *lgs_packet_init(uint8_t *buf, size_t cap, uint8_t type, uint64_t sender, uint32_t seq)
{
    if (buf == NULL || cap < LGS_HEADER_LEN) {
        return NULL;
    }
    memset(buf, 0, LGS_HEADER_LEN);
    memcpy(buf, "LGS1", 4);
    buf[4] = LGS_VERSION;
    buf[5] = type;
    lgs_put64(buf + 12, sender);
    lgs_put32(buf + 20, seq);
    return buf + LGS_HEADER_LEN;
}

void lgs_packet_finish(uint8_t *buf, size_t len)
{
    lgs_put32(buf + 8, (uint32_t)len);
}

void lgs_packet_set_flags(uint8_t *buf, uint16_t flags)
{
    lgs_put16(buf + 6, flags);
}

int lgs_header_read(const uint8_t *buf, size_t len, lgs_header *out)
{
    if (buf == NULL || out == NULL || !lgs_check_len(len, LGS_HEADER_LEN)) {
        return -1;
    }
    if (memcmp(buf, "LGS1", 4) != 0 || buf[4] != LGS_VERSION) {
        return -1;
    }
    out->magic[0] = buf[0];
    out->magic[1] = buf[1];
    out->magic[2] = buf[2];
    out->magic[3] = buf[3];
    out->version = buf[4];
    out->type = buf[5];
    out->flags = lgs_get16(buf + 6);
    out->length = lgs_get32(buf + 8);
    out->sender = lgs_get64(buf + 12);
    out->seq = lgs_get32(buf + 20);
    if (out->length != len || out->length > LGS_MAX_PACKET) {
        return -1;
    }
    return 0;
}

size_t lgs_build_hello(uint8_t *buf, size_t cap, uint64_t sender, uint32_t seq,
                       uint16_t port, uint16_t caps, uint16_t system, const char *name)
{
    uint8_t *p = lgs_packet_init(buf, cap, LGS_MSG_HELLO, sender, seq);
    size_t len = LGS_HEADER_LEN + LGS_HELLO_PAYLOAD_LEN;

    if (p == NULL || len > cap) {
        return 0;
    }
    memset(p, 0, LGS_HELLO_PAYLOAD_LEN);
    lgs_put16(p, port);
    lgs_put16(p + 2, caps);
    lgs_put16(p + 4, system);
    if (name != NULL) {
        size_t n = strlen(name);
        if (n >= LGS_NAME_LEN) {
            n = LGS_NAME_LEN - 1u;
        }
        memcpy(p + 8, name, n);
    }
    lgs_packet_finish(buf, len);
    return len;
}

int lgs_parse_hello(const uint8_t *buf, size_t len, lgs_header *h,
                    uint16_t *port, uint16_t *caps, uint16_t *system, char name[LGS_NAME_LEN])
{
    const uint8_t *p;

    if (lgs_header_read(buf, len, h) != 0 || h->type != LGS_MSG_HELLO ||
        !lgs_check_len(len, LGS_HEADER_LEN + LGS_HELLO_PAYLOAD_LEN)) {
        return -1;
    }
    p = buf + LGS_HEADER_LEN;
    if (port != NULL) {
        *port = lgs_get16(p);
    }
    if (caps != NULL) {
        *caps = lgs_get16(p + 2);
    }
    if (system != NULL) {
        *system = lgs_get16(p + 4);
    }
    if (name != NULL) {
        memcpy(name, p + 8, LGS_NAME_LEN - 1u);
        name[LGS_NAME_LEN - 1u] = '\0';
    }
    return 0;
}

int lgs_game_for(const lgs_game *game, uint16_t system)
{
    return system != LGS_SYSTEM_XBOX || (game->flags & (LGS_GAME_XBE | LGS_GAME_CONTENT)) == LGS_GAME_XBE;
}

int lgs_game_listed(const lgs_game *game, uint16_t system)
{
    return lgs_game_for(game, system) && (system == LGS_SYSTEM_XBOX || (game->flags & LGS_GAME_BOXED) == 0u);
}

static void lgs_game_write(uint8_t *p, const lgs_game *g)
{
    memcpy(p, g->id, LGS_GAME_ID_LEN);
    memset(p + LGS_GAME_ID_LEN, 0, LGS_TITLE_LEN);
    if (g->title[0] != '\0') {
        size_t n = strlen(g->title);
        if (n >= LGS_TITLE_LEN) {
            n = LGS_TITLE_LEN - 1u;
        }
        memcpy(p + LGS_GAME_ID_LEN, g->title, n);
    }
    lgs_put64(p + LGS_GAME_ID_LEN + LGS_TITLE_LEN, g->size);
    lgs_put32(p + LGS_GAME_ID_LEN + LGS_TITLE_LEN + 8u, g->flags);
    lgs_put32(p + LGS_GAME_ID_LEN + LGS_TITLE_LEN + 12u, g->chunk_size);
    lgs_put32(p + LGS_GAME_ID_LEN + LGS_TITLE_LEN + 16u, g->title_id);
    lgs_put32(p + LGS_GAME_ID_LEN + LGS_TITLE_LEN + 20u, g->content_type);
}

static void lgs_game_read(const uint8_t *p, lgs_game *g)
{
    memcpy(g->id, p, LGS_GAME_ID_LEN);
    memcpy(g->title, p + LGS_GAME_ID_LEN, LGS_TITLE_LEN);
    g->title[LGS_TITLE_LEN - 1u] = '\0';
    g->size = lgs_get64(p + LGS_GAME_ID_LEN + LGS_TITLE_LEN);
    g->flags = lgs_get32(p + LGS_GAME_ID_LEN + LGS_TITLE_LEN + 8u);
    g->chunk_size = lgs_get32(p + LGS_GAME_ID_LEN + LGS_TITLE_LEN + 12u);
    g->title_id = lgs_get32(p + LGS_GAME_ID_LEN + LGS_TITLE_LEN + 16u);
    g->content_type = lgs_get32(p + LGS_GAME_ID_LEN + LGS_TITLE_LEN + 20u);
}

size_t lgs_build_inventory(uint8_t *buf, size_t cap, uint64_t sender, uint32_t seq,
                           uint8_t page, uint8_t pages,
                           const lgs_game *games, size_t count)
{
    uint8_t *p = lgs_packet_init(buf, cap, LGS_MSG_INVENTORY, sender, seq);
    size_t len;
    size_t i;

    if (p == NULL || count > LGS_INV_MAX) {
        return 0;
    }
    len = LGS_HEADER_LEN + LGS_INV_PAGE_LEN + count * LGS_GAME_REC_LEN;
    if (len > cap || len > LGS_MAX_PACKET) {
        return 0;
    }
    memset(p, 0, LGS_INV_PAGE_LEN);
    p[0] = page;
    p[1] = pages;
    lgs_put16(p + 2, (uint16_t)count);
    for (i = 0; i < count; i++) {
        lgs_game_write(p + LGS_INV_PAGE_LEN + i * LGS_GAME_REC_LEN, &games[i]);
    }
    lgs_packet_finish(buf, len);
    return len;
}

int lgs_parse_inventory(const uint8_t *buf, size_t len, lgs_header *h,
                        uint8_t *page, uint8_t *pages,
                        lgs_game games[LGS_INV_MAX], size_t *count)
{
    const uint8_t *p;
    size_t n;
    size_t i;

    if (lgs_header_read(buf, len, h) != 0 || h->type != LGS_MSG_INVENTORY ||
        !lgs_check_len(len, LGS_HEADER_LEN + LGS_INV_PAGE_LEN)) {
        return -1;
    }
    p = buf + LGS_HEADER_LEN;
    n = lgs_get16(p + 2);
    if (n > LGS_INV_MAX ||
        !lgs_check_len(len, LGS_HEADER_LEN + LGS_INV_PAGE_LEN + n * LGS_GAME_REC_LEN)) {
        return -1;
    }
    if (page != NULL) {
        *page = p[0];
    }
    if (pages != NULL) {
        *pages = p[1];
    }
    for (i = 0; i < n; i++) {
        lgs_game_read(p + LGS_INV_PAGE_LEN + i * LGS_GAME_REC_LEN, &games[i]);
    }
    if (count != NULL) {
        *count = n;
    }
    return 0;
}

size_t lgs_build_bye(uint8_t *buf, size_t cap, uint64_t sender, uint32_t seq)
{
    uint8_t *p = lgs_packet_init(buf, cap, LGS_MSG_BYE, sender, seq);

    if (p == NULL) {
        return 0;
    }
    lgs_packet_finish(buf, LGS_HEADER_LEN);
    return LGS_HEADER_LEN;
}

size_t lgs_build_want(uint8_t *buf, size_t cap, uint64_t sender, uint32_t seq,
                      const uint8_t *id, uint64_t size, uint32_t chunk_size, uint32_t flags)
{
    uint8_t *p = lgs_packet_init(buf, cap, LGS_MSG_WANT, sender, seq);
    size_t len = LGS_HEADER_LEN + LGS_WANT_PAYLOAD_LEN;

    if (p == NULL || id == NULL || len > cap) {
        return 0;
    }
    memset(p, 0, LGS_WANT_PAYLOAD_LEN);
    memcpy(p, id, LGS_GAME_ID_LEN);
    lgs_put64(p + 16, size);
    lgs_put32(p + 24, chunk_size);
    lgs_put32(p + 28, flags);
    lgs_packet_finish(buf, len);
    return len;
}

int lgs_parse_want(const uint8_t *buf, size_t len, lgs_header *h, const uint8_t **id,
                   uint64_t *size, uint32_t *chunk_size, uint32_t *flags)
{
    const uint8_t *p;

    if (lgs_header_read(buf, len, h) != 0 || h->type != LGS_MSG_WANT ||
        !lgs_check_len(len, LGS_HEADER_LEN + LGS_WANT_PAYLOAD_LEN)) {
        return -1;
    }
    p = buf + LGS_HEADER_LEN;
    if (id != NULL) {
        *id = p;
    }
    if (size != NULL) {
        *size = lgs_get64(p + 16);
    }
    if (chunk_size != NULL) {
        *chunk_size = lgs_get32(p + 24);
    }
    if (flags != NULL) {
        *flags = lgs_get32(p + 28);
    }
    return 0;
}

size_t lgs_build_have(uint8_t *buf, size_t cap, uint64_t sender, uint32_t seq,
                      const uint8_t *id, uint64_t size, uint32_t chunk_size,
                      const uint8_t *bitmap, uint32_t chunk_count)
{
    uint8_t *p = lgs_packet_init(buf, cap, LGS_MSG_HAVE, sender, seq);
    size_t bitmap_len = ((size_t)chunk_count + 7u) / 8u;
    size_t len;

    if (p == NULL || id == NULL || bitmap == NULL) {
        return 0;
    }
    len = LGS_HEADER_LEN + LGS_HAVE_FIXED_LEN + bitmap_len;
    if (len > cap || len > LGS_MAX_PACKET) {
        return 0;
    }
    memset(p, 0, LGS_HAVE_FIXED_LEN);
    memcpy(p, id, LGS_GAME_ID_LEN);
    lgs_put64(p + 16, size);
    lgs_put32(p + 24, chunk_size);
    lgs_put32(p + 28, chunk_count);
    memcpy(p + LGS_HAVE_FIXED_LEN, bitmap, bitmap_len);
    lgs_packet_finish(buf, len);
    return len;
}

int lgs_parse_have(const uint8_t *buf, size_t len, lgs_header *h, const uint8_t **id,
                   uint64_t *size, uint32_t *chunk_size, uint32_t *chunk_count,
                   const uint8_t **bitmap, size_t *bitmap_len)
{
    const uint8_t *p;
    uint32_t count;
    size_t bytes;

    if (lgs_header_read(buf, len, h) != 0 || h->type != LGS_MSG_HAVE ||
        !lgs_check_len(len, LGS_HEADER_LEN + LGS_HAVE_FIXED_LEN)) {
        return -1;
    }
    p = buf + LGS_HEADER_LEN;
    count = lgs_get32(p + 28);
    bytes = ((size_t)count + 7u) / 8u;
    if (!lgs_check_len(len, LGS_HEADER_LEN + LGS_HAVE_FIXED_LEN + bytes)) {
        return -1;
    }
    if (id != NULL) {
        *id = p;
    }
    if (size != NULL) {
        *size = lgs_get64(p + 16);
    }
    if (chunk_size != NULL) {
        *chunk_size = lgs_get32(p + 24);
    }
    if (chunk_count != NULL) {
        *chunk_count = count;
    }
    if (bitmap != NULL) {
        *bitmap = p + LGS_HAVE_FIXED_LEN;
    }
    if (bitmap_len != NULL) {
        *bitmap_len = bytes;
    }
    return 0;
}

size_t lgs_build_chunk_req(uint8_t *buf, size_t cap, uint64_t sender, uint32_t seq,
                           const uint8_t *id, uint32_t index)
{
    uint8_t *p = lgs_packet_init(buf, cap, LGS_MSG_CHUNK_REQ, sender, seq);
    size_t len = LGS_HEADER_LEN + LGS_CHUNK_REQ_PAYLOAD_LEN;

    if (p == NULL || id == NULL || len > cap) {
        return 0;
    }
    memset(p, 0, LGS_CHUNK_REQ_PAYLOAD_LEN);
    memcpy(p, id, LGS_GAME_ID_LEN);
    lgs_put32(p + 16, index);
    lgs_packet_finish(buf, len);
    return len;
}

int lgs_parse_chunk_req(const uint8_t *buf, size_t len, lgs_header *h,
                        const uint8_t **id, uint32_t *index)
{
    const uint8_t *p;

    if (lgs_header_read(buf, len, h) != 0 || h->type != LGS_MSG_CHUNK_REQ ||
        !lgs_check_len(len, LGS_HEADER_LEN + LGS_CHUNK_REQ_PAYLOAD_LEN)) {
        return -1;
    }
    p = buf + LGS_HEADER_LEN;
    if (id != NULL) {
        *id = p;
    }
    if (index != NULL) {
        *index = lgs_get32(p + 16);
    }
    return 0;
}

size_t lgs_build_chunk_data(uint8_t *buf, size_t cap, uint64_t sender, uint32_t seq,
                            const uint8_t *id, uint32_t index,
                            const uint8_t *data, size_t data_len)
{
    uint8_t *p = lgs_packet_init(buf, cap, LGS_MSG_CHUNK_DATA, sender, seq);
    size_t len = LGS_HEADER_LEN + LGS_CHUNK_DATA_FIXED_LEN + data_len;

    if (p == NULL || id == NULL || (data_len > 0u && data == NULL) || len > cap ||
        len > LGS_MAX_PACKET) {
        return 0;
    }
    memset(p, 0, LGS_CHUNK_DATA_FIXED_LEN);
    memcpy(p, id, LGS_GAME_ID_LEN);
    lgs_put32(p + 16, index);
    lgs_put32(p + 20, (uint32_t)data_len);
    lgs_put32(p + 24, lgs_crc32(data, data_len));
    if (data_len > 0u) {
        memcpy(p + LGS_CHUNK_DATA_FIXED_LEN, data, data_len);
    }
    lgs_packet_finish(buf, len);
    return len;
}

int lgs_parse_chunk_data(const uint8_t *buf, size_t len, lgs_header *h,
                         const uint8_t **id, uint32_t *index, const uint8_t **data,
                         size_t *data_len)
{
    const uint8_t *p;
    uint32_t n;

    if (lgs_header_read(buf, len, h) != 0 || h->type != LGS_MSG_CHUNK_DATA ||
        !lgs_check_len(len, LGS_HEADER_LEN + LGS_CHUNK_DATA_FIXED_LEN)) {
        return -1;
    }
    p = buf + LGS_HEADER_LEN;
    n = lgs_get32(p + 20);
    if (!lgs_check_len(len, LGS_HEADER_LEN + LGS_CHUNK_DATA_FIXED_LEN + (size_t)n) ||
        lgs_get32(p + 24) != lgs_crc32(p + LGS_CHUNK_DATA_FIXED_LEN, n)) {
        return -1;
    }
    if (id != NULL) {
        *id = p;
    }
    if (index != NULL) {
        *index = lgs_get32(p + 16);
    }
    if (data != NULL) {
        *data = p + LGS_CHUNK_DATA_FIXED_LEN;
    }
    if (data_len != NULL) {
        *data_len = n;
    }
    return 0;
}

size_t lgs_build_status(uint8_t *buf, size_t cap, uint64_t sender, uint32_t seq,
                        const uint8_t *id, uint64_t received, uint64_t total,
                        uint32_t chunks_done, uint32_t peers)
{
    uint8_t *p = lgs_packet_init(buf, cap, LGS_MSG_STATUS, sender, seq);
    size_t len = LGS_HEADER_LEN + LGS_STATUS_PAYLOAD_LEN;

    if (p == NULL || id == NULL || len > cap) {
        return 0;
    }
    memset(p, 0, LGS_STATUS_PAYLOAD_LEN);
    memcpy(p, id, LGS_GAME_ID_LEN);
    lgs_put64(p + 16, received);
    lgs_put64(p + 24, total);
    lgs_put32(p + 32, chunks_done);
    lgs_put32(p + 36, peers);
    lgs_packet_finish(buf, len);
    return len;
}

int lgs_parse_status(const uint8_t *buf, size_t len, lgs_header *h, const uint8_t **id,
                     uint64_t *received, uint64_t *total, uint32_t *chunks_done,
                     uint32_t *peers)
{
    const uint8_t *p;

    if (lgs_header_read(buf, len, h) != 0 || h->type != LGS_MSG_STATUS ||
        !lgs_check_len(len, LGS_HEADER_LEN + LGS_STATUS_PAYLOAD_LEN)) {
        return -1;
    }
    p = buf + LGS_HEADER_LEN;
    if (id != NULL) {
        *id = p;
    }
    if (received != NULL) {
        *received = lgs_get64(p + 16);
    }
    if (total != NULL) {
        *total = lgs_get64(p + 24);
    }
    if (chunks_done != NULL) {
        *chunks_done = lgs_get32(p + 32);
    }
    if (peers != NULL) {
        *peers = lgs_get32(p + 36);
    }
    return 0;
}

size_t lgs_build_cancel(uint8_t *buf, size_t cap, uint64_t sender, uint32_t seq,
                        const uint8_t *id, uint32_t reason)
{
    uint8_t *p = lgs_packet_init(buf, cap, LGS_MSG_CANCEL, sender, seq);
    size_t len = LGS_HEADER_LEN + LGS_CANCEL_PAYLOAD_LEN;

    if (p == NULL || id == NULL || len > cap) {
        return 0;
    }
    memset(p, 0, LGS_CANCEL_PAYLOAD_LEN);
    memcpy(p, id, LGS_GAME_ID_LEN);
    lgs_put32(p + 16, reason);
    lgs_packet_finish(buf, len);
    return len;
}

int lgs_parse_cancel(const uint8_t *buf, size_t len, lgs_header *h, const uint8_t **id,
                     uint32_t *reason)
{
    const uint8_t *p;

    if (lgs_header_read(buf, len, h) != 0 || h->type != LGS_MSG_CANCEL ||
        !lgs_check_len(len, LGS_HEADER_LEN + LGS_CANCEL_PAYLOAD_LEN)) {
        return -1;
    }
    p = buf + LGS_HEADER_LEN;
    if (id != NULL) {
        *id = p;
    }
    if (reason != NULL) {
        *reason = lgs_get32(p + 16);
    }
    return 0;
}

size_t lgs_build_cover_req(uint8_t *buf, size_t cap, uint64_t sender, uint32_t seq, uint32_t title_id)
{
    uint8_t *p = lgs_packet_init(buf, cap, LGS_MSG_COVER_REQ, sender, seq);
    size_t len = LGS_HEADER_LEN + LGS_COVER_REQ_PAYLOAD_LEN;

    if (p == NULL || len > cap) {
        return 0;
    }
    lgs_put32(p, title_id);
    lgs_put32(p + 4, 0u);
    lgs_packet_finish(buf, len);
    return len;
}

int lgs_parse_cover_req(const uint8_t *buf, size_t len, lgs_header *h, uint32_t *title_id)
{
    if (lgs_header_read(buf, len, h) != 0 || h->type != LGS_MSG_COVER_REQ ||
        !lgs_check_len(len, LGS_HEADER_LEN + LGS_COVER_REQ_PAYLOAD_LEN)) {
        return -1;
    }
    *title_id = lgs_get32(buf + LGS_HEADER_LEN);
    return 0;
}

size_t lgs_build_cover_data(uint8_t *buf, size_t cap, uint64_t sender, uint32_t seq, uint32_t title_id,
                            uint32_t format, const uint8_t *data, size_t data_len)
{
    uint8_t *p = lgs_packet_init(buf, cap, LGS_MSG_COVER_DATA, sender, seq);
    size_t len;

    if (format == LGS_COVER_NONE) {
        data_len = 0u;
    }
    len = LGS_HEADER_LEN + LGS_COVER_DATA_FIXED_LEN + data_len;
    if (p == NULL || data_len > LGS_MAX_COVER || len > cap || (data_len > 0u && data == NULL)) {
        return 0;
    }
    lgs_put32(p, title_id);
    lgs_put32(p + 4, format);
    if (data_len > 0u) {
        memcpy(p + LGS_COVER_DATA_FIXED_LEN, data, data_len);
    }
    lgs_packet_finish(buf, len);
    return len;
}

int lgs_parse_cover_data(const uint8_t *buf, size_t len, lgs_header *h, uint32_t *title_id, uint32_t *format,
                         const uint8_t **data, size_t *data_len)
{
    if (lgs_header_read(buf, len, h) != 0 || h->type != LGS_MSG_COVER_DATA ||
        len < LGS_HEADER_LEN + LGS_COVER_DATA_FIXED_LEN || h->length != len ||
        len - LGS_HEADER_LEN - LGS_COVER_DATA_FIXED_LEN > LGS_MAX_COVER) {
        return -1;
    }
    *title_id = lgs_get32(buf + LGS_HEADER_LEN);
    *format = lgs_get32(buf + LGS_HEADER_LEN + 4);
    *data = buf + LGS_HEADER_LEN + LGS_COVER_DATA_FIXED_LEN;
    *data_len = len - LGS_HEADER_LEN - LGS_COVER_DATA_FIXED_LEN;
    if (*format > LGS_COVER_PNG || (*format == LGS_COVER_NONE) != (*data_len == 0u)) {
        return -1;
    }
    return 0;
}
