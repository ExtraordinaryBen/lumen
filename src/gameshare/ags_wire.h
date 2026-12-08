#ifndef AGS_WIRE_H
#define AGS_WIRE_H

#include <stddef.h>
#include <stdint.h>

#define AGS_VERSION 5
#define AGS_UDP_PORT 49700
#define AGS_TCP_PORT 49701
#define AGS_MAX_PACKET (2u << 20)
#define AGS_MAX_UDP_PACKET 65507u
#define AGS_HEADER_LEN 24u

#define AGS_CAP_SEEDER 0x01u
#define AGS_CAP_LEECHER 0x02u

/* Header flags. A HELLO with AGS_HDR_REPLY set is an answer and must not be answered. */
#define AGS_HDR_REPLY 0x0001u

#define AGS_CANCEL_NOT_FOUND 1u
#define AGS_CANCEL_IO 2u

/* Game record flags. SHARED is set on every game a node shares. CONTENT marks a content package (Games on Demand,
 * arcade, original Xbox): its manifest's paths are "<title ID>/<type>/...", and a download goes into the console's
 * content folder as they are, rather than into a folder of its own named after the game. */
#define AGS_GAME_SHARED 0x01u
#define AGS_GAME_CONTENT 0x02u

#define AGS_GAME_ID_LEN 16u
#define AGS_TITLE_LEN 64u
#define AGS_NAME_LEN 32u
#define AGS_MIN_CHUNK_SIZE 262144u
#define AGS_MAX_CHUNK_SIZE 1048576u
#define AGS_TARGET_CHUNKS 65536u
#define AGS_GAME_REC_LEN 104u
#define AGS_INV_MAX 8u
#define AGS_INV_PAGE_LEN 8u

#define AGS_HELLO_PAYLOAD_LEN 40u
#define AGS_WANT_PAYLOAD_LEN 32u
#define AGS_HAVE_FIXED_LEN 32u
#define AGS_CHUNK_REQ_PAYLOAD_LEN 24u
#define AGS_CHUNK_DATA_FIXED_LEN 32u
#define AGS_STATUS_PAYLOAD_LEN 40u
#define AGS_CANCEL_PAYLOAD_LEN 24u
#define AGS_COVER_REQ_PAYLOAD_LEN 8u
#define AGS_COVER_DATA_FIXED_LEN 8u
/* The largest cover a node sends or takes. */
#define AGS_MAX_COVER (1024u * 1024u)
/* A cover's format in COVER_DATA: none (the node has none for that title), JPEG or PNG. */
#define AGS_COVER_NONE 0u
#define AGS_COVER_JPEG 1u
#define AGS_COVER_PNG 2u

enum ags_msg_type {
    AGS_MSG_HELLO = 0x01,
    AGS_MSG_INVENTORY = 0x02,
    AGS_MSG_BYE = 0x03,
    AGS_MSG_WANT = 0x10,
    AGS_MSG_HAVE = 0x11,
    AGS_MSG_CHUNK_REQ = 0x12,
    AGS_MSG_CHUNK_DATA = 0x13,
    AGS_MSG_STATUS = 0x14,
    AGS_MSG_CANCEL = 0x15,
    AGS_MSG_MANIFEST = 0x16,
    AGS_MSG_COVER_REQ = 0x17,
    AGS_MSG_COVER_DATA = 0x18
};

typedef struct {
    uint8_t id[AGS_GAME_ID_LEN];
    char title[AGS_TITLE_LEN];
    uint64_t size;
    uint32_t flags;
    uint32_t chunk_size;
    /* The title it is, 0 when not known (a folder game whose .xex isn't read); and for a content package its type,
     * 0x00007000 Games on Demand, 0x000D0000 arcade, 0x00005000 original Xbox, or 0 for a folder game. */
    uint32_t title_id;
    uint32_t content_type;
} ags_game;

typedef struct {
    uint8_t magic[4];
    uint8_t version;
    uint8_t type;
    uint16_t flags;
    uint32_t length;
    uint64_t sender;
    uint32_t seq;
} ags_header;

void ags_put16(uint8_t *p, uint16_t v);
void ags_put32(uint8_t *p, uint32_t v);
void ags_put64(uint8_t *p, uint64_t v);
uint16_t ags_get16(const uint8_t *p);
uint32_t ags_get32(const uint8_t *p);
uint64_t ags_get64(const uint8_t *p);
uint32_t ags_crc32(const void *data, size_t len);
int ags_id_equal(const uint8_t *a, const uint8_t *b);
void ags_id_copy(uint8_t *dst, const uint8_t *src);
size_t ags_id_hex(char out[AGS_GAME_ID_LEN * 2u + 1u], const uint8_t *id);
int ags_id_from_hex(uint8_t id[AGS_GAME_ID_LEN], const char *hex);

uint8_t *ags_packet_init(uint8_t *buf, size_t cap, uint8_t type, uint64_t sender, uint32_t seq);
void ags_packet_finish(uint8_t *buf, size_t len);
void ags_packet_set_flags(uint8_t *buf, uint16_t flags);
int ags_header_read(const uint8_t *buf, size_t len, ags_header *out);

size_t ags_build_hello(uint8_t *buf, size_t cap, uint64_t sender, uint32_t seq,
                       uint16_t port, uint16_t caps, const char *name);
int ags_parse_hello(const uint8_t *buf, size_t len, ags_header *h,
                    uint16_t *port, uint16_t *caps, char name[AGS_NAME_LEN]);

size_t ags_build_inventory(uint8_t *buf, size_t cap, uint64_t sender, uint32_t seq,
                           uint8_t page, uint8_t pages,
                           const ags_game *games, size_t count);
int ags_parse_inventory(const uint8_t *buf, size_t len, ags_header *h,
                        uint8_t *page, uint8_t *pages,
                        ags_game games[AGS_INV_MAX], size_t *count);

size_t ags_build_bye(uint8_t *buf, size_t cap, uint64_t sender, uint32_t seq);

size_t ags_build_want(uint8_t *buf, size_t cap, uint64_t sender, uint32_t seq,
                      const uint8_t *id, uint64_t size, uint32_t chunk_size, uint32_t flags);
int ags_parse_want(const uint8_t *buf, size_t len, ags_header *h, const uint8_t **id,
                   uint64_t *size, uint32_t *chunk_size, uint32_t *flags);

size_t ags_build_have(uint8_t *buf, size_t cap, uint64_t sender, uint32_t seq,
                      const uint8_t *id, uint64_t size, uint32_t chunk_size,
                      const uint8_t *bitmap, uint32_t chunk_count);
int ags_parse_have(const uint8_t *buf, size_t len, ags_header *h, const uint8_t **id,
                   uint64_t *size, uint32_t *chunk_size, uint32_t *chunk_count,
                   const uint8_t **bitmap, size_t *bitmap_len);

size_t ags_build_chunk_req(uint8_t *buf, size_t cap, uint64_t sender, uint32_t seq,
                           const uint8_t *id, uint32_t index);
int ags_parse_chunk_req(const uint8_t *buf, size_t len, ags_header *h,
                        const uint8_t **id, uint32_t *index);

size_t ags_build_chunk_data(uint8_t *buf, size_t cap, uint64_t sender, uint32_t seq,
                            const uint8_t *id, uint32_t index,
                            const uint8_t *data, size_t data_len);
int ags_parse_chunk_data(const uint8_t *buf, size_t len, ags_header *h,
                         const uint8_t **id, uint32_t *index, const uint8_t **data,
                         size_t *data_len);

size_t ags_build_status(uint8_t *buf, size_t cap, uint64_t sender, uint32_t seq,
                        const uint8_t *id, uint64_t received, uint64_t total,
                        uint32_t chunks_done, uint32_t peers);
int ags_parse_status(const uint8_t *buf, size_t len, ags_header *h, const uint8_t **id,
                     uint64_t *received, uint64_t *total, uint32_t *chunks_done,
                     uint32_t *peers);

size_t ags_build_cancel(uint8_t *buf, size_t cap, uint64_t sender, uint32_t seq,
                        const uint8_t *id, uint32_t reason);
int ags_parse_cancel(const uint8_t *buf, size_t len, ags_header *h, const uint8_t **id,
                     uint32_t *reason);

size_t ags_build_cover_req(uint8_t *buf, size_t cap, uint64_t sender, uint32_t seq, uint32_t title_id);
int ags_parse_cover_req(const uint8_t *buf, size_t len, ags_header *h, uint32_t *title_id);
/* The cover's bytes follow the fixed part; format AGS_COVER_NONE with none. */
size_t ags_build_cover_data(uint8_t *buf, size_t cap, uint64_t sender, uint32_t seq, uint32_t title_id,
                            uint32_t format, const uint8_t *data, size_t data_len);
int ags_parse_cover_data(const uint8_t *buf, size_t len, ags_header *h, uint32_t *title_id, uint32_t *format,
                         const uint8_t **data, size_t *data_len);

#endif
