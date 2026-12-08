#ifndef AGS_API_H
#define AGS_API_H

#include "ags_json.h"
#include "ags_peers.h"

/* JSON bodies of the control API, served by the node in Lumen and by agsd.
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
} ags_dl_status;

void ags_api_error(ags_json *j, const char *message);
void ags_api_peers(ags_json *j, const ags_peer_table *peers, uint64_t now_ms);
void ags_api_catalog(ags_json *j, const ags_peer_table *peers,
                     const ags_game *local, size_t local_count, const uint8_t *downloading);
void ags_api_download(ags_json *j, const ags_dl_status *s);
/* "god", "arcade", "xbox", or "folder" for a folder game, as Lumen's lumen.games() names kinds. */
const char *ags_api_kind(uint32_t content_type);

#endif
