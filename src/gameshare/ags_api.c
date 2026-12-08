#include "ags_api.h"

#include "ags_port.h"
#include <string.h>

static size_t ags_strnlen(const char *s, size_t max)
{
    size_t n = 0;
    while (n < max && s[n] != '\0') {
        n++;
    }
    return n;
}

static void ags_api_id(ags_json *j, const uint8_t *id)
{
    char hex[AGS_GAME_ID_LEN * 2u + 1u];
    ags_id_hex(hex, id);
    ags_json_str(j, hex);
}

static void ags_api_title(ags_json *j, const char *title)
{
    ags_json_strn(j, title, ags_strnlen(title, AGS_TITLE_LEN));
}

void ags_api_error(ags_json *j, const char *message)
{
    ags_json_obj_begin(j);
    ags_json_key(j, "error");
    ags_json_str(j, message);
    ags_json_obj_end(j);
}

void ags_api_peers(ags_json *j, const ags_peer_table *peers, uint64_t now_ms)
{
    size_t i;

    ags_json_obj_begin(j);
    ags_json_key(j, "peers");
    ags_json_arr_begin(j);
    for (i = 0; i < peers->count; i++) {
        const ags_peer *p = &peers->peers[i];
        char ip[16];
        size_t n = 0;
        int k;

        if (p->id == 0u) {
            continue;
        }
        for (k = 3; k >= 0; k--) {
            unsigned octet = (unsigned)((p->ipv4 >> (k * 8)) & 0xffu);
            if (octet >= 100u) {
                ip[n++] = (char)('0' + octet / 100u);
            }
            if (octet >= 10u) {
                ip[n++] = (char)('0' + octet / 10u % 10u);
            }
            ip[n++] = (char)('0' + octet % 10u);
            if (k > 0) {
                ip[n++] = '.';
            }
        }
        ags_json_obj_begin(j);
        ags_json_key(j, "name");
        ags_json_strn(j, p->name, ags_strnlen(p->name, AGS_NAME_LEN));
        ags_json_key(j, "ip");
        ags_json_strn(j, ip, n);
        ags_json_key(j, "games");
        ags_json_u64(j, p->game_count);
        ags_json_key(j, "seeder");
        ags_json_bool(j, (p->caps & AGS_CAP_SEEDER) != 0u);
        ags_json_key(j, "last_seen_ms");
        ags_json_u64(j, now_ms >= p->last_seen ? now_ms - p->last_seen : 0u);
        ags_json_obj_end(j);
    }
    ags_json_arr_end(j);
    ags_json_obj_end(j);
}

typedef struct {
    const ags_game *game;
    uint32_t seeders;
    int local;
} ags_catalog_row;

static ags_catalog_row *ags_catalog_find(ags_catalog_row *rows, size_t n, const uint8_t *id)
{
    size_t i;

    for (i = 0; i < n; i++) {
        if (ags_id_equal(rows[i].game->id, id)) {
            return &rows[i];
        }
    }
    return NULL;
}

const char *ags_api_kind(uint32_t content_type)
{
    switch (content_type) {
    case 0x00007000u: return "god";
    case 0x000D0000u: return "arcade";
    case 0x00005000u: return "xbox";
    default: return "folder";
    }
}

/* One row per game id across this node and every seeder, in first-seen order. */
void ags_api_catalog(ags_json *j, const ags_peer_table *peers,
                     const ags_game *local, size_t local_count, const uint8_t *downloading)
{
    size_t max = local_count + (size_t)AGS_MAX_PEERS * AGS_MAX_GAMES;
    ags_catalog_row *rows = (ags_catalog_row *)ags_calloc(max, sizeof(*rows));
    size_t n = 0;
    size_t i;

    if (rows == NULL) {
        j->failed = 1;
        return;
    }
    for (i = 0; i < local_count; i++) {
        if (ags_catalog_find(rows, n, local[i].id) == NULL) {
            rows[n].game = &local[i];
            rows[n].local = 1;
            n++;
        }
    }
    for (i = 0; i < peers->count; i++) {
        const ags_peer *p = &peers->peers[i];
        size_t k;

        if (p->id == 0u || (p->caps & AGS_CAP_SEEDER) == 0u) {
            continue;
        }
        for (k = 0; k < p->game_count; k++) {
            ags_catalog_row *row = ags_catalog_find(rows, n, p->games[k].id);
            if (row == NULL) {
                row = &rows[n++];
                row->game = &p->games[k];
            }
            row->seeders++;
        }
    }

    ags_json_obj_begin(j);
    ags_json_key(j, "games");
    ags_json_arr_begin(j);
    for (i = 0; i < n; i++) {
        ags_json_obj_begin(j);
        ags_json_key(j, "id");
        ags_api_id(j, rows[i].game->id);
        ags_json_key(j, "title");
        ags_api_title(j, rows[i].game->title);
        ags_json_key(j, "size");
        ags_json_u64(j, rows[i].game->size);
        ags_json_key(j, "title_id");
        if (rows[i].game->title_id != 0u) {
            char hex[9];
            ags_snprintf(hex, sizeof(hex), "%08X", (unsigned)rows[i].game->title_id);
            ags_json_str(j, hex);
        } else {
            ags_json_null(j);
        }
        ags_json_key(j, "kind");
        ags_json_str(j, ags_api_kind(rows[i].game->content_type));
        ags_json_key(j, "seeders");
        ags_json_u64(j, rows[i].seeders);
        ags_json_key(j, "local");
        ags_json_bool(j, rows[i].local);
        ags_json_key(j, "downloading");
        ags_json_bool(j, downloading != NULL && ags_id_equal(downloading, rows[i].game->id));
        ags_json_obj_end(j);
    }
    ags_json_arr_end(j);
    ags_json_obj_end(j);
    ags_free(rows);
}

void ags_api_download(ags_json *j, const ags_dl_status *s)
{
    ags_json_obj_begin(j);
    ags_json_key(j, "state");
    ags_json_str(j, s->state);
    ags_json_key(j, "id");
    if (s->id != NULL) {
        ags_api_id(j, s->id);
    } else {
        ags_json_null(j);
    }
    ags_json_key(j, "title");
    if (s->title != NULL) {
        ags_api_title(j, s->title);
    } else {
        ags_json_null(j);
    }
    ags_json_key(j, "size");
    ags_json_u64(j, s->size);
    ags_json_key(j, "received");
    ags_json_u64(j, s->received);
    ags_json_key(j, "percent");
    ags_json_u64(j, s->size > 0u ? s->received * 100u / s->size : 0u);
    ags_json_key(j, "rate");
    ags_json_u64(j, s->rate);
    ags_json_key(j, "eta_s");
    if (s->rate > 0u && s->size > s->received) {
        ags_json_u64(j, (s->size - s->received + s->rate - 1u) / s->rate);
    } else {
        ags_json_null(j);
    }
    ags_json_key(j, "chunks_done");
    ags_json_u64(j, s->chunks_done);
    ags_json_key(j, "chunk_count");
    ags_json_u64(j, s->chunk_count);
    ags_json_key(j, "seeders");
    ags_json_u64(j, s->seeders);
    ags_json_key(j, "path");
    if (s->path != NULL) {
        ags_json_str(j, s->path);
    } else {
        ags_json_null(j);
    }
    ags_json_key(j, "error");
    if (s->error != NULL) {
        ags_json_str(j, s->error);
    } else {
        ags_json_null(j);
    }
    ags_json_obj_end(j);
}
