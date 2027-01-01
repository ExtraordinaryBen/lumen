#ifndef LGS_PEERS_H
#define LGS_PEERS_H

#include "lgs_wire.h"

#define LGS_MAX_PEERS 16u
#define LGS_MAX_GAMES 256u
#define LGS_PEER_TIMEOUT_MS 15000u

typedef struct {
    uint64_t id;
    uint32_t ipv4;
    uint16_t port;
    uint16_t caps;
    uint16_t system;
    char name[LGS_NAME_LEN];
    uint64_t last_seen;
    uint32_t seq;
    uint8_t pages;
    uint32_t pages_seen;
    size_t game_count;
    lgs_game games[LGS_MAX_GAMES];
} lgs_peer;

typedef struct {
    lgs_peer peers[LGS_MAX_PEERS];
    size_t count;
} lgs_peer_table;

typedef struct {
    uint64_t id;
    uint32_t ipv4;
    uint16_t port;
} lgs_seed;

void lgs_peers_init(lgs_peer_table *table);
lgs_peer *lgs_peers_find(lgs_peer_table *table, uint64_t id);
lgs_peer *lgs_peers_upsert(lgs_peer_table *table, uint64_t id, uint32_t ipv4);
void lgs_peers_hello(lgs_peer_table *table, uint64_t id, uint32_t ipv4, uint16_t port,
                     uint16_t caps, uint16_t system, const char *name, uint32_t seq, uint64_t now_ms);
void lgs_peers_games(lgs_peer_table *table, uint64_t id, uint8_t page, uint8_t pages,
                     const lgs_game *games, size_t count, uint64_t now_ms);
size_t lgs_peers_prune(lgs_peer_table *table, uint64_t now_ms, uint64_t timeout_ms);
size_t lgs_peers_seeders(const lgs_peer_table *table, const uint8_t *game_id,
                         lgs_seed out[LGS_MAX_PEERS]);
const lgs_game *lgs_peers_game(const lgs_peer_table *table, const uint8_t *game_id,
                               lgs_seed out[LGS_MAX_PEERS], size_t *seed_count);

#endif
