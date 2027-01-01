#include "lgs_peers.h"

#include <string.h>

void lgs_peers_init(lgs_peer_table *table)
{
    memset(table, 0, sizeof(*table));
}

lgs_peer *lgs_peers_find(lgs_peer_table *table, uint64_t id)
{
    size_t i;

    for (i = 0; i < table->count; i++) {
        if (table->peers[i].id == id) {
            return &table->peers[i];
        }
    }
    return NULL;
}

lgs_peer *lgs_peers_upsert(lgs_peer_table *table, uint64_t id, uint32_t ipv4)
{
    lgs_peer *peer = lgs_peers_find(table, id);
    size_t i;

    if (peer != NULL) {
        return peer;
    }
    if (table->count < LGS_MAX_PEERS) {
        peer = &table->peers[table->count++];
    } else {
        peer = &table->peers[0];
        for (i = 1; i < LGS_MAX_PEERS; i++) {
            if (table->peers[i].last_seen < peer->last_seen) {
                peer = &table->peers[i];
            }
        }
    }
    memset(peer, 0, sizeof(*peer));
    peer->id = id;
    peer->ipv4 = ipv4;
    return peer;
}

void lgs_peers_hello(lgs_peer_table *table, uint64_t id, uint32_t ipv4, uint16_t port,
                     uint16_t caps, uint16_t system, const char *name, uint32_t seq, uint64_t now_ms)
{
    lgs_peer *peer = lgs_peers_upsert(table, id, ipv4);

    peer->port = port;
    peer->caps = caps;
    peer->system = system;
    peer->ipv4 = ipv4;
    peer->seq = seq;
    peer->last_seen = now_ms;
    if (name != NULL) {
        size_t n = strlen(name);
        if (n >= LGS_NAME_LEN) {
            n = LGS_NAME_LEN - 1u;
        }
        memset(peer->name, 0, LGS_NAME_LEN);
        memcpy(peer->name, name, n);
    }
}

void lgs_peers_games(lgs_peer_table *table, uint64_t id, uint8_t page, uint8_t pages,
                     const lgs_game *games, size_t count, uint64_t now_ms)
{
    lgs_peer *peer = lgs_peers_find(table, id);
    size_t i;

    if (peer == NULL || count > LGS_INV_MAX) {
        return;
    }
    peer->last_seen = now_ms;
    if (page == 0) {
        peer->game_count = 0;
        peer->pages_seen = 0;
        peer->pages = pages;
    }
    if (page >= 32u) {
        return;
    }
    peer->pages_seen |= (uint32_t)1u << page;
    for (i = 0; i < count && peer->game_count < LGS_MAX_GAMES; i++) {
        size_t j;
        int found = 0;
        for (j = 0; j < peer->game_count; j++) {
            if (lgs_id_equal(peer->games[j].id, games[i].id)) {
                found = 1;
                break;
            }
        }
        if (!found) {
            peer->games[peer->game_count++] = games[i];
        }
    }
}

size_t lgs_peers_prune(lgs_peer_table *table, uint64_t now_ms, uint64_t timeout_ms)
{
    size_t i;
    size_t removed = 0;

    for (i = 0; i < table->count; i++) {
        lgs_peer *peer = &table->peers[i];
        uint64_t age = now_ms >= peer->last_seen ? now_ms - peer->last_seen : 0u;
        if (peer->id != 0u && age > timeout_ms) {
            memset(peer, 0, sizeof(*peer));
            removed++;
        }
    }
    return removed;
}

size_t lgs_peers_seeders(const lgs_peer_table *table, const uint8_t *game_id,
                         lgs_seed out[LGS_MAX_PEERS])
{
    size_t i;
    size_t n = 0;

    for (i = 0; i < table->count; i++) {
        const lgs_peer *peer = &table->peers[i];
        size_t j;

        if ((peer->caps & LGS_CAP_SEEDER) == 0u) {
            continue;
        }
        for (j = 0; j < peer->game_count; j++) {
            if (lgs_id_equal(peer->games[j].id, game_id)) {
                out[n].id = peer->id;
                out[n].ipv4 = peer->ipv4;
                out[n].port = peer->port;
                n++;
                break;
            }
        }
    }
    return n;
}

const lgs_game *lgs_peers_game(const lgs_peer_table *table, const uint8_t *game_id,
                               lgs_seed out[LGS_MAX_PEERS], size_t *seed_count)
{
    const lgs_game *result = NULL;
    size_t i;
    size_t n = 0;

    for (i = 0; i < table->count; i++) {
        const lgs_peer *peer = &table->peers[i];
        size_t j;

        if ((peer->caps & LGS_CAP_SEEDER) == 0u) {
            continue;
        }
        for (j = 0; j < peer->game_count; j++) {
            const lgs_game *game = &peer->games[j];
            if (!lgs_id_equal(game->id, game_id)) {
                continue;
            }
            if (result == NULL || game->size > result->size) {
                result = game;
            }
            if (out != NULL && n < LGS_MAX_PEERS) {
                out[n].id = peer->id;
                out[n].ipv4 = peer->ipv4;
                out[n].port = peer->port;
                n++;
            }
        }
    }
    if (seed_count != NULL) {
        *seed_count = n;
    }
    return result;
}
