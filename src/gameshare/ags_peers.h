#ifndef AGS_PEERS_H
#define AGS_PEERS_H

#include "ags_wire.h"

#define AGS_MAX_PEERS 16u
#define AGS_MAX_GAMES 256u
#define AGS_PEER_TIMEOUT_MS 15000u

typedef struct {
    uint64_t id;
    uint32_t ipv4;
    uint16_t port;
    uint16_t caps;
    char name[AGS_NAME_LEN];
    uint64_t last_seen;
    uint32_t seq;
    uint8_t pages;
    uint32_t pages_seen;
    size_t game_count;
    ags_game games[AGS_MAX_GAMES];
} ags_peer;

typedef struct {
    ags_peer peers[AGS_MAX_PEERS];
    size_t count;
} ags_peer_table;

typedef struct {
    uint64_t id;
    uint32_t ipv4;
    uint16_t port;
} ags_seed;

void ags_peers_init(ags_peer_table *table);
ags_peer *ags_peers_find(ags_peer_table *table, uint64_t id);
ags_peer *ags_peers_upsert(ags_peer_table *table, uint64_t id, uint32_t ipv4);
void ags_peers_hello(ags_peer_table *table, uint64_t id, uint32_t ipv4, uint16_t port,
                     uint16_t caps, const char *name, uint32_t seq, uint64_t now_ms);
void ags_peers_games(ags_peer_table *table, uint64_t id, uint8_t page, uint8_t pages,
                     const ags_game *games, size_t count, uint64_t now_ms);
size_t ags_peers_prune(ags_peer_table *table, uint64_t now_ms, uint64_t timeout_ms);
size_t ags_peers_seeders(const ags_peer_table *table, const uint8_t *game_id,
                         ags_seed out[AGS_MAX_PEERS]);
const ags_game *ags_peers_game(const ags_peer_table *table, const uint8_t *game_id,
                               ags_seed out[AGS_MAX_PEERS], size_t *seed_count);

#endif
