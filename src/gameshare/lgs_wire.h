#ifndef LGS_WIRE_H
#define LGS_WIRE_H

#include <stddef.h>
#include <stdint.h>

#define LGS_VERSION 5
#define LGS_UDP_PORT 49700
#define LGS_TCP_PORT 49701
#define LGS_MAX_PACKET (2u << 20)
#define LGS_MAX_UDP_PACKET 65507u
#define LGS_HEADER_LEN 24u

#define LGS_CAP_SEEDER 0x01u
#define LGS_CAP_LEECHER 0x02u

/* What a node runs on, as its HELLO says: 0 from a node older than the field. */
#define LGS_SYSTEM_UNKNOWN 0u
#define LGS_SYSTEM_XBOX360 1u
#define LGS_SYSTEM_XBOX 2u
#define LGS_SYSTEM_PC 3u

/* Header flags. A HELLO with LGS_HDR_REPLY set is an answer and must not be answered. */
#define LGS_HDR_REPLY 0x0001u

#define LGS_CANCEL_NOT_FOUND 1u
#define LGS_CANCEL_IO 2u

/* Game record flags. SHARED is set on every game a node shares. CONTENT marks a content package (Games on Demand,
 * arcade, original Xbox): its manifest's paths are "<title ID>/<type>/...", and a download goes into the console's
 * content folder as they are, rather than into a folder of its own named after the game. XBE marks a folder game
 * holding a default.xbe, an original Xbox game: the only kind an original Xbox starts. */
#define LGS_GAME_SHARED 0x01u
#define LGS_GAME_CONTENT 0x02u
#define LGS_GAME_XBE 0x04u
/* The files in an original Xbox game's package, which the node shares as the package too: for those that can't use one. */
#define LGS_GAME_BOXED 0x08u

#define LGS_GAME_ID_LEN 16u
#define LGS_TITLE_LEN 64u
#define LGS_NAME_LEN 32u
#define LGS_MIN_CHUNK_SIZE 262144u
#define LGS_MAX_CHUNK_SIZE 1048576u
#define LGS_TARGET_CHUNKS 65536u
#define LGS_GAME_REC_LEN 104u
#define LGS_INV_MAX 8u
#define LGS_INV_PAGE_LEN 8u

#define LGS_HELLO_PAYLOAD_LEN 40u
#define LGS_WANT_PAYLOAD_LEN 32u
#define LGS_HAVE_FIXED_LEN 32u
#define LGS_CHUNK_REQ_PAYLOAD_LEN 24u
#define LGS_CHUNK_DATA_FIXED_LEN 32u
#define LGS_STATUS_PAYLOAD_LEN 40u
#define LGS_CANCEL_PAYLOAD_LEN 24u
#define LGS_COVER_REQ_PAYLOAD_LEN 8u
#define LGS_COVER_DATA_FIXED_LEN 8u
/* The largest cover a node sends or takes. */
#define LGS_MAX_COVER (1024u * 1024u)
/* A cover's format in COVER_DATA: none (the node has none for that title), JPEG or PNG. */
#define LGS_COVER_NONE 0u
#define LGS_COVER_JPEG 1u
#define LGS_COVER_PNG 2u

enum lgs_msg_type {
    LGS_MSG_HELLO = 0x01,
    LGS_MSG_INVENTORY = 0x02,
    LGS_MSG_BYE = 0x03,
    LGS_MSG_WANT = 0x10,
    LGS_MSG_HAVE = 0x11,
    LGS_MSG_CHUNK_REQ = 0x12,
    LGS_MSG_CHUNK_DATA = 0x13,
    LGS_MSG_STATUS = 0x14,
    LGS_MSG_CANCEL = 0x15,
    LGS_MSG_MANIFEST = 0x16,
    LGS_MSG_COVER_REQ = 0x17,
    LGS_MSG_COVER_DATA = 0x18
};

typedef struct {
    uint8_t id[LGS_GAME_ID_LEN];
    char title[LGS_TITLE_LEN];
    uint64_t size;
    uint32_t flags;
    uint32_t chunk_size;
    /* The title it is, 0 when not known (a folder game whose .xex isn't read); and for a content package its type,
     * 0x00007000 Games on Demand, 0x000D0000 arcade, 0x00005000 original Xbox, or 0 for a folder game. */
    uint32_t title_id;
    uint32_t content_type;
} lgs_game;

typedef struct {
    uint8_t magic[4];
    uint8_t version;
    uint8_t type;
    uint16_t flags;
    uint32_t length;
    uint64_t sender;
    uint32_t seq;
} lgs_header;

void lgs_put16(uint8_t *p, uint16_t v);
void lgs_put32(uint8_t *p, uint32_t v);
void lgs_put64(uint8_t *p, uint64_t v);
uint16_t lgs_get16(const uint8_t *p);
uint32_t lgs_get32(const uint8_t *p);
uint64_t lgs_get64(const uint8_t *p);
uint32_t lgs_crc32(const void *data, size_t len);
int lgs_id_equal(const uint8_t *a, const uint8_t *b);
void lgs_id_copy(uint8_t *dst, const uint8_t *src);
size_t lgs_id_hex(char out[LGS_GAME_ID_LEN * 2u + 1u], const uint8_t *id);
int lgs_id_from_hex(uint8_t id[LGS_GAME_ID_LEN], const char *hex);

uint8_t *lgs_packet_init(uint8_t *buf, size_t cap, uint8_t type, uint64_t sender, uint32_t seq);
void lgs_packet_finish(uint8_t *buf, size_t len);
void lgs_packet_set_flags(uint8_t *buf, uint16_t flags);
int lgs_header_read(const uint8_t *buf, size_t len, lgs_header *out);

size_t lgs_build_hello(uint8_t *buf, size_t cap, uint64_t sender, uint32_t seq,
                       uint16_t port, uint16_t caps, uint16_t system, const char *name);
int lgs_parse_hello(const uint8_t *buf, size_t len, lgs_header *h,
                    uint16_t *port, uint16_t *caps, uint16_t *system, char name[LGS_NAME_LEN]);

/* Whether a node on system is offered the game: an original Xbox only folders with a default.xbe, as it can't start
 * Xbox 360 games or content packages (an original Xbox game's package is in the 360's own format); the others every
 * game, as a 360 starts original Xbox games too and a PC only keeps them. */
int lgs_game_for(const lgs_game *game, uint16_t system);
/* Whether it's listed for it: not one it's offered as a package too. */
int lgs_game_listed(const lgs_game *game, uint16_t system);

size_t lgs_build_inventory(uint8_t *buf, size_t cap, uint64_t sender, uint32_t seq,
                           uint8_t page, uint8_t pages,
                           const lgs_game *games, size_t count);
int lgs_parse_inventory(const uint8_t *buf, size_t len, lgs_header *h,
                        uint8_t *page, uint8_t *pages,
                        lgs_game games[LGS_INV_MAX], size_t *count);

size_t lgs_build_bye(uint8_t *buf, size_t cap, uint64_t sender, uint32_t seq);

size_t lgs_build_want(uint8_t *buf, size_t cap, uint64_t sender, uint32_t seq,
                      const uint8_t *id, uint64_t size, uint32_t chunk_size, uint32_t flags);
int lgs_parse_want(const uint8_t *buf, size_t len, lgs_header *h, const uint8_t **id,
                   uint64_t *size, uint32_t *chunk_size, uint32_t *flags);

size_t lgs_build_have(uint8_t *buf, size_t cap, uint64_t sender, uint32_t seq,
                      const uint8_t *id, uint64_t size, uint32_t chunk_size,
                      const uint8_t *bitmap, uint32_t chunk_count);
int lgs_parse_have(const uint8_t *buf, size_t len, lgs_header *h, const uint8_t **id,
                   uint64_t *size, uint32_t *chunk_size, uint32_t *chunk_count,
                   const uint8_t **bitmap, size_t *bitmap_len);

size_t lgs_build_chunk_req(uint8_t *buf, size_t cap, uint64_t sender, uint32_t seq,
                           const uint8_t *id, uint32_t index);
int lgs_parse_chunk_req(const uint8_t *buf, size_t len, lgs_header *h,
                        const uint8_t **id, uint32_t *index);

size_t lgs_build_chunk_data(uint8_t *buf, size_t cap, uint64_t sender, uint32_t seq,
                            const uint8_t *id, uint32_t index,
                            const uint8_t *data, size_t data_len);
int lgs_parse_chunk_data(const uint8_t *buf, size_t len, lgs_header *h,
                         const uint8_t **id, uint32_t *index, const uint8_t **data,
                         size_t *data_len);

size_t lgs_build_status(uint8_t *buf, size_t cap, uint64_t sender, uint32_t seq,
                        const uint8_t *id, uint64_t received, uint64_t total,
                        uint32_t chunks_done, uint32_t peers);
int lgs_parse_status(const uint8_t *buf, size_t len, lgs_header *h, const uint8_t **id,
                     uint64_t *received, uint64_t *total, uint32_t *chunks_done,
                     uint32_t *peers);

size_t lgs_build_cancel(uint8_t *buf, size_t cap, uint64_t sender, uint32_t seq,
                        const uint8_t *id, uint32_t reason);
int lgs_parse_cancel(const uint8_t *buf, size_t len, lgs_header *h, const uint8_t **id,
                     uint32_t *reason);

size_t lgs_build_cover_req(uint8_t *buf, size_t cap, uint64_t sender, uint32_t seq, uint32_t title_id);
int lgs_parse_cover_req(const uint8_t *buf, size_t len, lgs_header *h, uint32_t *title_id);
/* The cover's bytes follow the fixed part; format LGS_COVER_NONE with none. */
size_t lgs_build_cover_data(uint8_t *buf, size_t cap, uint64_t sender, uint32_t seq, uint32_t title_id,
                            uint32_t format, const uint8_t *data, size_t data_len);
int lgs_parse_cover_data(const uint8_t *buf, size_t len, lgs_header *h, uint32_t *title_id, uint32_t *format,
                         const uint8_t **data, size_t *data_len);

#endif
