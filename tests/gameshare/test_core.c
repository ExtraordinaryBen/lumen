#include "ags_wire.h"
#include "ags_peers.h"
#include "ags_transfer.h"
#include "ags_manifest.h"
#include "ags_sha256.h"
#include "ags_http.h"
#include "ags_api.h"
#include "ags_port.h"

#include <arpa/inet.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

void ags_plat_log(const char *line)
{
    printf("%s\n", line);
}

void ags_plat_notify(const char *text)
{
    printf("notify: %s\n", text);
}

static int failures = 0;

#define CHECK(cond) do { \
    if (!(cond)) { \
        fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        failures++; \
    } \
} while (0)

static void make_id(uint8_t id[AGS_GAME_ID_LEN], uint8_t first)
{
    size_t i;
    for (i = 0; i < AGS_GAME_ID_LEN; i++) {
        id[i] = (uint8_t)(first + i);
    }
}

static void test_wire(void)
{
    uint8_t buf[AGS_MAX_PACKET];
    uint8_t id[AGS_GAME_ID_LEN];
    uint8_t id2[AGS_GAME_ID_LEN];
    const uint8_t *p = NULL;
    const uint8_t *payload = NULL;
    ags_header h;
    ags_game games[AGS_INV_MAX];
    char hex[AGS_GAME_ID_LEN * 2u + 1u];
    char name[AGS_NAME_LEN];
    size_t len;
    size_t count = 0;
    size_t data_len = 0;
    uint64_t size = 0;
    uint32_t chunk_size = 0;
    uint32_t flags = 0;
    uint32_t index = 0;
    uint16_t port = 0;
    uint16_t caps = 0;
    uint8_t page = 0;
    uint8_t pages = 0;
    uint8_t page2 = 0;
    uint8_t pages2 = 0;
    uint8_t bitmap[64];
    size_t bitmap_len = 0;
    uint32_t chunk_count = 0;
    uint32_t crc = 0;

    make_id(id, 1);
    {
        uint8_t exact[AGS_HEADER_LEN + AGS_WANT_PAYLOAD_LEN + 4u];
        char nm[AGS_NAME_LEN];

        memset(exact, 0xa5, sizeof(exact));
        len = ags_build_want(exact, sizeof(exact) - 4u, 5u, 2u, id, 999u, 256u, 0xdeadbeefu);
        CHECK(len == sizeof(exact) - 4u && ags_get32(exact + len) == 0xa5a5a5a5u);
        CHECK(ags_parse_want(exact, len, &h, &p, &size, &chunk_size, &flags) == 0);
        CHECK(flags == 0xdeadbeefu);

        memset(buf, 0xaa, AGS_HEADER_LEN + AGS_HELLO_PAYLOAD_LEN);
        len = ags_build_hello(buf, sizeof(buf), 1u, 1u, 1u, 0u, "ab");
        CHECK(ags_parse_hello(buf, len, &h, NULL, NULL, nm) == 0 && strcmp(nm, "ab") == 0);
        CHECK(ags_get32(buf + AGS_HEADER_LEN + 4u) == 0u);
    }
    CHECK(ags_id_hex(hex, id) == 32u);
    CHECK(strlen(hex) == 32u);
    CHECK(ags_id_from_hex(id2, hex) == 0);
    CHECK(ags_id_equal(id, id2));
    CHECK(ags_id_from_hex(id2, "zz") != 0);

    len = ags_build_hello(buf, sizeof(buf), 0x1122334455667788ULL, 7u, 49701u,
                          AGS_CAP_SEEDER, "console-a");
    CHECK(len == AGS_HEADER_LEN + AGS_HELLO_PAYLOAD_LEN);
    CHECK(ags_parse_hello(buf, len, &h, &port, &caps, name) == 0);
    CHECK(h.sender == 0x1122334455667788ULL && h.seq == 7u);
    CHECK(h.type == AGS_MSG_HELLO && port == 49701u && caps == AGS_CAP_SEEDER);
    CHECK(strcmp(name, "console-a") == 0);
    buf[4] = 9;
    CHECK(ags_parse_hello(buf, len, &h, &port, &caps, name) != 0);

    memset(games, 0, sizeof(games));
    memcpy(games[0].id, id, AGS_GAME_ID_LEN);
    strcpy(games[0].title, "Test Game");
    games[0].size = 1234567u;
    games[0].chunk_size = AGS_MIN_CHUNK_SIZE;
    games[0].flags = 1u;
    len = ags_build_inventory(buf, sizeof(buf), 99u, 1u, 0u, 1u, games, 1u);
    CHECK(len > 0u && len < 1500u);
    CHECK(ags_parse_inventory(buf, len, &h, &page, &pages, games, &count) == 0);
    CHECK(page == 0u && pages == 1u && count == 1u);
    CHECK(strcmp(games[0].title, "Test Game") == 0);
    CHECK(games[0].size == 1234567u);
    CHECK(games[0].chunk_size == AGS_MIN_CHUNK_SIZE);
    buf[len - 1u] ^= 0xffu;
    CHECK(ags_parse_inventory(buf, len, &h, &page2, &pages2, games, &count) == 0);
    ags_put32(buf + 8, (uint32_t)len + 1u);
    CHECK(ags_parse_inventory(buf, len, &h, &page2, &pages2, games, &count) != 0);

    {
        uint8_t page_buf[AGS_HEADER_LEN + AGS_INV_PAGE_LEN + AGS_INV_MAX * AGS_GAME_REC_LEN + 4u];
        size_t i;

        memset(page_buf, 0xa5, sizeof(page_buf));
        memset(games, 0, sizeof(games));
        for (i = 0; i < AGS_INV_MAX; i++) {
            memset(games[i].id, (int)(0x10u + i), AGS_GAME_ID_LEN);
            games[i].size = 1000u + i;
            games[i].flags = (uint32_t)i;
            games[i].chunk_size = 4096u + (uint32_t)i;
            games[i].title_id = 0x4D530000u + (uint32_t)i;
            games[i].content_type = i % 2u ? 0x00007000u : 0u;
        }
        len = ags_build_inventory(page_buf, sizeof(page_buf) - 4u, 99u, 1u, 0u, 1u,
                                  games, AGS_INV_MAX);
        CHECK(len == sizeof(page_buf) - 4u && len < 1500u);
        CHECK(ags_get32(page_buf + len) == 0xa5a5a5a5u);
        memset(games, 0, sizeof(games));
        CHECK(ags_parse_inventory(page_buf, len, &h, NULL, NULL, games, &count) == 0);
        CHECK(count == AGS_INV_MAX);
        for (i = 0; i < count; i++) {
            CHECK(games[i].id[0] == 0x10u + i && games[i].size == 1000u + i);
            CHECK(games[i].chunk_size == 4096u + i);
            CHECK(games[i].title_id == 0x4D530000u + i && games[i].content_type == (i % 2u ? 0x00007000u : 0u));
        }
    }

    len = ags_build_want(buf, sizeof(buf), 5u, 2u, id, 999u, 256u, 3u);
    CHECK(ags_parse_want(buf, len, &h, &p, &size, &chunk_size, &flags) == 0);
    CHECK(p != NULL && ags_id_equal(p, id));
    CHECK(size == 999u && chunk_size == 256u && flags == 3u);

    memset(bitmap, 0, sizeof(bitmap));
    bitmap[0] = 0xa5u;
    len = ags_build_have(buf, sizeof(buf), 6u, 3u, id, 1000u, 256u, bitmap, 30u);
    CHECK(ags_parse_have(buf, len, &h, &p, &size, &chunk_size, &chunk_count,
                         &payload, &bitmap_len) == 0);
    CHECK(chunk_count == 30u && bitmap_len == 4u && payload[0] == 0xa5u);

    len = ags_build_chunk_req(buf, sizeof(buf), 7u, 4u, id, 12u);
    CHECK(ags_parse_chunk_req(buf, len, &h, &p, &index) == 0);
    CHECK(index == 12u && ags_id_equal(p, id));

    len = ags_build_chunk_data(buf, sizeof(buf), 8u, 5u, id, 3u,
                               (const uint8_t *)"hello world", 11u);
    CHECK(ags_parse_chunk_data(buf, len, &h, &p, &index, &payload, &data_len) == 0);
    CHECK(index == 3u && data_len == 11u && memcmp(payload, "hello world", 11u) == 0);
    buf[len - 1u] ^= 0x01u;
    CHECK(ags_parse_chunk_data(buf, len, &h, &p, &index, &payload, &data_len) != 0);

    crc = ags_crc32("hello world", 11u);
    CHECK(crc == 0x0d4a1185u);

    {
        uint64_t received = 0;
        uint64_t total = 0;

        len = ags_build_status(buf, sizeof(buf), 9u, 6u, id, 100u, 1000u, 4u, 2u);
        CHECK(ags_parse_status(buf, len, &h, &p, &received, &total, &index,
                               &chunk_count) == 0);
        CHECK(received == 100u && total == 1000u && index == 4u && chunk_count == 2u);
    }

    len = ags_build_cancel(buf, sizeof(buf), 10u, 7u, id, 5u);
    CHECK(ags_parse_cancel(buf, len, &h, &p, &flags) == 0);
    CHECK(flags == 5u);

    len = ags_build_bye(buf, sizeof(buf), 11u, 8u);
    CHECK(ags_header_read(buf, len, &h) == 0 && h.type == AGS_MSG_BYE);
}

static void test_peers(void)
{
    ags_peer_table table;
    ags_peer *peer;
    ags_game games[AGS_INV_MAX];
    ags_seed seeds[AGS_MAX_PEERS];
    const ags_game *game;
    uint8_t id[AGS_GAME_ID_LEN];
    size_t seed_count = 0;

    ags_peers_init(&table);
    ags_peers_hello(&table, 1u, 0x7f000001u, 49701u, AGS_CAP_SEEDER, "a", 1u, 1000u);
    ags_peers_hello(&table, 2u, 0x7f000002u, 49701u, AGS_CAP_LEECHER, "b", 2u, 1000u);
    CHECK(table.count == 2u);
    peer = ags_peers_find(&table, 1u);
    CHECK(peer != NULL && peer->port == 49701u && strcmp(peer->name, "a") == 0);

    make_id(id, 7);
    memset(games, 0, sizeof(games));
    memcpy(games[0].id, id, AGS_GAME_ID_LEN);
    strcpy(games[0].title, "shared");
    games[0].size = 4096u;
    games[0].chunk_size = 256u;
    ags_peers_games(&table, 1u, 0u, 2u, games, 1u, 1100u);
    make_id(id, 8);
    memcpy(games[0].id, id, AGS_GAME_ID_LEN);
    ags_peers_games(&table, 1u, 1u, 2u, games, 1u, 1200u);
    make_id(id, 7);
    game = ags_peers_game(&table, id, seeds, &seed_count);
    CHECK(game != NULL && strcmp(game->title, "shared") == 0);
    CHECK(seed_count == 1u && seeds[0].id == 1u);
    CHECK(ags_peers_seeders(&table, id, seeds) == 1u);

    CHECK(ags_peers_prune(&table, 16100u, AGS_PEER_TIMEOUT_MS) == 1u);
    CHECK(ags_peers_find(&table, 2u) == NULL);
    CHECK(ags_peers_find(&table, 1u) != NULL);
}

static void test_transfer(void)
{
    ags_transfer t;
    uint8_t id[AGS_GAME_ID_LEN];
    uint8_t bitmap[2];
    uint32_t index = 999u;
    uint32_t i;
    unsigned source = 999u;

    make_id(id, 3);
    ags_transfer_init(&t);
    CHECK(ags_transfer_start(&t, id, 38u, 4u) == 0);
    CHECK(t.chunk_count == 10u);
    CHECK(ags_transfer_chunk_len(&t, 0u) == 4u && ags_transfer_chunk_len(&t, 9u) == 2u);
    CHECK(ags_transfer_chunk_len(&t, 10u) == 0u);
    CHECK(ags_transfer_start(&t, id, 10u, 0u) != 0);
    CHECK(ags_transfer_start(&t, id, 0u, 4u) != 0);
    CHECK(ags_transfer_start(&t, id, (uint64_t)AGS_MAX_CHUNKS * 4u + 1u, 4u) != 0);
    CHECK(t.chunk_count == 10u);

    /* source 0 has everything, source 1 only chunks 0-4 */
    bitmap[0] = 0xffu;
    bitmap[1] = 0x03u;
    ags_transfer_add_source(&t, 0u, bitmap, 2u);
    bitmap[0] = 0x1fu;
    ags_transfer_add_source(&t, 1u, bitmap, 1u);

    /* pipeline cap per source */
    for (i = 0; i < AGS_MAX_INFLIGHT; i++) {
        CHECK(ags_transfer_next(&t, 0u, &index) == 0 && index == i);
        ags_transfer_inflight(&t, index, 0u, 100u);
    }
    CHECK(ags_transfer_next(&t, 0u, &index) == -1);
    CHECK(ags_transfer_next(&t, 1u, &index) == 0 && index == 4u);
    ags_transfer_inflight(&t, index, 1u, 100u);
    CHECK(ags_transfer_next(&t, 1u, &index) == -1);

    CHECK(ags_transfer_done(&t, 1u) == 1);
    CHECK(ags_transfer_done(&t, 1u) == 0);
    CHECK(t.inflight[0] == AGS_MAX_INFLIGHT - 1u);
    CHECK(ags_transfer_next(&t, 0u, &index) == 0 && index == 5u);

    /* dropping source 0 requeues its in-flight chunks 0, 2, 3 */
    ags_transfer_drop_source(&t, 0u);
    CHECK(t.inflight[0] == 0u);
    CHECK(ags_transfer_next(&t, 0u, &index) == -1);
    CHECK(ags_transfer_done(&t, 4u) == 1);
    CHECK(t.inflight[1] == 0u);
    CHECK(ags_transfer_next(&t, 1u, &index) == 0 && index == 0u);
    ags_transfer_inflight(&t, index, 1u, 200u);

    /* timeouts are found even below the scheduling hint */
    CHECK(ags_transfer_timeout(&t, 200u, &source, &index) == -1);
    CHECK(ags_transfer_timeout(&t, 200u + AGS_TRANSFER_TIMEOUT_MS + 1u, &source, &index) == 0);
    CHECK(source == 1u && index == 0u && t.inflight[1] == 0u);
    CHECK(ags_transfer_next(&t, 1u, &index) == 0 && index == 0u);

    /* a seeder that keeps sending isn't timed out, however long ago its chunks were asked for; one gone quiet is */
    ags_transfer_inflight(&t, index, 1u, 10000u);
    ags_transfer_heard(&t, 1u, 14000u);
    CHECK(ags_transfer_timeout(&t, 10000u + AGS_TRANSFER_TIMEOUT_MS + 1u, &source, &index) == -1);
    ags_transfer_heard(&t, 0u, 18000u);
    CHECK(ags_transfer_timeout(&t, 14000u + AGS_TRANSFER_TIMEOUT_MS + 1u, &source, &index) == 0);
    CHECK(source == 1u && index == 0u);
    CHECK(ags_transfer_next(&t, 1u, &index) == 0 && index == 0u);

    for (i = 0; i < 10u; i++) {
        ags_transfer_done(&t, i);
    }
    CHECK(t.done_count == 10u);
    CHECK(ags_transfer_complete(&t) == 1);
    CHECK(ags_transfer_bitmap_len(&t) == 2u);
    ags_transfer_free(&t);
    CHECK(t.chunks == NULL && !ags_transfer_complete(&t));
}

static void test_sha256(void)
{
    static const char *abc_hex =
        "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad";
    static const char *long_hex =
        "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1";
    ags_sha256 s;
    uint8_t out[AGS_SHA256_LEN];
    char hex[65];
    size_t i;

    ags_sha256_init(&s);
    ags_sha256_update(&s, "abc", 3u);
    ags_sha256_final(&s, out);
    for (i = 0; i < AGS_SHA256_LEN; i++) {
        snprintf(hex + i * 2u, 3u, "%02x", out[i]);
    }
    CHECK(strcmp(hex, abc_hex) == 0);

    ags_sha256_init(&s);
    {
        const char *msg = "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq";
        for (i = 0; msg[i] != '\0'; i++) {
            ags_sha256_update(&s, msg + i, 1u);
        }
    }
    ags_sha256_final(&s, out);
    for (i = 0; i < AGS_SHA256_LEN; i++) {
        snprintf(hex + i * 2u, 3u, "%02x", out[i]);
    }
    CHECK(strcmp(hex, long_hex) == 0);
}

/* Test files are the byte pattern (file index * 31 + offset) & 0xff. */
static int pattern_read(void *ctx, size_t index, uint64_t offset, void *buf, size_t len)
{
    uint8_t *p = (uint8_t *)buf;
    size_t i;

    (void)ctx;
    for (i = 0; i < len; i++) {
        p[i] = (uint8_t)((index * 31u + offset + i) & 0xffu);
    }
    return 0;
}

static int add_path(ags_manifest *m, const char *path, uint64_t size)
{
    return ags_manifest_add(m, path, strlen(path), size);
}

static void test_manifest(void)
{
    static uint8_t buf[AGS_MAX_PACKET];
    ags_manifest m;
    ags_manifest m2;
    ags_header h;
    const uint8_t *idp;
    uint8_t id[AGS_GAME_ID_LEN];
    uint8_t id2[AGS_GAME_ID_LEN];
    uint32_t chunk_size = 0;
    size_t index = 99u;
    uint64_t off = 99u;
    size_t len;

    CHECK(ags_path_safe("default.xex", 11u));
    CHECK(ags_path_safe("Content/0000/data.bin", 21u));
    CHECK(!ags_path_safe("/etc/passwd", 11u));
    CHECK(!ags_path_safe("a/../b", 6u));
    CHECK(!ags_path_safe("a//b", 4u));
    CHECK(!ags_path_safe("a/", 2u));
    CHECK(!ags_path_safe("./a", 3u));
    CHECK(!ags_path_safe("..", 2u));
    CHECK(!ags_path_safe("a\\b", 3u));
    CHECK(!ags_path_safe("Hdd:/x", 6u));
    CHECK(!ags_path_safe("a\0b", 3u));
    CHECK(!ags_path_safe("0123456789012345678901234567890123456789012", 43u));
    CHECK(ags_path_safe("012345678901234567890123456789012345678901", 42u));

    ags_manifest_init(&m);
    CHECK(ags_manifest_finish(&m) != 0);
    CHECK(add_path(&m, "media/b.bin", 300u) == 0);
    CHECK(add_path(&m, "default.xex", 1000u) == 0);
    CHECK(add_path(&m, "empty.txt", 0u) == 0);
    CHECK(add_path(&m, "Media/A.bin", 200u) == 0);
    CHECK(add_path(&m, "../evil", 1u) != 0);
    CHECK(ags_manifest_finish(&m) == 0);
    CHECK(m.count == 4u && m.total == 1500u);
    CHECK(strcmp(ags_manifest_path(&m, 0u), "default.xex") == 0);
    CHECK(strcmp(ags_manifest_path(&m, 1u), "empty.txt") == 0);
    CHECK(strcmp(ags_manifest_path(&m, 2u), "Media/A.bin") == 0);
    CHECK(strcmp(ags_manifest_path(&m, 3u), "media/b.bin") == 0);
    CHECK(m.files[2].offset == 1000u && m.files[3].offset == 1200u);

    CHECK(ags_manifest_locate(&m, 0u, &index, &off) == 0 && index == 0u && off == 0u);
    CHECK(ags_manifest_locate(&m, 999u, &index, &off) == 0 && index == 0u && off == 999u);
    CHECK(ags_manifest_locate(&m, 1000u, &index, &off) == 0 && index == 2u && off == 0u);
    CHECK(ags_manifest_locate(&m, 1499u, &index, &off) == 0 && index == 3u && off == 299u);
    CHECK(ags_manifest_locate(&m, 1500u, &index, &off) != 0);

    CHECK(ags_manifest_compute_id(&m, pattern_read, NULL, id) == 0);
    len = ags_build_manifest(buf, sizeof(buf), 1u, 2u, id, 4096u, &m);
    CHECK(len == ags_manifest_wire_len(&m));
    ags_manifest_init(&m2);
    CHECK(ags_parse_manifest(buf, len, &h, &idp, &chunk_size, &m2) == 0);
    CHECK(ags_id_equal(idp, id) && chunk_size == 4096u);
    CHECK(m2.count == 4u && m2.total == 1500u);
    CHECK(strcmp(ags_manifest_path(&m2, 2u), "Media/A.bin") == 0);
    CHECK(ags_manifest_compute_id(&m2, pattern_read, NULL, id2) == 0);
    CHECK(ags_id_equal(id, id2));
    ags_manifest_free(&m2);

    /* bad total, truncated frame, unsafe path */
    ags_put64(buf + AGS_HEADER_LEN + 16u, 1501u);
    ags_manifest_init(&m2);
    CHECK(ags_parse_manifest(buf, len, &h, &idp, &chunk_size, &m2) != 0);
    ags_put64(buf + AGS_HEADER_LEN + 16u, 1500u);
    ags_packet_finish(buf, len - 1u);
    CHECK(ags_parse_manifest(buf, len - 1u, &h, &idp, &chunk_size, &m2) != 0);
    ags_packet_finish(buf, len);
    buf[AGS_HEADER_LEN + AGS_MANIFEST_FIXED_LEN + AGS_MANIFEST_ENTRY_LEN] = '/';
    CHECK(ags_parse_manifest(buf, len, &h, &idp, &chunk_size, &m2) != 0);
    CHECK(m2.count == 0u && m2.files == NULL);

    /* case-insensitive duplicates are rejected (FATX) */
    ags_manifest_init(&m2);
    CHECK(add_path(&m2, "Data/x", 1u) == 0);
    CHECK(add_path(&m2, "data/X", 1u) == 0);
    CHECK(ags_manifest_finish(&m2) != 0);
    ags_manifest_free(&m2);

    /* the id changes with a size, a name or the sampled content */
    ags_manifest_init(&m2);
    CHECK(add_path(&m2, "default.xex", 1000u) == 0);
    CHECK(add_path(&m2, "empty.txt", 0u) == 0);
    CHECK(add_path(&m2, "Media/A.bin", 200u) == 0);
    CHECK(add_path(&m2, "media/b.bin", 301u) == 0);
    CHECK(ags_manifest_finish(&m2) == 0);
    CHECK(ags_manifest_compute_id(&m2, pattern_read, NULL, id2) == 0);
    CHECK(!ags_id_equal(id, id2));
    ags_manifest_free(&m2);
    ags_manifest_free(&m);

    CHECK(ags_chunk_size_for(1000u) == AGS_MIN_CHUNK_SIZE);
    CHECK(ags_chunk_size_for((uint64_t)AGS_TARGET_CHUNKS * AGS_MIN_CHUNK_SIZE) ==
          AGS_MIN_CHUNK_SIZE);
    CHECK(ags_chunk_size_for((uint64_t)AGS_TARGET_CHUNKS * AGS_MIN_CHUNK_SIZE + 1u) ==
          AGS_MIN_CHUNK_SIZE * 2u);
    CHECK(ags_chunk_size_for(8738846720ull) == AGS_MIN_CHUNK_SIZE);
    CHECK(ags_chunk_size_for(1ull << 50) == AGS_MAX_CHUNK_SIZE);
}

static int parse_str(const char *raw, ags_http_req *req)
{
    return ags_http_parse(raw, strlen(raw), req);
}

static void test_http(void)
{
    ags_http_req req;
    char out[64];
    char big[AGS_HTTP_MAX_HEAD + 16u];
    size_t i;

    CHECK(parse_str("GET /api/status HTTP/1.1\r\nHost: x\r\n\r\n", &req) == 1);
    CHECK(strcmp(req.method, "GET") == 0 && strcmp(req.path, "/api/status") == 0);
    CHECK(req.params[0] == '\0');
    CHECK(parse_str("GET /api/download/start?id=ab HTTP/1.0\r\n\r\n", &req) == 1);
    CHECK(strcmp(req.path, "/api/download/start") == 0 && strcmp(req.params, "id=ab") == 0);
    CHECK(parse_str("GET /api/status HTTP/1.1\r\nHost: x\r\n", &req) == 0);
    CHECK(parse_str("POST /a?x=1 HTTP/1.1\r\nContent-Length: 5\r\n\r\nid=f", &req) == 0);
    CHECK(parse_str("POST /a?x=1 HTTP/1.1\r\ncontent-length: 5\r\n\r\nid=ff", &req) == 1);
    CHECK(strcmp(req.params, "x=1&id=ff") == 0);
    CHECK(parse_str("POST /a HTTP/1.1\r\nContent-Length: 4\r\n\r\nid=1", &req) == 1);
    CHECK(strcmp(req.params, "id=1") == 0);
    CHECK(parse_str("POST /a HTTP/1.1\r\nContent-Length: 99999\r\n\r\n", &req) == -1);
    CHECK(parse_str("POST /a HTTP/1.1\r\nContent-Length: 1x\r\n\r\n", &req) == -1);
    CHECK(parse_str("POST /a HTTP/1.1\r\nTransfer-Encoding: chunked\r\n\r\n", &req) == -1);
    CHECK(parse_str("GET api HTTP/1.1\r\n\r\n", &req) == -1);
    CHECK(parse_str("GET /api\r\n\r\n", &req) == -1);
    CHECK(parse_str("GET /api FTP/1.1\r\n\r\n", &req) == -1);
    CHECK(parse_str("LONGMETHOD /api HTTP/1.1\r\n\r\n", &req) == -1);
    CHECK(ags_http_parse("POST /a HTTP/1.1\r\nContent-Length: 3\r\n\r\na\0b", 42u, &req) == -1);
    memset(big, 'a', sizeof(big));
    CHECK(ags_http_parse(big, sizeof(big), &req) == -1);

    CHECK(ags_http_param("id=ab%2Fc+d&x", "id", out, sizeof(out)) == 0);
    CHECK(strcmp(out, "ab/c d") == 0);
    CHECK(ags_http_param("id=ab%2Fc+d&x", "x", out, sizeof(out)) == 0 && out[0] == '\0');
    CHECK(ags_http_param("idx=1&id=2", "id", out, sizeof(out)) == 0 && strcmp(out, "2") == 0);
    CHECK(ags_http_param("idx=1", "id", out, sizeof(out)) != 0);
    CHECK(ags_http_param("", "id", out, sizeof(out)) != 0);
    CHECK(ags_http_param("id=%4", "id", out, sizeof(out)) != 0);
    CHECK(ags_http_param("id=%zz", "id", out, sizeof(out)) != 0);
    CHECK(ags_http_param("id=0123456789", "id", out, 5u) != 0);

    i = ags_http_head(out, sizeof(out), 200, "a/b", 7u);
    CHECK(i == 0u);
    {
        char head[256];
        i = ags_http_head(head, sizeof(head), 409, "application/json", 12u);
        CHECK(i > 0u && strncmp(head, "HTTP/1.1 409 Conflict\r\n", 23u) == 0);
        CHECK(strstr(head, "Content-Length: 12\r\n") != NULL);
        CHECK(strcmp(head + i - 4u, "\r\n\r\n") == 0);
    }
}

static void test_json_api(void)
{
    ags_json j;
    ags_peer_table table;
    ags_game local[1];
    ags_game remote[2];
    ags_dl_status st;
    uint8_t id[AGS_GAME_ID_LEN];

    ags_json_init(&j);
    ags_json_obj_begin(&j);
    ags_json_key(&j, "s");
    ags_json_str(&j, "a\"b\\c\n\xe9 Caf\xc3\xa9");
    ags_json_key(&j, "n");
    ags_json_u64(&j, 18446744073709551615ull);
    ags_json_key(&j, "a");
    ags_json_arr_begin(&j);
    ags_json_u64(&j, 0u);
    ags_json_bool(&j, 1);
    ags_json_null(&j);
    ags_json_arr_begin(&j);
    ags_json_arr_end(&j);
    ags_json_obj_begin(&j);
    ags_json_obj_end(&j);
    ags_json_arr_end(&j);
    ags_json_obj_end(&j);
    CHECK(!j.failed);
    CHECK(strcmp(j.buf, "{\"s\":\"a\\\"b\\\\c\\u000a\\u00e9 Caf\xc3\xa9\",\"n\":18446744073709551615,"
                        "\"a\":[0,true,null,[],{}]}") == 0);
    ags_json_free(&j);

    /* local game 1 is also seeded by peer 7; game 2 only by peer 7 */
    memset(local, 0, sizeof(local));
    memset(remote, 0, sizeof(remote));
    make_id(local[0].id, 1);
    strcpy(local[0].title, "Mine");
    local[0].size = 10u;
    local[0].title_id = 0x4D5307E6u;
    local[0].content_type = 0x00007000u;
    remote[0] = local[0];
    make_id(remote[1].id, 2);
    strcpy(remote[1].title, "Theirs");
    remote[1].size = 20u;
    ags_peers_init(&table);
    ags_peers_hello(&table, 7u, 0xc0a8010au, 1u, AGS_CAP_SEEDER, "box", 1u, 1000u);
    ags_peers_games(&table, 7u, 0u, 1u, remote, 2u, 1000u);

    ags_json_init(&j);
    make_id(id, 2);
    ags_api_catalog(&j, &table, local, 1u, id);
    CHECK(strcmp(j.buf, "{\"games\":["
        "{\"id\":\"0102030405060708090a0b0c0d0e0f10\",\"title\":\"Mine\",\"size\":10,"
        "\"title_id\":\"4D5307E6\",\"kind\":\"god\",\"seeders\":1,\"local\":true,\"downloading\":false},"
        "{\"id\":\"02030405060708090a0b0c0d0e0f1011\",\"title\":\"Theirs\",\"size\":20,"
        "\"title_id\":null,\"kind\":\"folder\",\"seeders\":1,\"local\":false,\"downloading\":true}]}") == 0);
    ags_json_free(&j);

    ags_json_init(&j);
    ags_api_peers(&j, &table, 1500u);
    CHECK(strcmp(j.buf, "{\"peers\":[{\"name\":\"box\",\"ip\":\"192.168.1.10\",\"games\":2,"
                        "\"seeder\":true,\"last_seen_ms\":500}]}") == 0);
    ags_json_free(&j);

    memset(&st, 0, sizeof(st));
    st.state = "downloading";
    st.id = id;
    st.title = "Theirs";
    st.size = 1000u;
    st.received = 250u;
    st.rate = 100u;
    ags_json_init(&j);
    ags_api_download(&j, &st);
    CHECK(strstr(j.buf, "\"percent\":25,") != NULL);
    CHECK(strstr(j.buf, "\"eta_s\":8,") != NULL);
    CHECK(strstr(j.buf, "\"path\":null,\"error\":null}") != NULL);
    ags_json_free(&j);

    memset(&st, 0, sizeof(st));
    st.state = "idle";
    ags_json_init(&j);
    ags_api_download(&j, &st);
    CHECK(strcmp(j.buf, "{\"state\":\"idle\",\"id\":null,\"title\":null,\"size\":0,"
                        "\"received\":0,\"percent\":0,\"rate\":0,\"eta_s\":null,"
                        "\"chunks_done\":0,\"chunk_count\":0,\"seeders\":0,"
                        "\"path\":null,\"error\":null}") == 0);
    ags_json_free(&j);
}

/* ags_snprintf must match libc for every conversion the code uses. */
#define FMT_SAME(...) do { \
    char want[128]; \
    char got[128]; \
    int wn = snprintf(want, sizeof(want), __VA_ARGS__); \
    int gn = ags_snprintf(got, sizeof(got), __VA_ARGS__); \
    if (wn != gn || strcmp(want, got) != 0) { \
        fprintf(stderr, "FAIL %s:%d: ags_snprintf gave \"%s\" (%d), libc \"%s\" (%d)\n", \
                __FILE__, __LINE__, got, gn, want, wn); \
        failures++; \
    } \
} while (0)

static void test_fmt(void)
{
    char small[6];

    FMT_SAME("plain %% text");
    FMT_SAME("%s|%5s|%s", "abc", "ab", "");
    FMT_SAME("%d %d %d %u", 0, -42, 2147483647, 4294967295u);
    FMT_SAME("%ld %lu %lld %llu", -7L, 7UL, -9223372036854775807LL - 1, 18446744073709551615ULL);
    FMT_SAME("%zu %x %X %08x %016llx", (size_t)12345, 255u, 255u, 0xbeefu, 0x860767e613fbb485ULL);
    FMT_SAME("%5d|%05d|%c", -12, -12, 'z');
    FMT_SAME("%3u:%02u", 7u, 5u);
    CHECK(ags_snprintf(small, sizeof(small), "%s", "overflowing") == 11);
    CHECK(strcmp(small, "overf") == 0);
    CHECK(ags_snprintf(NULL, 0, "%d", 12345) == 5);
}

static void test_udp_discovery(void)
{
    int a;
    int b;
    struct sockaddr_in addr;
    struct timeval tv;
    uint8_t buf[4096];
    uint8_t id[AGS_GAME_ID_LEN];
    ags_game games[AGS_INV_MAX];
    ags_peer_table table;
    ags_header h;
    ags_seed seeds[AGS_MAX_PEERS];
    const ags_game *found;
    ssize_t n;
    size_t count = 0;
    size_t seed_count = 0;

    a = socket(AF_INET, SOCK_DGRAM, 0);
    b = socket(AF_INET, SOCK_DGRAM, 0);
    CHECK(a >= 0 && b >= 0);
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = htons(49710u);
    CHECK(bind(a, (struct sockaddr *)&addr, sizeof(addr)) == 0);
    addr.sin_port = htons(49711u);
    CHECK(bind(b, (struct sockaddr *)&addr, sizeof(addr)) == 0);
    tv.tv_sec = 1;
    tv.tv_usec = 0;
    setsockopt(a, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(b, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

    ags_peers_init(&table);

    n = (ssize_t)ags_build_hello(buf, sizeof(buf), 111u, 1u, 40001u,
                                 AGS_CAP_SEEDER, "peer-a");
    addr.sin_port = htons(49711u);
    CHECK(sendto(a, buf, (size_t)n, 0, (struct sockaddr *)&addr, sizeof(addr)) == n);
    n = recv(b, buf, sizeof(buf), 0);
    CHECK(n > 0);
    if (n > 0) {
        uint16_t port = 0;
        CHECK(ags_parse_hello(buf, (size_t)n, &h, &port, NULL, NULL) == 0);
        CHECK(h.sender == 111u && port == 40001u);
    }

    n = (ssize_t)ags_build_hello(buf, sizeof(buf), 222u, 2u, 40002u,
                                 AGS_CAP_SEEDER, "peer-b");
    addr.sin_port = htons(49710u);
    CHECK(sendto(b, buf, (size_t)n, 0, (struct sockaddr *)&addr, sizeof(addr)) == n);
    n = recv(a, buf, sizeof(buf), 0);
    CHECK(n > 0);
    if (n > 0) {
        uint16_t port = 0;
        char name[AGS_NAME_LEN];
        CHECK(ags_parse_hello(buf, (size_t)n, &h, &port, NULL, name) == 0);
        CHECK(h.sender == 222u && port == 40002u);
        CHECK(strcmp(name, "peer-b") == 0);
        ags_peers_hello(&table, 222u, 0x7f000001u, port, AGS_CAP_SEEDER, name,
                        h.seq, 1000u);
    }

    memset(games, 0, sizeof(games));
    make_id(id, 9);
    memcpy(games[0].id, id, AGS_GAME_ID_LEN);
    strcpy(games[0].title, "udp-game");
    games[0].size = 1024u;
    games[0].chunk_size = 256u;
    n = (ssize_t)ags_build_inventory(buf, sizeof(buf), 222u, 3u, 0u, 1u, games, 1u);
    CHECK(sendto(b, buf, (size_t)n, 0, (struct sockaddr *)&addr, sizeof(addr)) == n);
    n = recv(a, buf, sizeof(buf), 0);
    CHECK(n > 0);
    if (n > 0) {
        CHECK(ags_parse_inventory(buf, (size_t)n, &h, NULL, NULL, games, &count) == 0);
        CHECK(count == 1u && h.sender == 222u);
        ags_peers_games(&table, 222u, 0u, 1u, games, count, 1000u);
        found = ags_peers_game(&table, id, seeds, &seed_count);
        CHECK(found != NULL);
        if (found != NULL) {
            CHECK(strcmp(found->title, "udp-game") == 0);
        }
        CHECK(seed_count == 1u && seeds[0].id == 222u);
    }

    close(a);
    close(b);
}

int main(void)
{
    test_wire();
    test_peers();
    test_transfer();
    test_sha256();
    test_manifest();
    test_fmt();
    test_http();
    test_json_api();
    test_udp_discovery();
    if (failures == 0) {
        printf("all tests passed\n");
        return 0;
    }
    fprintf(stderr, "%d failure(s)\n", failures);
    return 1;
}
