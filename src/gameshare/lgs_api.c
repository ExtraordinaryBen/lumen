#include "lgs_api.h"

#include "lgs_port.h"
#include <string.h>

static size_t lgs_strnlen(const char *s, size_t max)
{
    size_t n = 0;
    while (n < max && s[n] != '\0') {
        n++;
    }
    return n;
}

static void lgs_api_id(lgs_json *j, const uint8_t *id)
{
    char hex[LGS_GAME_ID_LEN * 2u + 1u];
    lgs_id_hex(hex, id);
    lgs_json_str(j, hex);
}

static void lgs_api_title(lgs_json *j, const char *title)
{
    lgs_json_strn(j, title, lgs_strnlen(title, LGS_TITLE_LEN));
}

void lgs_api_error(lgs_json *j, const char *message)
{
    lgs_json_obj_begin(j);
    lgs_json_key(j, "error");
    lgs_json_str(j, message);
    lgs_json_obj_end(j);
}

void lgs_api_peers(lgs_json *j, const lgs_peer_table *peers, uint64_t now_ms)
{
    size_t i;

    lgs_json_obj_begin(j);
    lgs_json_key(j, "peers");
    lgs_json_arr_begin(j);
    for (i = 0; i < peers->count; i++) {
        const lgs_peer *p = &peers->peers[i];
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
        lgs_json_obj_begin(j);
        lgs_json_key(j, "name");
        lgs_json_strn(j, p->name, lgs_strnlen(p->name, LGS_NAME_LEN));
        lgs_json_key(j, "ip");
        lgs_json_strn(j, ip, n);
        lgs_json_key(j, "system");
        if (p->system == LGS_SYSTEM_XBOX360 || p->system == LGS_SYSTEM_XBOX || p->system == LGS_SYSTEM_PC) {
            lgs_json_str(j, p->system == LGS_SYSTEM_XBOX360 ? "xbox360" : p->system == LGS_SYSTEM_XBOX ? "xbox" : "pc");
        } else {
            lgs_json_null(j);
        }
        lgs_json_key(j, "games");
        {
            /* A package and the files in it are one game. */
            size_t k, games = 0;
            for (k = 0; k < p->game_count; k++) {
                games += (p->games[k].flags & LGS_GAME_BOXED) == 0u;
            }
            lgs_json_u64(j, games);
        }
        lgs_json_key(j, "seeder");
        lgs_json_bool(j, (p->caps & LGS_CAP_SEEDER) != 0u);
        lgs_json_key(j, "last_seen_ms");
        lgs_json_u64(j, now_ms >= p->last_seen ? now_ms - p->last_seen : 0u);
        lgs_json_obj_end(j);
    }
    lgs_json_arr_end(j);
    lgs_json_obj_end(j);
}

typedef struct {
    const lgs_game *game;
    uint32_t seeders;
    int local;
} lgs_catalog_row;

static lgs_catalog_row *lgs_catalog_find(lgs_catalog_row *rows, size_t n, const uint8_t *id)
{
    size_t i;

    for (i = 0; i < n; i++) {
        if (lgs_id_equal(rows[i].game->id, id)) {
            return &rows[i];
        }
    }
    return NULL;
}

const char *lgs_api_kind(const lgs_game *game)
{
    switch (game->content_type) {
    case 0x00007000u: return "god";
    case 0x000D0000u: return "arcade";
    case 0x00005000u: return "xbox";
    default: return (game->flags & LGS_GAME_XBE) ? "xbe" : "folder";
    }
}

/* One row per game id across this node and every seeder, in first-seen order. */
void lgs_api_catalog(lgs_json *j, const lgs_peer_table *peers, uint16_t system,
                     const lgs_game *local, size_t local_count, const uint8_t *downloading)
{
    size_t max = local_count + (size_t)LGS_MAX_PEERS * LGS_MAX_GAMES;
    lgs_catalog_row *rows = (lgs_catalog_row *)lgs_calloc(max, sizeof(*rows));
    size_t n = 0;
    size_t i;

    if (rows == NULL) {
        j->failed = 1;
        return;
    }
    for (i = 0; i < local_count; i++) {
        if (lgs_catalog_find(rows, n, local[i].id) == NULL) {
            rows[n].game = &local[i];
            rows[n].local = 1;
            n++;
        }
    }
    for (i = 0; i < peers->count; i++) {
        const lgs_peer *p = &peers->peers[i];
        size_t k;

        if (p->id == 0u || (p->caps & LGS_CAP_SEEDER) == 0u) {
            continue;
        }
        for (k = 0; k < p->game_count; k++) {
            lgs_catalog_row *row = lgs_catalog_find(rows, n, p->games[k].id);
            if (row == NULL && !lgs_game_listed(&p->games[k], system)) {
                continue;
            }
            if (row == NULL) {
                row = &rows[n++];
                row->game = &p->games[k];
            }
            row->seeders++;
        }
    }

    lgs_json_obj_begin(j);
    lgs_json_key(j, "games");
    lgs_json_arr_begin(j);
    for (i = 0; i < n; i++) {
        lgs_json_obj_begin(j);
        lgs_json_key(j, "id");
        lgs_api_id(j, rows[i].game->id);
        lgs_json_key(j, "title");
        lgs_api_title(j, rows[i].game->title);
        lgs_json_key(j, "size");
        lgs_json_u64(j, rows[i].game->size);
        lgs_json_key(j, "title_id");
        if (rows[i].game->title_id != 0u) {
            char hex[9];
            lgs_snprintf(hex, sizeof(hex), "%08X", (unsigned)rows[i].game->title_id);
            lgs_json_str(j, hex);
        } else {
            lgs_json_null(j);
        }
        lgs_json_key(j, "kind");
        lgs_json_str(j, lgs_api_kind(rows[i].game));
        lgs_json_key(j, "seeders");
        lgs_json_u64(j, rows[i].seeders);
        lgs_json_key(j, "local");
        lgs_json_bool(j, rows[i].local);
        lgs_json_key(j, "downloading");
        lgs_json_bool(j, downloading != NULL && lgs_id_equal(downloading, rows[i].game->id));
        lgs_json_obj_end(j);
    }
    lgs_json_arr_end(j);
    lgs_json_obj_end(j);
    lgs_free(rows);
}

void lgs_api_download(lgs_json *j, const lgs_dl_status *s)
{
    lgs_json_obj_begin(j);
    lgs_json_key(j, "state");
    lgs_json_str(j, s->state);
    lgs_json_key(j, "id");
    if (s->id != NULL) {
        lgs_api_id(j, s->id);
    } else {
        lgs_json_null(j);
    }
    lgs_json_key(j, "title");
    if (s->title != NULL) {
        lgs_api_title(j, s->title);
    } else {
        lgs_json_null(j);
    }
    lgs_json_key(j, "size");
    lgs_json_u64(j, s->size);
    lgs_json_key(j, "received");
    lgs_json_u64(j, s->received);
    lgs_json_key(j, "percent");
    lgs_json_u64(j, s->size > 0u ? s->received * 100u / s->size : 0u);
    lgs_json_key(j, "rate");
    lgs_json_u64(j, s->rate);
    lgs_json_key(j, "eta_s");
    if (s->rate > 0u && s->size > s->received) {
        lgs_json_u64(j, (s->size - s->received + s->rate - 1u) / s->rate);
    } else {
        lgs_json_null(j);
    }
    lgs_json_key(j, "chunks_done");
    lgs_json_u64(j, s->chunks_done);
    lgs_json_key(j, "chunk_count");
    lgs_json_u64(j, s->chunk_count);
    lgs_json_key(j, "seeders");
    lgs_json_u64(j, s->seeders);
    lgs_json_key(j, "path");
    if (s->path != NULL) {
        lgs_json_str(j, s->path);
    } else {
        lgs_json_null(j);
    }
    lgs_json_key(j, "error");
    if (s->error != NULL) {
        lgs_json_str(j, s->error);
    } else {
        lgs_json_null(j);
    }
    lgs_json_obj_end(j);
}
