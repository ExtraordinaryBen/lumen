#ifndef LGS_API_H
#define LGS_API_H

#include "lgs_json.h"
#include "lgs_peers.h"

/* JSON bodies of the control API, served by the node in Lumen and by lgsd.
 * See docs/gameshare/API.md for the contract. */

typedef struct {
    const char *state;
    const uint8_t *id;
    const char *title;
    uint64_t size;
    uint64_t received;
    uint64_t rate;
    uint32_t chunks_done;
    uint32_t chunk_count;
    uint32_t seeders;
    const char *path;
    const char *error;
} lgs_dl_status;

void lgs_api_error(lgs_json *j, const char *message);
void lgs_api_peers(lgs_json *j, const lgs_peer_table *peers, uint64_t now_ms);
/* The local games, and the peers' that a node on system is offered (lgs_game_for). */
void lgs_api_catalog(lgs_json *j, const lgs_peer_table *peers, uint16_t system,
                     const lgs_game *local, size_t local_count, const uint8_t *downloading);
void lgs_api_download(lgs_json *j, const lgs_dl_status *s);
/* "god", "arcade", "xbox", "xbe" for a folder game with a default.xbe, or "folder" for another. */
const char *lgs_api_kind(const lgs_game *game);

#endif
