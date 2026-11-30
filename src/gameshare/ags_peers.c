#include "ags_peers.h"

#include <string.h>

void ags_peers_init(ags_peer_table *table)
{
    memset(table, 0, sizeof(*table));
}

ags_peer *ags_peers_find(ags_peer_table *table, uint64_t id)
{
    size_t i;

    for (i = 0; i < table->count; i++) {
        if (table->peers[i].id == id) {
            return &table->peers[i];
        }
    }
    return NULL;
}

ags_peer *ags_peers_upsert(ags_peer_table *table, uint64_t id, uint32_t ipv4)
{
    ags_peer *peer = ags_peers_find(table, id);
    size_t i;

    if (peer != NULL) {
        return peer;
    }
    if (table->count < AGS_MAX_PEERS) {
        peer = &table->peers[table->count++];
    } else {
        peer = &table->peers[0];
        for (i = 1; i < AGS_MAX_PEERS; i++) {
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

void ags_peers_hello(ags_peer_table *table, uint64_t id, uint32_t ipv4, uint16_t port,
                     uint16_t caps, const char *name, uint32_t seq, uint64_t now_ms)
{
    ags_peer *peer = ags_peers_upsert(table, id, ipv4);

    peer->port = port;
    peer->caps = caps;
    peer->ipv4 = ipv4;
    peer->seq = seq;
    peer->last_seen = now_ms;
    if (name != NULL) {
        size_t n = strlen(name);
        if (n >= AGS_NAME_LEN) {
            n = AGS_NAME_LEN - 1u;
        }
        memset(peer->name, 0, AGS_NAME_LEN);
        memcpy(peer->name, name, n);
    }
}

void ags_peers_games(ags_peer_table *table, uint64_t id, uint8_t page, uint8_t pages,
                     const ags_game *games, size_t count, uint64_t now_ms)
{
    ags_peer *peer = ags_peers_find(table, id);
    size_t i;

    if (peer == NULL || count > AGS_INV_MAX) {
        return;
    }
    peer->last_seen = now_ms;
    if (page == 0) {
        peer->game_count = 0;
        peer->pages_seen = 0;
        peer->pages = pages;
    }
    if (page >= 8u) {
        return;
    }
    peer->pages_seen = (uint8_t)(peer->pages_seen | (uint8_t)(1u << page));
    for (i = 0; i < count && peer->game_count < AGS_MAX_GAMES; i++) {
        size_t j;
        int found = 0;
        for (j = 0; j < peer->game_count; j++) {
            if (ags_id_equal(peer->games[j].id, games[i].id)) {
                found = 1;
                break;
            }
        }
        if (!found) {
            peer->games[peer->game_count++] = games[i];
        }
    }
}

size_t ags_peers_prune(ags_peer_table *table, uint64_t now_ms, uint64_t timeout_ms)
{
    size_t i;
    size_t removed = 0;

    for (i = 0; i < table->count; i++) {
        ags_peer *peer = &table->peers[i];
        uint64_t age = now_ms >= peer->last_seen ? now_ms - peer->last_seen : 0u;
        if (peer->id != 0u && age > timeout_ms) {
            memset(peer, 0, sizeof(*peer));
            removed++;
        }
    }
    return removed;
}

size_t ags_peers_seeders(const ags_peer_table *table, const uint8_t *game_id,
                         ags_seed out[AGS_MAX_PEERS])
{
    size_t i;
    size_t n = 0;

    for (i = 0; i < table->count; i++) {
        const ags_peer *peer = &table->peers[i];
        size_t j;

        if ((peer->caps & AGS_CAP_SEEDER) == 0u) {
            continue;
        }
        for (j = 0; j < peer->game_count; j++) {
            if (ags_id_equal(peer->games[j].id, game_id)) {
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

const ags_game *ags_peers_game(const ags_peer_table *table, const uint8_t *game_id,
                               ags_seed out[AGS_MAX_PEERS], size_t *seed_count)
{
    const ags_game *result = NULL;
    size_t i;
    size_t n = 0;

    for (i = 0; i < table->count; i++) {
        const ags_peer *peer = &table->peers[i];
        size_t j;

        if ((peer->caps & AGS_CAP_SEEDER) == 0u) {
            continue;
        }
        for (j = 0; j < peer->game_count; j++) {
            const ags_game *game = &peer->games[j];
            if (!ags_id_equal(game->id, game_id)) {
                continue;
            }
            if (result == NULL || game->size > result->size) {
                result = game;
            }
            if (out != NULL && n < AGS_MAX_PEERS) {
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
