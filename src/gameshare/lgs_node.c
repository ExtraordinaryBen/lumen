#include "lgs_disc.h"
#include "lgs_node.h"
#include "lgs_isvr.h"
#include "lgs_api.h"
#include "lgs_http.h"
#include "lgs_json.h"
#include "lgs_manifest.h"
#include "lgs_port.h"
#include "lgs_sha256.h"
#include "lgs_transfer.h"
#include "lgs_wire.h"

#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define LGS_MAX_CONNS 32
#define LGS_MAX_LOCAL 256
#define LGS_MAX_SEEDS LGS_NODE_MAX_SEEDS
#define LGS_ANNOUNCE_MS 5000u
#define LGS_SEARCH_MS 2000u
#define LGS_TIMEOUT_CHECK_MS 500u
#define LGS_MAX_HTTP 8
#define LGS_HTTP_TIMEOUT_MS 5000u
#define LGS_RATE_MS 1000u
/* Covers: how often a console is asked for some, how many at a time, how long one none of them had waits to be
 * asked again (another console is asked meanwhile), how long a covers connection may take, and misses remembered. */
#define LGS_COVER_EVERY_MS 10000u
#define LGS_COVERS_PER_ASK 8u
#define LGS_COVER_RETRY_MS 180000u
#define LGS_COVER_CONN_MS 20000u
/* During long work on a download's files, how often the node announces itself and answers (breathe). */
#define LGS_BREATHE_MS 100u
#define LGS_MAX_BOXED 64
/* After giving way to another console, how long until a package's id is tried again. */
#define LGS_BOXED_AGAIN_MS 3000u
/* A console being served that takes nothing for this long is gone. */
#define LGS_SEND_STALL_MS 15000u
#define LGS_MAX_COVER_MISSES 512u
/* How often what's come of a download is noted, for carrying on after the node's end; and how long a download no
 * console shares is looked for before one waiting that a console does share goes first. */
#define LGS_PROGRESS_MS 2000u
#define LGS_ROTATE_MS 20000u
/* The progress note: "LGSP", its version, the game's id, its size, chunk size and chunk count, then a bit a chunk. */
#define LGS_PROGRESS_MAGIC "LGSP"
#define LGS_PROGRESS_VERSION 1u
#define LGS_PROGRESS_FIXED 40u

/* A client downloads; a covers connection asks a console for covers, a few at a time, and closes once answered. */
enum conn_role { LGS_ROLE_SERVER, LGS_ROLE_CLIENT, LGS_ROLE_COVERS };
enum conn_state { LGS_CONN_ACTIVE, LGS_CONN_CONNECTING };
enum dl_state {
    LGS_DL_IDLE,
    LGS_DL_SEARCHING,
    LGS_DL_ACTIVE,
    LGS_DL_VERIFYING,
    LGS_DL_DONE,
    LGS_DL_FAILED
};

typedef struct {
    lgs_sock sock;
    int role;
    int state;
    uint64_t peer_id;
    int source;
    int manifest_ok;
    int have_ok;
    uint8_t hdr[LGS_HEADER_LEN];
    size_t hdr_got;
    uint8_t *body;
    size_t body_got;
    size_t body_cap;
    /* A served connection's answer still going out; its next message is read once this is sent. */
    uint8_t *out;
    size_t out_len;
    size_t out_off;
    uint32_t out_ms;
    /* A covers connection's titles asked for, how many answered, and when it opened. */
    uint32_t covers[LGS_COVERS_PER_ASK];
    uint32_t covers_count;
    uint32_t covers_answered;
    uint32_t started_ms;
} lgs_conn;

typedef struct {
    lgs_sock sock;
    uint32_t start_ms;
    char in[LGS_HTTP_MAX_REQUEST];
    size_t in_len;
    char *out;
    size_t out_len;
    size_t out_off;
} lgs_http_conn;

/* A shared game: the files under dir (a folder game) or under one <title ID>/<type> folder in dir (content packages,
 * LGS_GAME_CONTENT), whose paths relative to dir, in manifest order, form the byte stream. */
typedef struct {
    lgs_game rec;
    lgs_manifest manifest;
    char dir[LGS_PATH_CAP];
    /* The folder in dir its files are under, "" for all of dir; and its files' stamp (lgs_known_game). */
    char start[LGS_MAX_PATH + 1u];
    uint8_t stamp[LGS_GAME_ID_LEN];
    /* The package's disc its files are in; NULL for files of their own. */
    lgs_disc *disc;
} lgs_local;

/* An original Xbox game's package, whose files are shared as a folder game too, for original Xboxes. Opening one and
 * working out its id read much of it, so a scan only notes it and share_boxed does that once the node is up. */
typedef struct {
    char package[LGS_PATH_CAP];
    /* Whether the scan now running has found it, and whether it has stayed as it is since the scan before. */
    int seen;
    int settled;
    int failed;
    /* Its files once listed (until then only dir, start, stamp and rec's title are set), and whether it has its id. */
    int listed;
    int shared;
    lgs_local *g;
} lgs_boxed;

struct lgs_node {
    uint64_t id;
    uint32_t seq;
    uint16_t system;
    char name[LGS_NAME_LEN];
    char share[LGS_PATH_CAP];
    char share_display[LGS_PATH_CAP];
    /* Where content packages are downloaded to: the config's, or the share. */
    char content[LGS_PATH_CAP];
    /* Every folder shared, each once: the share, the content folder, then the config's others. */
    char folders[LGS_NODE_MAX_FOLDERS][LGS_PATH_CAP];
    size_t folder_count;
    lgs_title_fn title_fn;
    void *title_ctx;
    lgs_stop_fn stop_fn;
    void *stop_ctx;
    /* Ids from an earlier run, and who keeps them; how many ids the last scan worked out, and how many it kept. */
    lgs_known_game *kept;
    size_t kept_count;
    lgs_scanned_fn scanned_fn;
    void *scanned_ctx;
    size_t ids_worked;
    size_t ids_kept;
    /* Covers: their folder, empty for none; titles none of the asked consoles had, and when to ask again; when to
     * ask next, which console next, and how many have come. */
    char covers_dir[LGS_PATH_CAP];
    struct {
        uint32_t title_id;
        uint32_t retry_ms;
    } cover_misses[LGS_MAX_COVER_MISSES];
    size_t cover_miss_count;
    uint32_t next_cover;
    size_t cover_peer;
    uint32_t covers_received;
    /* Rescans: how often, when next, and the games the last one found that aren't shared yet, waiting to be found
     * unchanged again. */
    unsigned rescan_ms;
    uint32_t next_rescan;
    lgs_local *pending[LGS_MAX_LOCAL];
    size_t pending_count;
    uint32_t http_ip;
    /* The API is meant for this machine alone but listens on every address, as the 360 can't bind 127.0.0.1
     * (xsdk docs/GUIDE.md, "Loopback"): connections from elsewhere are closed as they come. */
    int http_loopback_check;
    uint16_t udp_port;
    uint16_t tcp_port;
    uint32_t broadcast;
    lgs_seed seeds[LGS_MAX_SEEDS];
    size_t seed_count;
    uint16_t http_port;
    unsigned throttle_ms;
    lgs_sock udp;
    lgs_sock listener;
    lgs_sock http_sock;
    uint16_t isvr_port;
    lgs_isvr *isvr;
    lgs_peer_table peers;
    lgs_local *local[LGS_MAX_LOCAL];
    size_t local_count;
    int dl_state;
    uint8_t want_id[LGS_GAME_ID_LEN];
    lgs_game want;
    lgs_manifest dl_manifest;
    int dl_have_manifest;
    char dl_dir[LGS_PATH_CAP];
    char dl_path[LGS_PATH_CAP];
    char dl_error[128];
    uint64_t dl_received;
    uint64_t dl_rate;
    uint64_t rate_mark_bytes;
    uint32_t rate_mark_ms;
    lgs_transfer xfer;
    /* When what's come is noted next, and how many chunks had come when it last was. */
    uint32_t next_progress;
    uint32_t progress_done;
    /* Downloads waiting their turn, and who keeps them; when the download running started looking for consoles. */
    lgs_queued queue[LGS_NODE_MAX_QUEUE];
    size_t queue_count;
    lgs_queue_fn queue_fn;
    void *queue_ctx;
    uint32_t search_since;
    uint16_t sources_used;
    lgs_conn *conns[LGS_MAX_CONNS];
    lgs_http_conn *http[LGS_MAX_HTTP];
    uint32_t next_announce;
    lgs_boxed *boxed[LGS_MAX_BOXED];
    size_t boxed_count;
    uint32_t next_boxed;
    int rescanning;
    uint32_t next_breath;
    int breathing;
    uint32_t next_search;
    uint32_t next_timeout_check;
};

typedef struct {
    const char *dir;
    const lgs_manifest *m;
    lgs_node *app; /* breathes between reads; NULL not to */
    lgs_disc *disc; /* the files are in it; NULL for files in dir */
    int gives_way; /* fails when another console wants the node, or a stop is asked */
} dir_ctx;

static void dl_fail(lgs_node *app);
static int dl_busy(const lgs_node *app);
static void breathe(lgs_node *app);
static void report_queue(lgs_node *app);

static uint64_t make_id(const char *name)
{
    uint64_t v = 0x9e3779b97f4a7c15ULL;
    size_t i;
    for (i = 0; name[i] != '\0'; i++) {
        v ^= (uint64_t)(unsigned char)name[i];
        v *= 1099511628211ULL;
    }
    v ^= (uint64_t)(uintptr_t)&v << 32;   /* stack address differs per process */
    v ^= (uint64_t)lgs_plat_now_ms();
    return v == 0u ? 1u : v;
}

/* ---- files ---- */

/* Reads or writes `len` bytes of a game's byte stream, crossing file boundaries. */
static int span_io(const char *dir, const lgs_manifest *m, uint64_t offset,
                   uint8_t *buf, size_t len, int writing)
{
    while (len > 0u) {
        char path[LGS_PATH_CAP];
        size_t index;
        uint64_t foff;
        size_t n;
        lgs_fh f;
        int rc;

        if (lgs_manifest_locate(m, offset, &index, &foff) != 0 ||
            lgs_path_join(path, sizeof(path), dir, lgs_manifest_path(m, index)) != 0) {
            return -1;
        }
        n = m->files[index].size - foff < len ? (size_t)(m->files[index].size - foff) : len;
        f = lgs_file_open(path, writing ? LGS_OPEN_WRITE : LGS_OPEN_READ);
        if (f == LGS_FH_NONE) {
            return -1;
        }
        rc = writing ? lgs_file_write_at(f, buf, n, foff) : lgs_file_read_at(f, buf, n, foff);
        lgs_file_close(f);
        if (rc != 0) {
            return -1;
        }
        offset += n;
        buf += n;
        len -= n;
    }
    return 0;
}

/* span_io's reading, for any game shared. */
static int local_read(lgs_local *g, uint64_t offset, uint8_t *buf, size_t len)
{
    int rc = 0;

    if (g->disc == NULL) {
        return span_io(g->dir, &g->manifest, offset, buf, len, 0);
    }
    while (rc == 0 && len > 0u) {
        size_t index;
        uint64_t foff;
        size_t n;

        if (lgs_manifest_locate(&g->manifest, offset, &index, &foff) != 0) {
            rc = -1;
            break;
        }
        n = g->manifest.files[index].size - foff < len ? (size_t)(g->manifest.files[index].size - foff) : len;
        rc = lgs_disc_read(g->disc, g->manifest.files[index].sector, foff, buf, n);
        offset += n;
        buf += n;
        len -= n;
    }
    lgs_disc_rest(g->disc);
    return rc;
}

static int wanted_elsewhere(lgs_node *app);

static int dir_read(void *ctx, size_t index, uint64_t offset, void *buf, size_t len)
{
    const dir_ctx *d = (const dir_ctx *)ctx;
    char path[LGS_PATH_CAP];
    lgs_fh f;
    int rc;

    if (d->app != NULL) {
        breathe(d->app);
        if (d->gives_way && wanted_elsewhere(d->app)) {
            return -1;
        }
    }
    if (d->disc != NULL) {
        return lgs_disc_read(d->disc, d->m->files[index].sector, offset, buf, len);
    }
    if (lgs_path_join(path, sizeof(path), d->dir, lgs_manifest_path(d->m, index)) != 0) {
        return -1;
    }
    f = lgs_file_open(path, LGS_OPEN_READ);
    if (f == LGS_FH_NONE) {
        return -1;
    }
    rc = lgs_file_read_at(f, buf, len, offset);
    lgs_file_close(f);
    return rc;
}

/* Each file's path, size and date hashed, and the hashes' first bytes XORed into stamp: the same files give the same
 * stamp whatever order the folder lists them in. */
static void stamp_file(uint8_t stamp[LGS_GAME_ID_LEN], const char *rel, size_t rel_len, uint64_t size, int64_t mtime)
{
    lgs_sha256 sha;
    uint8_t digest[LGS_SHA256_LEN];
    uint8_t tmp[8];
    size_t i;

    lgs_sha256_init(&sha);
    lgs_sha256_update(&sha, rel, rel_len);
    lgs_put64(tmp, size);
    lgs_sha256_update(&sha, tmp, 8u);
    lgs_put64(tmp, (uint64_t)mtime);
    lgs_sha256_update(&sha, tmp, 8u);
    lgs_sha256_final(&sha, digest);
    for (i = 0; i < LGS_GAME_ID_LEN; i++) {
        stamp[i] ^= digest[i];
    }
}

/* Collects regular files under root/rel, stamping each into stamp. Symlinks and special files are skipped so a
 * share cannot point outside itself. */
static int walk_dir(lgs_manifest *m, uint8_t stamp[LGS_GAME_ID_LEN], const char *root, char *rel, size_t rel_len)
{
    char path[LGS_PATH_CAP];
    char name[LGS_MAX_NAME + 2u];
    lgs_dir *dir;
    int more;
    int rc = 0;

    if (rel_len == 0u) {
        lgs_snprintf(path, sizeof(path), "%s", root);
    } else if (lgs_path_join(path, sizeof(path), root, rel) != 0) {
        return -1;
    }
    dir = lgs_dir_open(path);
    if (dir == NULL) {
        return -1;
    }
    while (rc == 0 && (more = lgs_dir_next(dir, name, sizeof(name))) != 0) {
        size_t n = strlen(name);
        size_t child_len = rel_len == 0u ? n : rel_len + 1u + n;
        char full[LGS_PATH_CAP];
        uint64_t size = 0;
        int64_t mtime = 0;
        int kind;

        if (more < 0 || child_len > LGS_MAX_PATH) {
            rc = -1;
            break;
        }
        if (rel_len == 0u) {
            memcpy(rel, name, n + 1u);
        } else {
            rel[rel_len] = '/';
            memcpy(rel + rel_len + 1u, name, n + 1u);
        }
        kind = lgs_path_join(full, sizeof(full), root, rel) != 0 ? LGS_KIND_NONE :
               lgs_path_info(full, &size, &mtime);
        if (kind == LGS_KIND_NONE) {
            rc = -1;
        } else if (kind == LGS_KIND_DIR) {
            rc = walk_dir(m, stamp, root, rel, child_len);
        } else if (kind == LGS_KIND_FILE) {
            rc = lgs_manifest_add(m, rel, child_len, size);
            stamp_file(stamp, rel, child_len, size, mtime);
        }
        rel[rel_len] = '\0';
    }
    lgs_dir_close(dir);
    return rc;
}

static int manifest_equal(const lgs_manifest *a, const lgs_manifest *b);

/* While a rescan runs, the games the last scan found: a game whose files and sizes are as they were keeps its id
 * rather than having it worked out again, which reads every file's ends. The node is one thread, and a rescan runs
 * to its end before anything else, so this lives here rather than being passed down. */
static lgs_local *const *known_games;
static size_t known_count;

/* g's id from the last scan when it's the same game as then: 1 when it is. */
static int known_id(lgs_local *g)
{
    size_t i;

    for (i = 0; i < known_count; i++) {
        if (strcmp(known_games[i]->dir, g->dir) == 0 &&
            memcmp(known_games[i]->stamp, g->stamp, LGS_GAME_ID_LEN) == 0 && manifest_equal(&known_games[i]->manifest, &g->manifest)) {
            lgs_id_copy(g->rec.id, known_games[i]->rec.id);
            return 1;
        }
    }
    return 0;
}

/* g's id from an earlier run, when its files are as they were then: 1 when it is. */
static int kept_id(const lgs_node *app, lgs_local *g)
{
    size_t i;

    for (i = 0; i < app->kept_count; i++) {
        const lgs_known_game *k = &app->kept[i];
        if (strcmp(k->dir, g->dir) == 0 && strcmp(k->start, g->start) == 0 &&
            memcmp(k->stamp, g->stamp, LGS_GAME_ID_LEN) == 0) {
            lgs_id_copy(g->rec.id, k->id);
            return 1;
        }
    }
    return 0;
}

/* A game: the files under dir/start (all of dir when start is empty), their manifest paths relative to dir. Its id
 * from the last scan or an earlier run when its files are as they were, else worked out (reading every file's ends). */
/* A package's header goes into its stamp as it is: tools change a package's licence or name in place, and neither its
 * size nor, always, its date shows it. */
static void stamp_headers(lgs_local *g, size_t start_len)
{
    uint8_t *head = (uint8_t *)lgs_malloc(4096u);
    size_t i, k;

    for (i = 0; head != NULL && i < g->manifest.count; i++) {
        const char *rel = lgs_manifest_path(&g->manifest, i);
        const size_t n = g->manifest.files[i].size < 4096u ? (size_t)g->manifest.files[i].size : 4096u;
        uint8_t digest[LGS_SHA256_LEN];
        lgs_sha256 sha;

        if (strchr(rel + start_len + 1u, '/') != NULL || n == 0u ||
            span_io(g->dir, &g->manifest, g->manifest.files[i].offset, head, n, 0) != 0) {
            continue;
        }
        lgs_sha256_init(&sha);
        lgs_sha256_update(&sha, head, n);
        lgs_sha256_final(&sha, digest);
        for (k = 0; k < LGS_GAME_ID_LEN; k++) {
            g->stamp[k] ^= digest[k];
        }
    }
    lgs_free(head);
}

static lgs_local *scan_tree(lgs_node *app, const char *dir, const char *start, const char *title, uint32_t flags,
                            uint32_t title_id, uint32_t content_type)
{
    lgs_local *g = (lgs_local *)lgs_calloc(1, sizeof(*g));
    char rel[LGS_MAX_PATH + 1u];
    size_t start_len = strlen(start);
    size_t i;
    dir_ctx ctx = { 0 };

    if (g == NULL) {
        return NULL;
    }
    if (strlen(dir) >= sizeof(g->dir) || start_len >= sizeof(rel)) {
        lgs_free(g);
        return NULL;
    }
    strcpy(g->dir, dir);
    memcpy(g->start, start, start_len + 1u);
    lgs_manifest_init(&g->manifest);
    memcpy(rel, start, start_len + 1u);
    ctx.dir = g->dir;
    ctx.m = &g->manifest;
    if (walk_dir(&g->manifest, g->stamp, g->dir, rel, start_len) != 0 ||
        lgs_manifest_finish(&g->manifest) != 0 || g->manifest.total == 0u) {
        lgs_logf("skipping %s%s%s: unreadable, empty, or has paths that cannot be shared",
                dir, start_len ? "/" : "", start);
        lgs_manifest_free(&g->manifest);
        lgs_free(g);
        return NULL;
    }
    if (flags & LGS_GAME_CONTENT) {
        stamp_headers(g, start_len);
    }
    if (app->dl_state == LGS_DL_VERIFYING && manifest_equal(&g->manifest, &app->dl_manifest)) {
        /* The download that has just been checked. */
        memcpy(g->rec.id, app->want_id, LGS_GAME_ID_LEN);
        app->ids_kept++;
    } else if (known_id(g) || kept_id(app, g)) {
        app->ids_kept++;
    } else if (lgs_manifest_compute_id(&g->manifest, dir_read, &ctx, g->rec.id) == 0) {
        app->ids_worked++;
    } else {
        lgs_logf("skipping %s%s%s: unreadable, empty, or has paths that cannot be shared",
                dir, start_len ? "/" : "", start);
        lgs_manifest_free(&g->manifest);
        lgs_free(g);
        return NULL;
    }
    lgs_snprintf(g->rec.title, LGS_TITLE_LEN, "%s", title);
    g->rec.size = g->manifest.total;
    g->rec.flags = LGS_GAME_SHARED | flags;
    g->rec.title_id = title_id;
    g->rec.content_type = content_type;
    g->rec.chunk_size = lgs_chunk_size_for(g->manifest.total);
    for (i = 0; start_len == 0u && i < g->manifest.count; i++) {
        if (strcasecmp(lgs_manifest_path(&g->manifest, i), "default.xbe") == 0) {
            g->rec.flags |= LGS_GAME_XBE;
        }
    }
    return g;
}

static lgs_local *scan_game(lgs_node *app, const char *dir, const char *title, uint32_t title_id)
{
    return scan_tree(app, dir, "", title, 0u, title_id, 0u);
}

static void free_local(lgs_local *g)
{
    if (g == NULL) {
        return;
    }
    if (g->disc != NULL) {
        lgs_disc_rest(g->disc);
        lgs_free(g->disc);
    }
    lgs_manifest_free(&g->manifest);
    lgs_free(g);
}

/* A game shared from files of its own. */
static lgs_local *find_unboxed(const lgs_node *app, const uint8_t *id)
{
    size_t i;

    for (i = 0; i < app->local_count; i++) {
        if (lgs_id_equal(app->local[i]->rec.id, id)) {
            return app->local[i];
        }
    }
    return NULL;
}

/* Any game shared, those in packages too. */
static lgs_local *find_local(lgs_node *app, const uint8_t *id)
{
    lgs_local *g = find_unboxed(app, id);
    size_t i;

    for (i = 0; g == NULL && i < app->boxed_count; i++) {
        if (app->boxed[i]->shared && lgs_id_equal(app->boxed[i]->g->rec.id, id)) {
            g = app->boxed[i]->g;
        }
    }
    return g;
}

static void add_local(lgs_node *app, lgs_local *g)
{
    if (find_unboxed(app, g->rec.id) != NULL || app->local_count >= LGS_MAX_LOCAL) {
        free_local(g);
        return;
    }
    app->local[app->local_count++] = g;
}

/* The games shared, with their ids and stamps, to the owner to keep (lgs_scanned_fn). */
static void report_games(lgs_node *app)
{
    lgs_known_game *games;
    const size_t cap = app->local_count + app->boxed_count;
    size_t count = 0;
    size_t i;

    if (app->scanned_fn == NULL) {
        return;
    }
    games = cap ? (lgs_known_game *)lgs_calloc(cap, sizeof(*games)) : NULL;
    if (cap && games == NULL) {
        return;
    }
    for (i = 0; i < cap; i++) {
        lgs_local *g = i < app->local_count ? app->local[i] : app->boxed[i - app->local_count]->g;
        /* A package not opened yet keeps the id it had in an earlier run. */
        if (i >= app->local_count && !app->boxed[i - app->local_count]->shared && !kept_id(app, g)) {
            continue;
        }
        lgs_snprintf(games[count].dir, sizeof(games[count].dir), "%s", g->dir);
        lgs_snprintf(games[count].start, sizeof(games[count].start), "%s", g->start);
        memcpy(games[count].stamp, g->stamp, LGS_GAME_ID_LEN);
        lgs_id_copy(games[count].id, g->rec.id);
        count++;
    }
    app->scanned_fn(app->scanned_ctx, games, count);
    lgs_free(games);
}

/* The content types that are games, each a folder in a title ID's folder. */
static const char *const PACKAGE_TYPES[] = { "00007000", "000D0000", "00005000" };

/* A folder named as a title ID: eight hex digits. */
static int is_title_id(const char *name)
{
    size_t i;

    for (i = 0; name[i] != '\0'; i++) {
        char c = name[i];
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'))) {
            return 0;
        }
    }
    return i == 8u;
}

/* The first package file in type_dir, not a .data folder, to name the game by. 0 when there's one. */
static int first_package(const char *type_dir, char *path, size_t cap)
{
    lgs_dir *dir = lgs_dir_open(type_dir);
    char name[LGS_MAX_NAME + 2u];
    int more;
    int found = -1;

    if (dir == NULL) {
        return -1;
    }
    while (found != 0 && (more = lgs_dir_next(dir, name, sizeof(name))) != 0 && more != -1) {
        if (more != LGS_DIR_LONG_NAME && name[0] != '.' && lgs_path_join(path, cap, type_dir, name) == 0 &&
            lgs_path_kind(path, NULL) == LGS_KIND_FILE) {
            found = 0;
        }
    }
    lgs_dir_close(dir);
    return found;
}

/* The content packages in parent/title_id: a game per type folder that's there, its paths "<title ID>/<type>/...". */
/* Whether the owner wants the node stopped, for a scan to end early. */
static int stop_asked(const lgs_node *app)
{
    return app->stop_fn != NULL && app->stop_fn(app->stop_ctx);
}

/* Notes the packages in parent/rel, a title's original Xbox packages; whole is that folder as scanned. */
static void note_boxed(lgs_node *app, const char *parent, const char *rel, const lgs_local *whole)
{
    size_t i, k;

    for (i = 0; i < whole->manifest.count; i++) {
        const char *path = lgs_manifest_path(&whole->manifest, i);
        lgs_boxed *b = NULL;
        char package[LGS_PATH_CAP];

        /* The packages are right in the folder; what's in the .data folders beside them is theirs. */
        if (strchr(path + strlen(rel) + 1u, '/') != NULL || lgs_path_join(package, sizeof(package), parent, path) != 0) {
            continue;
        }
        for (k = 0; k < app->boxed_count && b == NULL; k++) {
            if (strcmp(app->boxed[k]->package, package) == 0) {
                b = app->boxed[k];
            }
        }
        if (b != NULL && memcmp(b->g->stamp, whole->stamp, LGS_GAME_ID_LEN) == 0) {
            b->seen = 1;
            b->settled = 1;
            continue;
        }
        if (b != NULL || app->boxed_count == LGS_MAX_BOXED) {
            continue; /* changed: dropped after this scan, and found anew by the next */
        }
        b = (lgs_boxed *)lgs_calloc(1, sizeof(*b));
        if (b == NULL || (b->g = (lgs_local *)lgs_calloc(1, sizeof(*b->g))) == NULL) {
            lgs_free(b);
            return;
        }
        lgs_snprintf(b->package, sizeof(b->package), "%s", package);
        lgs_snprintf(b->g->dir, sizeof(b->g->dir), "%s", parent);
        lgs_snprintf(b->g->start, sizeof(b->g->start), "%s", path);
        memcpy(b->g->stamp, whole->stamp, LGS_GAME_ID_LEN);
        b->g->rec = whole->rec;
        memset(b->g->rec.id, 0, LGS_GAME_ID_LEN);
        b->g->rec.flags = LGS_GAME_SHARED | LGS_GAME_XBE | LGS_GAME_BOXED;
        b->g->rec.content_type = 0u;
        lgs_manifest_init(&b->g->manifest);
        b->seen = 1;
        b->settled = !app->rescanning;
        app->boxed[app->boxed_count++] = b;
    }
}

static void free_boxed(lgs_boxed *b)
{
    free_local(b->g);
    lgs_free(b);
}

/* Around a scan: the packages it doesn't find are no longer shared. */
static void boxed_unsee(lgs_node *app)
{
    size_t i;

    for (i = 0; i < app->boxed_count; i++) {
        app->boxed[i]->seen = 0;
    }
}

static void boxed_sweep(lgs_node *app)
{
    size_t i, kept = 0;

    for (i = 0; i < app->boxed_count; i++) {
        if (app->boxed[i]->seen) {
            app->boxed[kept++] = app->boxed[i];
        } else {
            free_boxed(app->boxed[i]);
        }
    }
    app->boxed_count = kept;
}

static void scan_title(lgs_node *app, const char *parent, const char *title_id)
{
    size_t t;

    for (t = 0; t < sizeof(PACKAGE_TYPES) / sizeof(PACKAGE_TYPES[0]) && !stop_asked(app); t++) {
        char rel[LGS_MAX_NAME * 2u + 2u];
        char type_dir[LGS_PATH_CAP];
        char package[LGS_PATH_CAP];
        char title[LGS_TITLE_LEN];
        uint32_t id = 0u;
        lgs_local *g;

        lgs_snprintf(rel, sizeof(rel), "%s/%s", title_id, PACKAGE_TYPES[t]);
        if (lgs_path_join(type_dir, sizeof(type_dir), parent, rel) != 0 ||
            lgs_path_kind(type_dir, NULL) != LGS_KIND_DIR) {
            continue;
        }
        title[0] = '\0';
        if (app->title_fn != NULL &&
            (first_package(type_dir, package, sizeof(package)) != 0 ||
             !app->title_fn(app->title_ctx, package, title, sizeof(title), &id))) {
            continue;
        }
        if (title[0] == '\0') {
            lgs_snprintf(title, sizeof(title), "%s", title_id);
        }
        g = scan_tree(app, parent, rel, title, LGS_GAME_CONTENT, (uint32_t)strtoul(title_id, NULL, 16),
                      (uint32_t)strtoul(PACKAGE_TYPES[t], NULL, 16));
        if (g != NULL) {
            if (g->rec.content_type == 0x00005000u) {
                note_boxed(app, parent, rel, g);
            }
            add_local(app, g);
        }
    }
}

/* A folder game's executable in dir, its path into path: default.xex, or an original Xbox game's default.xbe. 1 when
 * there's one. Looked for by any case, as a PC's files keep the case a disc gave them ("Default.xbe") and FATX's names
 * match in any. */
static int find_exe(const char *dir, char path[LGS_PATH_CAP])
{
    static const char *const NAMES[] = { "default.xex", "default.xbe" };
    char name[LGS_MAX_NAME + 2u];
    char found[2][LGS_MAX_NAME + 2u] = { "", "" };
    lgs_dir *entries;
    int more;
    int i;

    for (i = 0; i < 2; i++) {
        if (lgs_path_join(path, LGS_PATH_CAP, dir, NAMES[i]) == 0 && lgs_path_kind(path, NULL) == LGS_KIND_FILE) {
            return 1;
        }
    }
    entries = lgs_dir_open(dir);
    if (entries == NULL) {
        return 0;
    }
    while ((more = lgs_dir_next(entries, name, sizeof(name))) != 0 && more != -1) {
        for (i = 0; more != LGS_DIR_LONG_NAME && i < 2; i++) {
            if (strcasecmp(name, NAMES[i]) == 0) {
                lgs_snprintf(found[i], sizeof(found[i]), "%s", name);
            }
        }
    }
    lgs_dir_close(entries);
    for (i = 0; i < 2; i++) {
        if (found[i][0] != '\0' && lgs_path_join(path, LGS_PATH_CAP, dir, found[i]) == 0 &&
            lgs_path_kind(path, NULL) == LGS_KIND_FILE) {
            return 1;
        }
    }
    return 0;
}

/* The games in one shared folder, as Lumen's library finds them: a folder with an executable, and content packages
 * as <title ID>/<type>/<file> in the folder or in a folder in it. Hidden entries hold partial downloads. */
static void scan_folder(lgs_node *app, const char *root)
{
    lgs_dir *dir = lgs_dir_open(root);
    char name[LGS_MAX_NAME + 2u];
    int more;

    if (dir == NULL) {
        lgs_logf("cannot open shared folder %s", root);
        return;
    }
    while (!stop_asked(app) && (more = lgs_dir_next(dir, name, sizeof(name))) != 0 && more != -1) {
        char full[LGS_PATH_CAP];
        char exe[LGS_PATH_CAP];
        lgs_dir *inner;
        char inner_name[LGS_MAX_NAME + 2u];
        int inner_more;

        if (more == LGS_DIR_LONG_NAME) {
            lgs_logf("skipping an entry in %s: name longer than %u characters", root, (unsigned)LGS_MAX_NAME);
            continue;
        }
        if (name[0] == '.' || lgs_path_join(full, sizeof(full), root, name) != 0 ||
            lgs_path_kind(full, NULL) != LGS_KIND_DIR) {
            continue;
        }
        if (find_exe(full, exe)) {
            char title[LGS_TITLE_LEN];
            uint32_t title_id = 0u;
            lgs_local *g;

            title[0] = '\0';
            if (app->title_fn != NULL && !app->title_fn(app->title_ctx, exe, title, sizeof(title), &title_id)) {
                continue;
            }
            g = scan_game(app, full, title[0] != '\0' ? title : name, title_id);
            if (g != NULL) {
                add_local(app, g);
            }
            continue;
        }
        if (is_title_id(name)) {
            scan_title(app, root, name);
            continue;
        }
        inner = lgs_dir_open(full);
        if (inner == NULL) {
            continue;
        }
        while (!stop_asked(app) && (inner_more = lgs_dir_next(inner, inner_name, sizeof(inner_name))) != 0 &&
               inner_more != -1) {
            char title_dir[LGS_PATH_CAP];
            if (inner_more != LGS_DIR_LONG_NAME && is_title_id(inner_name) &&
                lgs_path_join(title_dir, sizeof(title_dir), full, inner_name) == 0 &&
                lgs_path_kind(title_dir, NULL) == LGS_KIND_DIR) {
                scan_title(app, full, inner_name);
            }
        }
        lgs_dir_close(inner);
    }
    lgs_dir_close(dir);
}

static void scan_share(lgs_node *app)
{
    size_t i;

    app->ids_worked = 0;
    app->ids_kept = 0;
    boxed_unsee(app);
    for (i = 0; i < app->folder_count && !stop_asked(app); i++) {
        scan_folder(app, app->folders[i]);
    }
    if (stop_asked(app)) {
        lgs_logf("scan stopped, as the node is stopping");
        return;
    }
    boxed_sweep(app);
    lgs_logf("sharing %zu game(s) from %zu folder(s); %zu id(s) worked out, %zu kept from before (of %zu known)",
             app->local_count, app->folder_count, app->ids_worked, app->ids_kept, app->kept_count);
    report_games(app);
}

/* FATX-safe directory name from an untrusted title. Falls back to the id. */
static void safe_name(char out[LGS_MAX_NAME + 1u], const char *title, const uint8_t *id)
{
    static const char extra[] = " !#$%&'()-.@[]^_`{}~";
    size_t i;
    size_t n = 0;

    for (i = 0; title[i] != '\0' && n < LGS_MAX_NAME; i++) {
        char c = title[i];
        int ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                 strchr(extra, c) != NULL;
        if (n == 0u && (c == ' ' || c == '.')) {
            continue;
        }
        out[n++] = ok ? c : '_';
    }
    while (n > 0u && (out[n - 1u] == ' ' || out[n - 1u] == '.')) {
        n--;
    }
    out[n] = '\0';
    if (n == 0u) {
        lgs_id_hex(out, id);
    }
}

/* A content package's manifest: every path "<title ID>/<type>/...", one title ID and one of the types that are games,
 * so a download writes only into that folder of the console's content folder. 0 when it is, with "<title ID>/<type>"
 * in prefix. */
static int content_prefix(const lgs_manifest *m, char prefix[18])
{
    size_t i;
    size_t t;
    int type_ok = 0;

    if (m->count == 0u) {
        return -1;
    }
    for (i = 0; i < m->count; i++) {
        const char *path = lgs_manifest_path(m, i);
        char title_id[9];

        if (strlen(path) < 19u || path[8] != '/' || path[17] != '/' ||
            (i > 0u && strncmp(path, prefix, 17) != 0)) {
            return -1;
        }
        if (i == 0u) {
            memcpy(prefix, path, 17);
            prefix[17] = '\0';
        }
        memcpy(title_id, path, 8);
        title_id[8] = '\0';
        if (!is_title_id(title_id)) {
            return -1;
        }
    }
    for (t = 0; t < sizeof(PACKAGE_TYPES) / sizeof(PACKAGE_TYPES[0]); t++) {
        type_ok |= strncmp(prefix + 9, PACKAGE_TYPES[t], 8) == 0;
    }
    return type_ok ? 0 : -1;
}

/* Where the download is written, beside where it ends up so it can be moved there: a hidden folder in the share for a
 * folder game, or in the content folder for content packages. */
static int place_partial(lgs_node *app, const lgs_manifest *m)
{
    char hex[LGS_GAME_ID_LEN * 2u + 1u];
    char name[LGS_GAME_ID_LEN * 2u + 16u];
    char prefix[18];

    if ((app->want.flags & LGS_GAME_CONTENT) == 0u) {
        return 0;
    }
    if (content_prefix(m, prefix) != 0) {
        lgs_logf("refusing a content package whose files aren't all in one <title ID>/<type> folder");
        return -1;
    }
    lgs_id_hex(hex, app->want_id);
    lgs_snprintf(name, sizeof(name), ".%s.partial", hex);
    if (lgs_mkdir(app->content) != 0 || lgs_path_join(app->dl_dir, sizeof(app->dl_dir), app->content, name) != 0) {
        return -1;
    }
    return 0;
}

/* The partial folder and its files made; emptied too unless keep, when they hold what a stopped download had written. */
static int prepare_partial(lgs_node *app, const lgs_manifest *m, int keep)
{
    size_t i;

    if (lgs_mkdir(app->dl_dir) != 0) {
        return -1;
    }
    for (i = 0; i < m->count; i++) {
        const char *rel = lgs_manifest_path(m, i);
        char path[LGS_PATH_CAP];
        char sub[LGS_MAX_PATH + 1u];
        size_t j;
        lgs_fh f;
        int rc;

        breathe(app);
        for (j = 0; rel[j] != '\0'; j++) {
            if (rel[j] != '/') {
                continue;
            }
            memcpy(sub, rel, j);
            sub[j] = '\0';
            if (lgs_path_join(path, sizeof(path), app->dl_dir, sub) != 0 || lgs_mkdir(path) != 0) {
                return -1;
            }
        }
        if (lgs_path_join(path, sizeof(path), app->dl_dir, rel) != 0) {
            return -1;
        }
        f = lgs_file_open(path, LGS_OPEN_WRITE);
        if (f == LGS_FH_NONE) {
            return -1;
        }
        /* Empty, growing as chunks are written, rather than made at full size: the console's file system doesn't zero
         * what a file grows by, so xsdk writes the zeros itself, which for a 7 GB game held the node up for minutes,
         * neither announcing nor answering. Chunks come about in order, so only small gaps are ever filled. Emptied,
         * too, in case it's there from a download that didn't finish, unless that's being carried on from. */
        rc = keep ? 0 : lgs_file_set_size(f, 0u);
        lgs_file_close(f);
        if (rc != 0) {
            return -1;
        }
    }
    return 0;
}

/* Where what's come of the download is noted: beside its partial folder, ".<id>.progress" for ".<id>.partial". */
static int progress_path(const lgs_node *app, char *out, size_t cap)
{
    const size_t n = strlen(app->dl_dir);

    if (n < 8u || strcmp(app->dl_dir + n - 8u, ".partial") != 0 || n + 2u > cap) {
        return -1;
    }
    memcpy(out, app->dl_dir, n - 8u);
    memcpy(out + n - 8u, ".progress", 10u);
    return 0;
}

static void remove_progress(lgs_node *app)
{
    char path[LGS_PATH_CAP];

    if (progress_path(app, path, sizeof(path)) == 0) {
        lgs_unlink(path);
    }
}

/* The chunks written so far noted, so a download stopped by the node's end (a game started, Lumen restarted) carries
 * on from them next time. Written after the chunks are, so it never notes one that isn't there. */
static void save_progress(lgs_node *app)
{
    char path[LGS_PATH_CAP];
    const size_t len = LGS_PROGRESS_FIXED + lgs_transfer_bitmap_len(&app->xfer);
    uint8_t *note;
    lgs_fh f;
    uint32_t i;
    int rc = -1;

    if (app->dl_state != LGS_DL_ACTIVE || app->xfer.chunks == NULL || progress_path(app, path, sizeof(path)) != 0) {
        return;
    }
    note = (uint8_t *)lgs_calloc(1u, len);
    if (note == NULL) {
        return;
    }
    memcpy(note, LGS_PROGRESS_MAGIC, 4u);
    lgs_put32(note + 4, LGS_PROGRESS_VERSION);
    memcpy(note + 8, app->want_id, LGS_GAME_ID_LEN);
    lgs_put64(note + 24, app->xfer.size);
    lgs_put32(note + 32, app->xfer.chunk_size);
    lgs_put32(note + 36, app->xfer.chunk_count);
    for (i = 0; i < app->xfer.chunk_count; i++) {
        if (app->xfer.chunks[i].state == LGS_CHUNK_DONE) {
            note[LGS_PROGRESS_FIXED + i / 8u] = (uint8_t)(note[LGS_PROGRESS_FIXED + i / 8u] | (1u << (i % 8u)));
        }
    }
    f = lgs_file_open(path, LGS_OPEN_WRITE);
    if (f != LGS_FH_NONE) {
        rc = lgs_file_set_size(f, 0u) == 0 && lgs_file_write_at(f, note, len, 0u) == 0 ? 0 : -1;
        lgs_file_close(f);
    }
    if (rc != 0) {
        lgs_logf("cannot note the download's progress in %s", path);
    }
    app->progress_done = app->xfer.done_count;
    lgs_free(note);
}

/* Whether bytes [offset, offset + len) of the download are all in its files, which have grown to have[] bytes each.
 * *file is where to start looking, moved on as offsets go up. */
static int chunk_written(const lgs_manifest *m, const uint64_t *have, size_t *file, uint64_t offset, uint64_t len)
{
    const uint64_t end = offset + len;
    size_t i;

    while (*file < m->count && m->files[*file].offset + m->files[*file].size <= offset) {
        (*file)++;
    }
    for (i = *file; i < m->count && m->files[i].offset < end; i++) {
        const lgs_file *f = &m->files[i];
        const uint64_t last = f->offset + f->size < end ? f->offset + f->size : end;

        if (last - f->offset > have[i]) {
            return 0;
        }
    }
    return 1;
}

/* What a stopped download of this game had written, from its progress note: each chunk noted whose bytes are in its
 * files, as far as they've grown, is counted as come. How many; -1 when there's no note, or it's another download's,
 * when the download starts from the beginning. */
static int load_progress(lgs_node *app)
{
    char path[LGS_PATH_CAP];
    const lgs_manifest *m = &app->dl_manifest;
    const size_t len = LGS_PROGRESS_FIXED + lgs_transfer_bitmap_len(&app->xfer);
    uint64_t note_size = 0;
    uint64_t *have;
    uint8_t *note;
    lgs_fh f;
    size_t file = 0;
    size_t i;
    int ok;

    if (progress_path(app, path, sizeof(path)) != 0 || lgs_path_kind(path, &note_size) != LGS_KIND_FILE ||
        note_size != len) {
        return -1;
    }
    note = (uint8_t *)lgs_calloc(1u, len);
    have = (uint64_t *)lgs_calloc(m->count ? m->count : 1u, sizeof(*have));
    f = lgs_file_open(path, LGS_OPEN_READ);
    ok = note != NULL && have != NULL && f != LGS_FH_NONE && lgs_file_read_at(f, note, len, 0u) == 0 &&
         memcmp(note, LGS_PROGRESS_MAGIC, 4u) == 0 && lgs_get32(note + 4) == LGS_PROGRESS_VERSION &&
         memcmp(note + 8, app->want_id, LGS_GAME_ID_LEN) == 0 && lgs_get64(note + 24) == app->xfer.size &&
         lgs_get32(note + 32) == app->xfer.chunk_size && lgs_get32(note + 36) == app->xfer.chunk_count;
    if (f != LGS_FH_NONE) {
        lgs_file_close(f);
    }
    for (i = 0; ok && i < m->count; i++) {
        char file_path[LGS_PATH_CAP];
        uint64_t size = 0;

        if (lgs_path_join(file_path, sizeof(file_path), app->dl_dir, lgs_manifest_path(m, i)) == 0 &&
            lgs_path_kind(file_path, &size) == LGS_KIND_FILE) {
            have[i] = size;
        }
    }
    for (i = 0; ok && i < app->xfer.chunk_count; i++) {
        const uint32_t index = (uint32_t)i;
        const uint32_t chunk_len = lgs_transfer_chunk_len(&app->xfer, index);

        if ((note[LGS_PROGRESS_FIXED + i / 8u] & (1u << (i % 8u))) != 0u &&
            chunk_written(m, have, &file, (uint64_t)index * app->xfer.chunk_size, chunk_len) &&
            lgs_transfer_done(&app->xfer, index) == 1) {
            app->dl_received += chunk_len;
        }
    }
    lgs_free(note);
    lgs_free(have);
    return ok ? (int)app->xfer.done_count : -1;
}

static int manifest_equal(const lgs_manifest *a, const lgs_manifest *b)
{
    size_t i;

    if (a->count != b->count || a->total != b->total) {
        return 0;
    }
    for (i = 0; i < a->count; i++) {
        if (a->files[i].size != b->files[i].size ||
            strcmp(lgs_manifest_path(a, i), lgs_manifest_path(b, i)) != 0) {
            return 0;
        }
    }
    return 1;
}

/* ---- discovery ---- */

static void udp_send(lgs_node *app, uint32_t ip, uint16_t port, const uint8_t *buf, size_t len)
{
    lgs_udp_send(app->udp, ip, port, buf, len);
}

static void send_inventory(lgs_node *app, uint32_t ip, uint16_t port)
{
    /* From the heap: 256 records are 24 KB, a lot for a thread's stack on the console. */
    lgs_game *recs = (lgs_game *)lgs_calloc(app->local_count + app->boxed_count + 1u, sizeof(*recs));
    size_t total = app->local_count;
    size_t start = 0;
    uint8_t pages;
    uint8_t page;
    size_t i;

    if (recs == NULL) {
        return;
    }
    for (i = 0; i < app->local_count; i++) {
        recs[i] = app->local[i]->rec;
    }
    for (i = 0; i < app->boxed_count && total < LGS_MAX_GAMES; i++) {
        if (app->boxed[i]->shared && find_unboxed(app, app->boxed[i]->g->rec.id) == NULL) {
            recs[total++] = app->boxed[i]->g->rec;
        }
    }
    pages = (uint8_t)((total + LGS_INV_MAX - 1u) / LGS_INV_MAX);
    if (pages == 0u) {
        pages = 1u;
    }
    for (page = 0; page < pages; page++) {
        uint8_t buf[LGS_HEADER_LEN + LGS_INV_PAGE_LEN + LGS_INV_MAX * LGS_GAME_REC_LEN];
        size_t count = total - start;
        size_t len;

        if (count > LGS_INV_MAX) {
            count = LGS_INV_MAX;
        }
        len = lgs_build_inventory(buf, sizeof(buf), app->id, app->seq++, page, pages,
                                  recs + start, count);
        if (len == 0u) {
            break;
        }
        udp_send(app, ip, port, buf, len);
        start += count;
    }
    lgs_free(recs);
}

static void send_hello(lgs_node *app, uint32_t ip, uint16_t port, int reply)
{
    uint8_t buf[LGS_HEADER_LEN + LGS_HELLO_PAYLOAD_LEN];
    size_t len = lgs_build_hello(buf, sizeof(buf), app->id, app->seq++, app->tcp_port,
                                 LGS_CAP_SEEDER | LGS_CAP_LEECHER, app->system, app->name);
    if (len > 0u) {
        if (reply) {
            lgs_packet_set_flags(buf, LGS_HDR_REPLY);
        }
        udp_send(app, ip, port, buf, len);
    }
}

static uint16_t seed_port(const lgs_node *app, size_t i)
{
    return app->seeds[i].port != 0u ? app->seeds[i].port : app->udp_port;
}

/* Periodic HELLO + INVENTORY to the broadcast address and every --peer. */
static void announce(lgs_node *app)
{
    size_t i;

    send_hello(app, app->broadcast, app->udp_port, 0);
    send_inventory(app, app->broadcast, app->udp_port);
    for (i = 0; i < app->seed_count; i++) {
        send_hello(app, app->seeds[i].ipv4, seed_port(app, i), 0);
        send_inventory(app, app->seeds[i].ipv4, seed_port(app, i));
    }
}

static void send_bye(lgs_node *app)
{
    uint8_t buf[LGS_HEADER_LEN];
    size_t len = lgs_build_bye(buf, sizeof(buf), app->id, app->seq++);
    size_t i;

    udp_send(app, app->broadcast, app->udp_port, buf, len);
    for (i = 0; i < app->seed_count; i++) {
        udp_send(app, app->seeds[i].ipv4, seed_port(app, i), buf, len);
    }
}

static void handle_udp(lgs_node *app)
{
    uint8_t buf[4096];

    for (;;) {
        uint32_t ip = 0;
        uint16_t port = 0;
        int n = lgs_udp_recv(app->udp, buf, sizeof(buf), &ip, &port);
        lgs_header h;
        uint32_t now = lgs_plat_now_ms();

        if (n <= 0) {
            return;
        }
        if (lgs_header_read(buf, (size_t)n, &h) != 0 || h.sender == app->id) {
            continue;
        }
        if (h.type == LGS_MSG_HELLO) {
            uint16_t tcp_port = LGS_TCP_PORT;
            uint16_t caps = 0u;
            uint16_t system = LGS_SYSTEM_UNKNOWN;
            char name[LGS_NAME_LEN];
            if (lgs_parse_hello(buf, (size_t)n, &h, &tcp_port, &caps, &system, name) != 0) {
                continue;
            }
            if (lgs_peers_find(&app->peers, h.sender) == NULL) {
                lgs_logf("peer %s joined", name);
            }
            lgs_peers_hello(&app->peers, h.sender, ip, tcp_port, caps, system, name, h.seq, now);
            if ((h.flags & LGS_HDR_REPLY) == 0u) {
                send_hello(app, ip, port, 1);
                send_inventory(app, ip, port);
            }
        } else if (h.type == LGS_MSG_INVENTORY) {
            lgs_game games[LGS_INV_MAX];
            uint8_t page = 0;
            uint8_t pages = 0;
            size_t count = 0;
            if (lgs_parse_inventory(buf, (size_t)n, &h, &page, &pages, games, &count) != 0) {
                continue;
            }
            if (lgs_peers_find(&app->peers, h.sender) == NULL) {
                lgs_peers_hello(&app->peers, h.sender, ip, LGS_TCP_PORT,
                                LGS_CAP_SEEDER, LGS_SYSTEM_UNKNOWN, "", h.seq, now);
            }
            lgs_peers_games(&app->peers, h.sender, page, pages, games, count, now);
        } else if (h.type == LGS_MSG_BYE) {
            lgs_peer *peer = lgs_peers_find(&app->peers, h.sender);
            if (peer != NULL) {
                lgs_logf("peer %s left", peer->name);
                peer->last_seen = 0;
            }
        }
    }
}

/* ---- connections ---- */

/* Sends everything, waiting up to a second at a time for the socket to drain. */
static int send_all(lgs_sock s, const uint8_t *buf, size_t len)
{
    size_t off = 0;

    while (off < len) {
        long n = lgs_tcp_send(s, buf + off, len - off);
        lgs_pollent pe;

        if (n > 0) {
            off += (size_t)n;
            continue;
        }
        if (n < 0) {
            return -1;
        }
        pe.sock = s;
        pe.want_read = 0;
        pe.want_write = 1;
        if (lgs_poll(&pe, 1, 1000) <= 0) {
            return -1;
        }
    }
    return 0;
}

/* Sends what the socket will take now of a served connection's answer; -1 when the connection has failed. */
static int reply_flush(lgs_conn *c)
{
    while (c->out != NULL) {
        long n = lgs_tcp_send(c->sock, c->out + c->out_off, c->out_len - c->out_off);

        if (n <= 0) {
            return (int)n;
        }
        c->out_ms = lgs_plat_now_ms();
        c->out_off += (size_t)n;
        if (c->out_off == c->out_len) {
            lgs_free(c->out);
            c->out = NULL;
        }
    }
    return 0;
}

/* Answers a console being served, with out (the connection's from here on), and doesn't wait for it to be taken: a
 * console that always has its next request waiting would otherwise keep the node from everything else, the other
 * consoles and its own announcements among them. One answer at a time (conn_read). */
static int reply(lgs_conn *c, uint8_t *out, size_t len)
{
    if (len == 0u || c->out != NULL) {
        lgs_free(out);
        return -1;
    }
    c->out = out;
    c->out_len = len;
    c->out_off = 0;
    c->out_ms = lgs_plat_now_ms();
    return reply_flush(c);
}

static lgs_conn *conn_add(lgs_node *app, lgs_sock fd, int role)
{
    size_t i;

    for (i = 0; i < LGS_MAX_CONNS; i++) {
        lgs_conn *c;
        if (app->conns[i] != NULL) {
            continue;
        }
        c = (lgs_conn *)lgs_calloc(1, sizeof(*c));
        if (c == NULL) {
            return NULL;
        }
        c->sock = fd;
        c->role = role;
        c->state = LGS_CONN_ACTIVE;
        c->source = -1;
        app->conns[i] = c;
        return c;
    }
    return NULL;
}

static void conn_close(lgs_node *app, size_t index)
{
    lgs_conn *c = app->conns[index];

    if (c == NULL) {
        return;
    }
    if (c->source >= 0) {
        lgs_transfer_drop_source(&app->xfer, (unsigned)c->source);
        app->sources_used = (uint16_t)(app->sources_used & ~(1u << c->source));
        if (app->dl_state == LGS_DL_ACTIVE && c->have_ok) {
            lgs_logf("seeder %u dropped; its chunks are requeued", (unsigned)c->source);
        }
    }
    lgs_sock_close(c->sock);
    lgs_free(c->body);
    lgs_free(c->out);
    lgs_free(c);
    app->conns[index] = NULL;
}

static void close_clients(lgs_node *app)
{
    size_t i;

    for (i = 0; i < LGS_MAX_CONNS; i++) {
        if (app->conns[i] != NULL && app->conns[i]->role == LGS_ROLE_CLIENT) {
            conn_close(app, i);
        }
    }
}

static size_t client_count(const lgs_node *app)
{
    size_t i;
    size_t n = 0;

    for (i = 0; i < LGS_MAX_CONNS; i++) {
        if (app->conns[i] != NULL && app->conns[i]->role == LGS_ROLE_CLIENT) {
            n++;
        }
    }
    return n;
}

static void accept_conns(lgs_node *app)
{
    for (;;) {
        lgs_sock fd = lgs_tcp_accept(app->listener);
        if (fd == LGS_SOCK_NONE) {
            return;
        }
        if (conn_add(app, fd, LGS_ROLE_SERVER) == NULL) {
            lgs_sock_close(fd);
        }
    }
}

static void connect_seed(lgs_node *app, const lgs_seed *seed)
{
    lgs_conn *c;
    lgs_sock fd;
    int source;

    for (source = 0; source < (int)LGS_MAX_SOURCES; source++) {
        if ((app->sources_used & (1u << source)) == 0u) {
            break;
        }
    }
    if (source == (int)LGS_MAX_SOURCES) {
        return;
    }
    fd = lgs_tcp_connect(seed->ipv4, seed->port);
    if (fd == LGS_SOCK_NONE) {
        return;
    }
    c = conn_add(app, fd, LGS_ROLE_CLIENT);
    if (c == NULL) {
        lgs_sock_close(fd);
        return;
    }
    c->state = LGS_CONN_CONNECTING;
    c->peer_id = seed->id;
    c->source = source;
    app->sources_used = (uint16_t)(app->sources_used | (1u << source));
}

static int send_want(lgs_node *app, lgs_conn *c)
{
    uint8_t buf[LGS_HEADER_LEN + LGS_WANT_PAYLOAD_LEN];
    size_t len = lgs_build_want(buf, sizeof(buf), app->id, app->seq++, app->want_id,
                                app->want.size, app->want.chunk_size, 0u);
    return len > 0u ? send_all(c->sock, buf, len) : -1;
}

static int reply_cancel(lgs_node *app, lgs_conn *c, const uint8_t *id, uint32_t reason)
{
    const size_t cap = LGS_HEADER_LEN + LGS_CANCEL_PAYLOAD_LEN;
    uint8_t *out = (uint8_t *)lgs_malloc(cap);

    return out != NULL ? reply(c, out, lgs_build_cancel(out, cap, app->id, app->seq++, id, reason)) : -1;
}

/* ---- seeder side ---- */

static int serve_want(lgs_node *app, lgs_conn *c, const uint8_t *buf, size_t len)
{
    const uint8_t *id;
    lgs_header h;
    lgs_local *g;
    uint8_t *out;
    uint8_t *bitmap;
    uint32_t count;
    size_t bitmap_len;
    size_t manifest_len;
    size_t have_len;

    if (lgs_parse_want(buf, len, &h, &id, NULL, NULL, NULL) != 0) {
        return -1;
    }
    g = find_local(app, id);
    if (g == NULL) {
        return reply_cancel(app, c, id, LGS_CANCEL_NOT_FOUND);
    }
    /* The manifest and the bitmap, one after the other. */
    count = (uint32_t)((g->rec.size + g->rec.chunk_size - 1u) / g->rec.chunk_size);
    bitmap_len = ((size_t)count + 7u) / 8u;
    manifest_len = lgs_manifest_wire_len(&g->manifest);
    have_len = LGS_HEADER_LEN + LGS_HAVE_FIXED_LEN + bitmap_len;
    bitmap = (uint8_t *)lgs_malloc(bitmap_len);
    out = (uint8_t *)lgs_malloc(manifest_len + have_len);
    if (bitmap == NULL || out == NULL) {
        lgs_free(bitmap);
        lgs_free(out);
        return -1;
    }
    memset(bitmap, 0xff, bitmap_len);
    manifest_len = lgs_build_manifest(out, manifest_len, app->id, app->seq++, g->rec.id, g->rec.chunk_size,
                                      &g->manifest);
    have_len = manifest_len > 0u ? lgs_build_have(out + manifest_len, have_len, app->id, app->seq++, g->rec.id,
                                                  g->rec.size, g->rec.chunk_size, bitmap, count) : 0u;
    lgs_free(bitmap);
    return reply(c, out, have_len > 0u ? manifest_len + have_len : 0u);
}

static int serve_chunk_req(lgs_node *app, lgs_conn *c, const uint8_t *buf, size_t len)
{
    const uint8_t *id;
    uint32_t index = 0;
    lgs_header h;
    lgs_local *g;
    uint8_t *data;
    uint8_t *out;
    uint64_t offset;
    size_t want;
    size_t out_len;

    if (lgs_parse_chunk_req(buf, len, &h, &id, &index) != 0) {
        return -1;
    }
    g = find_local(app, id);
    if (g == NULL) {
        return reply_cancel(app, c, id, LGS_CANCEL_NOT_FOUND);
    }
    offset = (uint64_t)index * g->rec.chunk_size;
    if (offset >= g->rec.size) {
        return -1;
    }
    want = g->rec.size - offset < g->rec.chunk_size ? (size_t)(g->rec.size - offset) :
           g->rec.chunk_size;
    data = (uint8_t *)lgs_malloc(want);
    out = (uint8_t *)lgs_malloc(LGS_HEADER_LEN + LGS_CHUNK_DATA_FIXED_LEN + want);
    if (data == NULL || out == NULL) {
        lgs_free(data);
        lgs_free(out);
        return -1;
    }
    if (local_read(g, offset, data, want) != 0) {
        lgs_logf("read failed in %s", g->dir);
        reply_cancel(app, c, id, LGS_CANCEL_IO);
        lgs_free(data);
        lgs_free(out);
        return -1;
    }
    if (app->throttle_ms > 0u) {
        lgs_plat_sleep_ms(app->throttle_ms);
    }
    out_len = lgs_build_chunk_data(out, LGS_HEADER_LEN + LGS_CHUNK_DATA_FIXED_LEN + want,
                                   app->id, app->seq++, g->rec.id, index, data, want);
    lgs_free(data);
    return reply(c, out, out_len);
}

/* ---- covers ---- */

/* covers_dir/<title ID>.jpg or .png, the one there is into path; 0 when there's one. */
static int cover_path(const lgs_node *app, uint32_t title_id, char *path, size_t cap, uint32_t *format)
{
    static const char *const EXTS[] = { ".jpg", ".png" };
    size_t e;

    for (e = 0; e < 2u; e++) {
        char name[16];
        lgs_snprintf(name, sizeof(name), "%08X%s", (unsigned)title_id, EXTS[e]);
        if (lgs_path_join(path, cap, app->covers_dir, name) == 0 && lgs_path_kind(path, NULL) == LGS_KIND_FILE) {
            *format = e == 0u ? LGS_COVER_JPEG : LGS_COVER_PNG;
            return 0;
        }
    }
    return -1;
}

static int cover_wanted(lgs_node *app, uint32_t title_id, uint32_t now)
{
    char path[LGS_PATH_CAP];
    uint32_t format;
    size_t i;

    if (title_id == 0u || cover_path(app, title_id, path, sizeof(path), &format) == 0) {
        return 0;
    }
    for (i = 0; i < app->cover_miss_count; i++) {
        if (app->cover_misses[i].title_id == title_id) {
            return (int32_t)(now - app->cover_misses[i].retry_ms) >= 0;
        }
    }
    return 1;
}

static void cover_missed(lgs_node *app, uint32_t title_id, uint32_t now)
{
    size_t i;

    for (i = 0; i < app->cover_miss_count && app->cover_misses[i].title_id != title_id; i++) {
    }
    if (i == app->cover_miss_count) {
        if (app->cover_miss_count == LGS_MAX_COVER_MISSES) {
            i = (size_t)(now % LGS_MAX_COVER_MISSES);
        } else {
            app->cover_miss_count++;
        }
    }
    app->cover_misses[i].title_id = title_id;
    app->cover_misses[i].retry_ms = now + LGS_COVER_RETRY_MS;
}

static void want_cover(lgs_node *app, lgs_conn *c, uint32_t title_id, uint32_t now)
{
    uint32_t k;

    if (c->covers_count == LGS_COVERS_PER_ASK || !cover_wanted(app, title_id, now)) {
        return;
    }
    for (k = 0; k < c->covers_count; k++) {
        if (c->covers[k] == title_id) {
            return;
        }
    }
    c->covers[c->covers_count++] = title_id;
}

/* Another console asked for the covers this one lacks, a few at a time: its own games' first, then the network's,
 * a console in turn, while no covers connection is open. */
static void ask_covers(lgs_node *app, uint32_t now)
{
    lgs_conn want;
    size_t i;
    size_t tried;
    lgs_conn *c;
    lgs_sock fd;

    if (app->covers_dir[0] == '\0' || app->peers.count == 0u) {
        return;
    }
    for (i = 0; i < LGS_MAX_CONNS; i++) {
        if (app->conns[i] != NULL && app->conns[i]->role == LGS_ROLE_COVERS) {
            return;
        }
    }
    for (tried = 0; tried < app->peers.count; tried++) {
        const lgs_peer *peer = &app->peers.peers[(app->cover_peer + tried) % app->peers.count];
        size_t k;

        if (peer->id == 0u || peer->port == 0u) {
            continue;
        }
        memset(&want, 0, sizeof(want));
        for (i = 0; i < app->local_count; i++) {
            want_cover(app, &want, app->local[i]->rec.title_id, now);
        }
        for (k = 0; k < app->peers.count; k++) {
            const lgs_peer *other = &app->peers.peers[k];
            for (i = 0; other->id != 0u && i < other->game_count; i++) {
                if (lgs_game_for(&other->games[i], app->system)) {
                    want_cover(app, &want, other->games[i].title_id, now);
                }
            }
        }
        app->cover_peer = (app->cover_peer + tried + 1u) % app->peers.count;
        if (want.covers_count == 0u) {
            return;
        }
        fd = lgs_tcp_connect(peer->ipv4, peer->port);
        if (fd == LGS_SOCK_NONE) {
            return;
        }
        c = conn_add(app, fd, LGS_ROLE_COVERS);
        if (c == NULL) {
            lgs_sock_close(fd);
            return;
        }
        c->state = LGS_CONN_CONNECTING;
        c->peer_id = peer->id;
        memcpy(c->covers, want.covers, sizeof(c->covers));
        c->covers_count = want.covers_count;
        c->started_ms = now;
        return;
    }
}

static int send_cover_reqs(lgs_node *app, lgs_conn *c)
{
    uint32_t k;

    for (k = 0; k < c->covers_count; k++) {
        uint8_t buf[LGS_HEADER_LEN + LGS_COVER_REQ_PAYLOAD_LEN];
        size_t len = lgs_build_cover_req(buf, sizeof(buf), app->id, app->seq++, c->covers[k]);
        if (len == 0u || send_all(c->sock, buf, len) != 0) {
            return -1;
        }
    }
    return 0;
}

/* A cover as it came: only one asked for, only a JPEG or PNG that starts as one, written beside its name and moved
 * there, never over a cover there is. Returns -1 to close the connection, once every one asked for is answered. */
static int on_cover_data(lgs_node *app, lgs_conn *c, const uint8_t *buf, size_t len)
{
    static const uint8_t JPEG[] = { 0xFF, 0xD8, 0xFF };
    static const uint8_t PNG[] = { 0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A };
    uint32_t now = lgs_plat_now_ms();
    lgs_header h;
    uint32_t title_id;
    uint32_t format;
    uint32_t existing;
    const uint8_t *data;
    size_t data_len;
    uint32_t k;
    char name[24];
    char path[LGS_PATH_CAP];
    char part[LGS_PATH_CAP];
    lgs_fh f;
    int ok;

    if (lgs_parse_cover_data(buf, len, &h, &title_id, &format, &data, &data_len) != 0) {
        return -1;
    }
    for (k = 0; k < c->covers_count && c->covers[k] != title_id; k++) {
    }
    if (k == c->covers_count) {
        return -1;
    }
    c->covers[k] = 0u;
    c->covers_answered++;
    if (format == LGS_COVER_NONE) {
        cover_missed(app, title_id, now);
    } else if ((format == LGS_COVER_JPEG && data_len >= sizeof(JPEG) && memcmp(data, JPEG, sizeof(JPEG)) == 0) ||
               (format == LGS_COVER_PNG && data_len >= sizeof(PNG) && memcmp(data, PNG, sizeof(PNG)) == 0)) {
        if (cover_path(app, title_id, path, sizeof(path), &existing) != 0 && lgs_mkdir(app->covers_dir) == 0) {
            lgs_snprintf(name, sizeof(name), ".%08X.part", (unsigned)title_id);
            ok = lgs_path_join(part, sizeof(part), app->covers_dir, name) == 0;
            lgs_snprintf(name, sizeof(name), "%08X%s", (unsigned)title_id, format == LGS_COVER_JPEG ? ".jpg" : ".png");
            ok = ok && lgs_path_join(path, sizeof(path), app->covers_dir, name) == 0;
            f = ok ? lgs_file_open(part, LGS_OPEN_WRITE) : LGS_FH_NONE;
            if (f != LGS_FH_NONE) {
                ok = lgs_file_set_size(f, 0u) == 0 && lgs_file_write_at(f, data, data_len, 0u) == 0;
                lgs_file_close(f);
                if (ok && lgs_rename(part, path) == 0) {
                    app->covers_received++;
                    lgs_logf("cover %08X from another console, %zu bytes", (unsigned)title_id, data_len);
                } else {
                    lgs_unlink(part);
                }
            }
        }
    } else {
        lgs_logf("cover %08X from another console isn't a JPEG or PNG; not kept", (unsigned)title_id);
        cover_missed(app, title_id, now);
    }
    return c->covers_answered == c->covers_count ? -1 : 0;
}

/* A cover asked for, from the covers folder: the file as it is, or none. */
static int serve_cover_req(lgs_node *app, lgs_conn *c, const uint8_t *buf, size_t len)
{
    lgs_header h;
    uint32_t title_id;
    uint32_t format = LGS_COVER_NONE;
    char path[LGS_PATH_CAP];
    uint64_t size = 0;
    uint8_t *data = NULL;
    uint8_t *out;
    size_t out_len;

    if (lgs_parse_cover_req(buf, len, &h, &title_id) != 0) {
        return -1;
    }
    if (app->covers_dir[0] != '\0' && title_id != 0u && cover_path(app, title_id, path, sizeof(path), &format) == 0 &&
        lgs_path_kind(path, &size) == LGS_KIND_FILE && size > 0u && size <= LGS_MAX_COVER &&
        (data = (uint8_t *)lgs_calloc(1, (size_t)size)) != NULL) {
        lgs_fh f = lgs_file_open(path, LGS_OPEN_READ);
        if (f == LGS_FH_NONE || lgs_file_read_at(f, data, (size_t)size, 0u) != 0) {
            format = LGS_COVER_NONE;
        }
        if (f != LGS_FH_NONE) {
            lgs_file_close(f);
        }
    } else {
        format = LGS_COVER_NONE;
    }
    out_len = LGS_HEADER_LEN + LGS_COVER_DATA_FIXED_LEN + (format != LGS_COVER_NONE ? (size_t)size : 0u);
    out = (uint8_t *)lgs_calloc(1, out_len);
    if (out == NULL) {
        lgs_free(data);
        return -1;
    }
    out_len = lgs_build_cover_data(out, out_len, app->id, app->seq++, title_id, format, data, (size_t)size);
    lgs_free(data);
    return reply(c, out, out_len);
}

uint32_t lgs_node_covers_received(const lgs_node *node)
{
    return node->covers_received;
}

/* ---- downloader side ---- */

static int on_manifest(lgs_node *app, lgs_conn *c, const uint8_t *buf, size_t len)
{
    lgs_manifest m;
    lgs_header h;
    const uint8_t *id;
    uint32_t chunk_size = 0;

    if (app->dl_state != LGS_DL_ACTIVE) {
        return 0;
    }
    lgs_manifest_init(&m);
    if (lgs_parse_manifest(buf, len, &h, &id, &chunk_size, &m) != 0) {
        return -1;
    }
    if (!lgs_id_equal(id, app->want_id) || chunk_size != app->want.chunk_size ||
        m.total != app->want.size) {
        lgs_manifest_free(&m);
        return -1;
    }
    if (app->dl_have_manifest) {
        int same = manifest_equal(&m, &app->dl_manifest);
        lgs_manifest_free(&m);
        if (!same) {
            return -1;
        }
    } else {
        int resumed = -1;
        int ok;

        app->dl_manifest = m;
        app->dl_have_manifest = 1;
        ok = lgs_transfer_start(&app->xfer, app->want_id, m.total, chunk_size) == 0 &&
             place_partial(app, &app->dl_manifest) == 0;
        if (ok) {
            resumed = load_progress(app);
            ok = prepare_partial(app, &app->dl_manifest, resumed > 0) == 0;
        }
        if (!ok) {
            lgs_logf("cannot prepare %s", app->dl_dir);
            lgs_transfer_free(&app->xfer);
            lgs_snprintf(app->dl_error, sizeof(app->dl_error), "cannot create the download folder");
            dl_fail(app);
            return -1;
        }
        lgs_logf("receiving %zu file(s), %u chunks of %u bytes", m.count,
               app->xfer.chunk_count, chunk_size);
        if (resumed > 0) {
            lgs_logf("carrying on: %d of %u chunks had come before", resumed, app->xfer.chunk_count);
            app->rate_mark_bytes = app->dl_received;
            app->progress_done = app->xfer.done_count;
            if (lgs_transfer_complete(&app->xfer)) {
                app->dl_state = LGS_DL_VERIFYING;
            }
        } else {
            app->dl_received = 0;
            app->progress_done = 0;
        }
    }
    c->manifest_ok = 1;
    return 0;
}

static int on_have(lgs_node *app, lgs_conn *c, const uint8_t *buf, size_t len)
{
    const uint8_t *id;
    const uint8_t *bitmap;
    uint64_t size = 0;
    uint32_t chunk_size = 0;
    uint32_t count = 0;
    size_t bitmap_len = 0;
    lgs_header h;

    if (app->dl_state != LGS_DL_ACTIVE) {
        return 0;
    }
    if (!c->manifest_ok ||
        lgs_parse_have(buf, len, &h, &id, &size, &chunk_size, &count,
                       &bitmap, &bitmap_len) != 0 ||
        !lgs_id_equal(id, app->want_id) || size != app->xfer.size ||
        chunk_size != app->xfer.chunk_size || count != app->xfer.chunk_count) {
        return -1;
    }
    lgs_transfer_add_source(&app->xfer, (unsigned)c->source, bitmap, bitmap_len);
    c->have_ok = 1;
    return 0;
}

static int on_chunk_data(lgs_node *app, lgs_conn *c, const uint8_t *buf, size_t len)
{
    const uint8_t *id;
    const uint8_t *data;
    uint32_t index = 0;
    size_t data_len = 0;
    lgs_header h;

    if (app->dl_state != LGS_DL_ACTIVE) {
        return 0;
    }
    if (!c->have_ok ||
        lgs_parse_chunk_data(buf, len, &h, &id, &index, &data, &data_len) != 0 ||
        !lgs_id_equal(id, app->want_id) || index >= app->xfer.chunk_count ||
        data_len != lgs_transfer_chunk_len(&app->xfer, index)) {
        return -1;
    }
    if (app->xfer.chunks[index].state == LGS_CHUNK_DONE) {
        return 0;
    }
    if (span_io(app->dl_dir, &app->dl_manifest, (uint64_t)index * app->xfer.chunk_size,
                (uint8_t *)data, data_len, 1) != 0) {
        lgs_logf("write failed in %s", app->dl_dir);
        lgs_snprintf(app->dl_error, sizeof(app->dl_error), "write failed (disk full?)");
        dl_fail(app);
        return -1;
    }
    if (lgs_transfer_done(&app->xfer, index) == 1) {
        app->dl_received += data_len;
        if (app->xfer.done_count % 64u == 0u || lgs_transfer_complete(&app->xfer)) {
            lgs_logf("progress %u/%u chunks", app->xfer.done_count, app->xfer.chunk_count);
        }
    }
    if (lgs_transfer_complete(&app->xfer)) {
        app->dl_state = LGS_DL_VERIFYING;
    }
    return 0;
}

static int pick_final_dir(lgs_node *app, char *out, size_t cap)
{
    char name[LGS_MAX_NAME + 1u];
    char hex[LGS_GAME_ID_LEN * 2u + 1u];
    size_t n;

    safe_name(name, app->want.title, app->want_id);
    if (lgs_path_join(out, cap, app->share, name) != 0) {
        return -1;
    }
    if (lgs_path_kind(out, NULL) == LGS_KIND_NONE) {
        return 0;
    }
    lgs_id_hex(hex, app->want_id);
    n = strlen(name);
    if (n > LGS_MAX_NAME - 9u) {
        n = LGS_MAX_NAME - 9u;
    }
    name[n] = ' ';
    memcpy(name + n + 1u, hex, 8u);
    name[n + 9u] = '\0';
    if (lgs_path_join(out, cap, app->share, name) != 0) {
        return -1;
    }
    return lgs_path_kind(out, NULL) == LGS_KIND_NONE ? 0 : -1;
}

/* Shown once per failure; dl_error already says why. */
static void dl_fail(lgs_node *app)
{
    char note[96];

    app->dl_state = LGS_DL_FAILED;
    lgs_snprintf(note, sizeof(note), "Game Share: %s failed", app->want.title);
    lgs_plat_notify(note);
    report_queue(app);
}

/* A downloaded content package's <title ID>/<type> folder moved from the partial folder into the content folder, as
 * the console keeps it; the title ID's folder made if it isn't there, as for a title with DLC and no game yet. */
static int move_content(lgs_node *app, char prefix[18], char *final_dir, size_t cap)
{
    char title_id[9];
    char title_dir[LGS_PATH_CAP];
    char from[LGS_PATH_CAP];

    if (content_prefix(&app->dl_manifest, prefix) != 0) {
        lgs_snprintf(app->dl_error, sizeof(app->dl_error), "the package's files aren't in one folder");
        return -1;
    }
    memcpy(title_id, prefix, 8);
    title_id[8] = '\0';
    if (lgs_path_join(title_dir, sizeof(title_dir), app->content, title_id) != 0 || lgs_mkdir(title_dir) != 0 ||
        lgs_path_join(final_dir, cap, app->content, prefix) != 0 ||
        lgs_path_join(from, sizeof(from), app->dl_dir, prefix) != 0) {
        lgs_snprintf(app->dl_error, sizeof(app->dl_error), "cannot make the title's folder");
        return -1;
    }
    if (lgs_path_kind(final_dir, NULL) != LGS_KIND_NONE) {
        lgs_logf("%s is there already; kept the download in %s", final_dir, app->dl_dir);
        lgs_snprintf(app->dl_error, sizeof(app->dl_error), "this console has that title's packages already");
        return -1;
    }
    if (lgs_rename(from, final_dir) != 0) {
        lgs_logf("cannot move %s to %s", from, final_dir);
        lgs_snprintf(app->dl_error, sizeof(app->dl_error), "cannot move the download into the content folder");
        return -1;
    }
    /* The partial folder's title ID folder, then the partial folder, now empty. */
    if (lgs_path_join(from, sizeof(from), app->dl_dir, title_id) == 0) {
        lgs_rmdir(from);
    }
    lgs_rmdir(app->dl_dir);
    return 0;
}

/* Recompute the id over what was written, then move the folder into the share (or a content package into the content
 * folder) and start seeding it. */
static void finish_download(lgs_node *app)
{
    uint8_t id[LGS_GAME_ID_LEN];
    char final_dir[LGS_PATH_CAP];
    char prefix[18] = "";
    dir_ctx ctx = { 0 };
    lgs_local *g;

    close_clients(app);
    ctx.dir = app->dl_dir;
    ctx.m = &app->dl_manifest;
    ctx.app = app;
    if (lgs_manifest_compute_id(&app->dl_manifest, dir_read, &ctx, id) != 0 ||
        !lgs_id_equal(id, app->want_id)) {
        lgs_logf("download failed verification; kept %s", app->dl_dir);
        /* Not carried on from: downloaded again, it starts from the beginning. */
        remove_progress(app);
        lgs_snprintf(app->dl_error, sizeof(app->dl_error), "downloaded files did not verify");
        dl_fail(app);
        return;
    }
    if (app->want.flags & LGS_GAME_CONTENT) {
        if (move_content(app, prefix, final_dir, sizeof(final_dir)) != 0) {
            dl_fail(app);
            return;
        }
    } else if (pick_final_dir(app, final_dir, sizeof(final_dir)) != 0 ||
               lgs_rename(app->dl_dir, final_dir) != 0) {
        lgs_logf("cannot move %s into the share", app->dl_dir);
        lgs_snprintf(app->dl_error, sizeof(app->dl_error), "cannot move the download into the share");
        dl_fail(app);
        return;
    }
    remove_progress(app);
    lgs_logf("download complete: %s", final_dir);
    {
        char note[96];
        lgs_snprintf(note, sizeof(note), "Game Share: %s downloaded", app->want.title);
        lgs_plat_notify(note);
    }
    lgs_snprintf(app->dl_path, sizeof(app->dl_path), "%s", final_dir);
    g = (app->want.flags & LGS_GAME_CONTENT) ?
            scan_tree(app, app->content, prefix, app->want.title, LGS_GAME_CONTENT, app->want.title_id,
                      app->want.content_type) :
            scan_game(app, final_dir, app->want.title, app->want.title_id);
    if (g != NULL) {
        add_local(app, g);
        report_games(app);
    }
    lgs_manifest_free(&app->dl_manifest);
    app->dl_have_manifest = 0;
    app->dl_state = LGS_DL_DONE;
    report_queue(app);
}

/* Forget the current download. Files are left alone; see remove_partial. */
static void dl_reset(lgs_node *app)
{
    close_clients(app);
    lgs_transfer_free(&app->xfer);
    lgs_manifest_free(&app->dl_manifest);
    app->dl_have_manifest = 0;
    memset(&app->want, 0, sizeof(app->want));
    memset(app->want_id, 0, sizeof(app->want_id));
    app->dl_dir[0] = '\0';
    app->dl_path[0] = '\0';
    app->dl_error[0] = '\0';
    app->dl_received = 0;
    app->dl_rate = 0;
    app->rate_mark_bytes = 0;
    app->progress_done = 0;
    app->dl_state = LGS_DL_IDLE;
}

/* Delete exactly the files the manifest names inside the partial folder, then any
 * directories that are left empty. Nothing outside dl_dir is touched. */
static void remove_partial(lgs_node *app)
{
    size_t i;

    if (app->dl_dir[0] == '\0') {
        return;
    }
    remove_progress(app);
    for (i = 0; app->dl_have_manifest && i < app->dl_manifest.count; i++) {
        const char *rel = lgs_manifest_path(&app->dl_manifest, i);
        char path[LGS_PATH_CAP];
        char sub[LGS_MAX_PATH + 1u];
        size_t j;

        if (lgs_path_join(path, sizeof(path), app->dl_dir, rel) == 0) {
            lgs_unlink(path);
        }
        lgs_snprintf(sub, sizeof(sub), "%s", rel);
        for (j = strlen(sub); j > 0u; j--) {
            if (sub[j - 1u] == '/') {
                sub[j - 1u] = '\0';
                if (lgs_path_join(path, sizeof(path), app->dl_dir, sub) == 0) {
                    lgs_rmdir(path);
                }
            }
        }
    }
    lgs_rmdir(app->dl_dir);
}

static int dl_busy(const lgs_node *app)
{
    return app->dl_state == LGS_DL_SEARCHING || app->dl_state == LGS_DL_ACTIVE ||
           app->dl_state == LGS_DL_VERIFYING;
}

int lgs_node_busy(const lgs_node *node)
{
    return dl_busy(node);
}

/* ---- downloads to do: the one running, and those waiting their turn ---- */

static void running_entry(const lgs_node *app, lgs_queued *q)
{
    memset(q, 0, sizeof(*q));
    lgs_id_copy(q->id, app->want_id);
    lgs_snprintf(q->title, sizeof(q->title), "%s", app->want.title);
    q->size = app->want.size;
}

/* The downloads still to do told to the node's owner, to keep for its next run. */
static void report_queue(lgs_node *app)
{
    lgs_queued running;

    if (app->queue_fn == NULL) {
        return;
    }
    running_entry(app, &running);
    app->queue_fn(app->queue_ctx, dl_busy(app) ? &running : NULL, app->queue, app->queue_count);
}

static int queued_at(const lgs_node *app, const uint8_t *id)
{
    size_t i;

    for (i = 0; i < app->queue_count; i++) {
        if (lgs_id_equal(app->queue[i].id, id)) {
            return (int)i;
        }
    }
    return -1;
}

static void unqueue_at(lgs_node *app, size_t index)
{
    memmove(&app->queue[index], &app->queue[index + 1u], (app->queue_count - index - 1u) * sizeof(app->queue[0]));
    app->queue_count--;
}

/* The game's title and size into q, when a console is seen sharing it. */
static void describe(const lgs_node *app, lgs_queued *q)
{
    lgs_seed seeds[LGS_MAX_PEERS];
    size_t seed_count = 0;
    const lgs_game *game = lgs_peers_game(&app->peers, q->id, seeds, &seed_count);

    if (game != NULL) {
        lgs_snprintf(q->title, sizeof(q->title), "%s", game->title);
        q->size = game->size;
    }
}

/* known: the game's title and size as the queue had them, for a game no console is seen sharing yet; NULL for none. */
static int start_download(lgs_node *app, const uint8_t *id, const lgs_queued *known)
{
    char hex[LGS_GAME_ID_LEN * 2u + 1u];
    char name[LGS_GAME_ID_LEN * 2u + 16u];
    lgs_seed seeds[LGS_MAX_PEERS];
    size_t seed_count = 0;
    const lgs_game *game;
    int at;

    if (dl_busy(app)) {
        return -1;
    }
    dl_reset(app);
    lgs_id_copy(app->want_id, id);
    lgs_id_hex(hex, id);
    lgs_snprintf(name, sizeof(name), ".%s.partial", hex);
    if (lgs_path_join(app->dl_dir, sizeof(app->dl_dir), app->share, name) != 0) {
        app->dl_dir[0] = '\0';
        return -1;
    }
    game = lgs_peers_game(&app->peers, id, seeds, &seed_count);
    if (game != NULL) {
        app->want = *game;
    } else if (known != NULL) {
        lgs_snprintf(app->want.title, sizeof(app->want.title), "%s", known->title);
        app->want.size = known->size;
    }
    at = queued_at(app, id);
    if (at >= 0) {
        unqueue_at(app, (size_t)at);
    }
    app->dl_state = LGS_DL_SEARCHING;
    app->search_since = lgs_plat_now_ms();
    lgs_logf("looking for seeders");
    report_queue(app);
    return 0;
}

/* A download put in the queue, behind the one running: 1, or -1 when it's there already or the queue is full. */
static int enqueue(lgs_node *app, const uint8_t *id)
{
    lgs_queued *q;

    if (app->queue_count == LGS_NODE_MAX_QUEUE || queued_at(app, id) >= 0) {
        return -1;
    }
    q = &app->queue[app->queue_count++];
    memset(q, 0, sizeof(*q));
    lgs_id_copy(q->id, id);
    describe(app, q);
    lgs_logf("queued %s, %zu waiting", q->title[0] != '\0' ? q->title : "a game", app->queue_count);
    report_queue(app);
    return 1;
}

/* The next waiting started once the download before it is over: done, failed or stopped. A game shared here by now
 * (copied in another way, or downloaded by a run that ended before it could say) is skipped. */
static void advance_queue(lgs_node *app)
{
    while (!dl_busy(app) && app->queue_count > 0u) {
        lgs_queued next = app->queue[0];

        unqueue_at(app, 0u);
        if (find_local(app, next.id) != NULL) {
            lgs_logf("%s is here already; not downloaded again", next.title[0] != '\0' ? next.title : "a queued game");
            report_queue(app);
            continue;
        }
        if (start_download(app, next.id, &next) != 0) {
            report_queue(app);
        }
    }
}

/* A download no console shares (yet: one that's off, or a run's first seconds) doesn't hold up those waiting that one
 * does: looked for LGS_ROTATE_MS, it goes to the back of the queue and the first waiting that a console shares starts. */
static void rotate_queue(lgs_node *app, uint32_t now)
{
    lgs_seed seeds[LGS_MAX_PEERS];
    size_t seed_count = 0;
    lgs_queued next;
    lgs_queued back;
    size_t i;

    if (app->dl_state != LGS_DL_SEARCHING || app->queue_count == 0u ||
        (uint32_t)(now - app->search_since) < LGS_ROTATE_MS) {
        return;
    }
    if (lgs_peers_game(&app->peers, app->want_id, seeds, &seed_count) != NULL && seed_count > 0u) {
        return;
    }
    for (i = 0; i < app->queue_count; i++) {
        seed_count = 0;
        if (lgs_peers_game(&app->peers, app->queue[i].id, seeds, &seed_count) != NULL && seed_count > 0u) {
            break;
        }
    }
    if (i == app->queue_count) {
        app->search_since = now;
        return;
    }
    next = app->queue[i];
    running_entry(app, &back);
    unqueue_at(app, i);
    app->queue[app->queue_count++] = back;
    lgs_logf("no console is sharing %s; %s goes first", back.title[0] != '\0' ? back.title : "the download",
             next.title[0] != '\0' ? next.title : "the next");
    dl_reset(app);
    start_download(app, next.id, &next);
}

static void cancel_download(lgs_node *app)
{
    if (app->dl_state == LGS_DL_IDLE) {
        return;
    }
    close_clients(app);
    if (app->dl_state != LGS_DL_DONE) {
        remove_partial(app);
        lgs_logf("download cancelled");
    }
    dl_reset(app);
    report_queue(app);
}

void lgs_node_cancel_download(lgs_node *node)
{
    cancel_download(node);
}

static void update_rate(lgs_node *app, uint32_t now)
{
    uint32_t elapsed = now - app->rate_mark_ms;

    if (elapsed < LGS_RATE_MS) {
        return;
    }
    app->dl_rate = app->dl_state == LGS_DL_ACTIVE ?
                   (app->dl_received - app->rate_mark_bytes) * 1000u / elapsed : 0u;
    app->rate_mark_bytes = app->dl_received;
    app->rate_mark_ms = now;
}

/* Connect to every advertised seeder not already connected. Runs while searching and
 * during the transfer so new or returning seeders are picked up. */
static void search_seeders(lgs_node *app)
{
    lgs_seed seeds[LGS_MAX_PEERS];
    size_t seed_count = 0;
    const lgs_game *game;
    size_t i;

    game = lgs_peers_game(&app->peers, app->want_id, seeds, &seed_count);
    if (game == NULL || seed_count == 0u) {
        return;
    }
    if (app->dl_state == LGS_DL_SEARCHING) {
        if (!lgs_game_for(game, app->system)) {
            app->want = *game;
            lgs_snprintf(app->dl_error, sizeof(app->dl_error), "this console can't run that game");
            dl_fail(app);
            return;
        }
        if (game->size == 0u || game->chunk_size == 0u ||
            game->chunk_size > LGS_MAX_CHUNK_SIZE) {
            return;
        }
        app->want = *game;
        app->dl_state = LGS_DL_ACTIVE;
        lgs_logf("found \"%s\" (%llu bytes) on %zu seeder(s)", game->title,
               (unsigned long long)game->size, seed_count);
    }
    for (i = 0; i < seed_count; i++) {
        size_t j;
        int connected = 0;

        for (j = 0; j < LGS_MAX_CONNS; j++) {
            const lgs_conn *c = app->conns[j];
            if (c != NULL && c->role == LGS_ROLE_CLIENT && c->peer_id == seeds[i].id) {
                connected = 1;
                break;
            }
        }
        if (!connected) {
            connect_seed(app, &seeds[i]);
        }
    }
}

static void pump_download(lgs_node *app)
{
    size_t i;

    if (app->dl_state != LGS_DL_ACTIVE || app->xfer.chunks == NULL) {
        return;
    }
    for (i = 0; i < LGS_MAX_CONNS; i++) {
        lgs_conn *c = app->conns[i];
        uint32_t index;

        if (c == NULL || c->role != LGS_ROLE_CLIENT || c->state != LGS_CONN_ACTIVE ||
            !c->have_ok) {
            continue;
        }
        while (lgs_transfer_next(&app->xfer, (unsigned)c->source, &index) == 0) {
            uint8_t buf[LGS_HEADER_LEN + LGS_CHUNK_REQ_PAYLOAD_LEN];
            size_t len = lgs_build_chunk_req(buf, sizeof(buf), app->id,
                                             app->seq++, app->want_id, index);
            if (len == 0u || send_all(c->sock, buf, len) != 0) {
                conn_close(app, i);
                break;
            }
            lgs_transfer_inflight(&app->xfer, index, (unsigned)c->source, lgs_plat_now_ms());
        }
    }
}

/* A seeder that misses the deadline is disconnected rather than handed more chunks, so a
 * hung or powered-off console cannot keep re-claiming the requeued work. It is reconnected
 * by search_seeders while it is still announcing itself. */
static void check_timeouts(lgs_node *app)
{
    uint16_t stale = 0;
    unsigned source;
    uint32_t index;
    size_t i;

    while (app->dl_state == LGS_DL_ACTIVE &&
           lgs_transfer_timeout(&app->xfer, lgs_plat_now_ms(), &source, &index) == 0) {
        lgs_logf("chunk %u timed out on seeder %u; requeued", index, source);
        stale = (uint16_t)(stale | (1u << source));
    }
    for (i = 0; stale != 0u && i < LGS_MAX_CONNS; i++) {
        const lgs_conn *c = app->conns[i];
        if (c != NULL && c->source >= 0 && (stale & (1u << c->source)) != 0u) {
            conn_close(app, i);
        }
    }
}

/* ---- framing ---- */

static int handle_frame(lgs_node *app, lgs_conn *c, const uint8_t *buf, size_t len)
{
    lgs_header h;

    if (lgs_header_read(buf, len, &h) != 0) {
        return -1;
    }
    if (c->role == LGS_ROLE_SERVER) {
        if (h.type == LGS_MSG_WANT) {
            return serve_want(app, c, buf, len);
        }
        if (h.type == LGS_MSG_CHUNK_REQ) {
            return serve_chunk_req(app, c, buf, len);
        }
        if (h.type == LGS_MSG_COVER_REQ) {
            return serve_cover_req(app, c, buf, len);
        }
        return h.type == LGS_MSG_CANCEL ? -1 : 0;
    }
    if (c->role == LGS_ROLE_COVERS) {
        return h.type == LGS_MSG_COVER_DATA ? on_cover_data(app, c, buf, len) : 0;
    }
    switch (h.type) {
    case LGS_MSG_MANIFEST:
        return on_manifest(app, c, buf, len);
    case LGS_MSG_HAVE:
        return on_have(app, c, buf, len);
    case LGS_MSG_CHUNK_DATA:
        return on_chunk_data(app, c, buf, len);
    case LGS_MSG_CANCEL:
        return -1;
    default:
        return 0;
    }
}

/* Returns -1 when the connection must be closed: EOF, socket error, bad framing or a
 * protocol violation. A console being served has one message answered a step, so that each gets its turn. */
static int conn_read(lgs_node *app, lgs_conn *c)
{
    for (;;) {
        uint8_t *dst;
        size_t want;
        long n;

        if (c->body == NULL) {
            dst = c->hdr + c->hdr_got;
            want = LGS_HEADER_LEN - c->hdr_got;
        } else {
            dst = c->body + c->body_got;
            want = c->body_cap - c->body_got;
        }
        n = lgs_tcp_recv(c->sock, dst, want);
        if (n <= 0) {
            return (int)n;
        }
        /* A seeder is timed out for going quiet, not for being slow: over a slow link its fourth chunk in flight
         * comes well over 5 s after it was asked for, while data keeps coming. */
        if (c->role == LGS_ROLE_CLIENT && c->source >= 0) {
            lgs_transfer_heard(&app->xfer, (unsigned)c->source, lgs_plat_now_ms());
        }
        if (c->body == NULL) {
            uint32_t expected;

            c->hdr_got += (size_t)n;
            if (c->hdr_got < LGS_HEADER_LEN) {
                continue;
            }
            if (memcmp(c->hdr, "LGS1", 4) != 0 || c->hdr[4] != LGS_VERSION) {
                return -1;
            }
            expected = lgs_get32(c->hdr + 8);
            if (expected < LGS_HEADER_LEN || expected > LGS_MAX_PACKET) {
                return -1;
            }
            c->body = (uint8_t *)lgs_malloc(expected);
            if (c->body == NULL) {
                return -1;
            }
            memcpy(c->body, c->hdr, LGS_HEADER_LEN);
            c->body_cap = expected;
            c->body_got = LGS_HEADER_LEN;
        } else {
            c->body_got += (size_t)n;
        }
        if (c->body_got == c->body_cap) {
            int rc = handle_frame(app, c, c->body, c->body_cap);
            lgs_free(c->body);
            c->body = NULL;
            c->body_got = 0;
            c->body_cap = 0;
            c->hdr_got = 0;
            if (rc != 0) {
                return -1;
            }
            if (c->role == LGS_ROLE_SERVER) {
                return 0;
            }
        }
    }
}

/* ---- control API (docs/API.md) ---- */

/* A native path as the user knows it: the share prefix replaced by share_display. */
static void display_path(const lgs_node *app, const char *native, char *out, size_t cap)
{
    size_t n = strlen(app->share);

    if (app->share_display[0] != '\0' && strncmp(native, app->share, n) == 0) {
        lgs_snprintf(out, cap, "%s%s", app->share_display, native + n);
    } else {
        lgs_snprintf(out, cap, "%s", native);
    }
}

static const char *dl_state_name(int state)
{
    switch (state) {
    case LGS_DL_SEARCHING: return "searching";
    case LGS_DL_ACTIVE: return "downloading";
    case LGS_DL_VERIFYING: return "verifying";
    case LGS_DL_DONE: return "done";
    case LGS_DL_FAILED: return "failed";
    default: return "idle";
    }
}

void lgs_node_download(lgs_node *app, lgs_dl_status *st, char *path, size_t cap)
{
    size_t i;

    memset(st, 0, sizeof(*st));
    st->state = dl_state_name(app->dl_state);
    if (app->dl_state != LGS_DL_IDLE) {
        st->id = app->want_id;
        st->title = app->want.title[0] != '\0' ? app->want.title : NULL;
        st->size = app->want.size;
        st->received = app->dl_received;
        st->rate = app->dl_rate;
        st->chunks_done = app->xfer.done_count;
        st->chunk_count = app->xfer.chunk_count;
        if (app->dl_path[0] != '\0') {
            display_path(app, app->dl_path, path, cap);
            st->path = path;
        }
        st->error = app->dl_error[0] != '\0' ? app->dl_error : NULL;
    }
    for (i = 0; i < LGS_MAX_CONNS; i++) {
        const lgs_conn *c = app->conns[i];
        if (c != NULL && c->role == LGS_ROLE_CLIENT && c->have_ok) {
            st->seeders++;
        }
    }
}

static void api_download(lgs_node *app, lgs_json *j)
{
    char path[LGS_PATH_CAP];
    lgs_dl_status st;

    lgs_node_download(app, &st, path, sizeof(path));
    lgs_api_download(j, &st);
}

static void queued_json(lgs_json *j, const lgs_queued *q)
{
    char hex[LGS_GAME_ID_LEN * 2u + 1u];

    lgs_id_hex(hex, q->id);
    lgs_json_obj_begin(j);
    lgs_json_key(j, "id");
    lgs_json_str(j, hex);
    lgs_json_key(j, "title");
    if (q->title[0] != '\0') {
        lgs_json_str(j, q->title);
    } else {
        lgs_json_null(j);
    }
    lgs_json_key(j, "size");
    lgs_json_u64(j, q->size);
    lgs_json_obj_end(j);
}

static void api_queue(lgs_node *app, lgs_json *j)
{
    size_t i;

    lgs_json_obj_begin(j);
    lgs_json_key(j, "queue");
    lgs_json_arr_begin(j);
    for (i = 0; i < app->queue_count; i++) {
        queued_json(j, &app->queue[i]);
    }
    lgs_json_arr_end(j);
    lgs_json_obj_end(j);
}

/* A download put in the queue: where it is in it (1 is next), and what it is. */
static void api_queued(lgs_node *app, lgs_json *j, const uint8_t *id)
{
    const int at = queued_at(app, id);
    char hex[LGS_GAME_ID_LEN * 2u + 1u];

    lgs_id_hex(hex, id);
    lgs_json_obj_begin(j);
    lgs_json_key(j, "queued");
    lgs_json_u64(j, (uint64_t)(at + 1));
    lgs_json_key(j, "id");
    lgs_json_str(j, hex);
    lgs_json_key(j, "title");
    if (at >= 0 && app->queue[at].title[0] != '\0') {
        lgs_json_str(j, app->queue[at].title);
    } else {
        lgs_json_null(j);
    }
    lgs_json_obj_end(j);
}

static void api_status(lgs_node *app, lgs_json *j)
{
    char node[17];
    const size_t peers = lgs_node_peer_count(app);

    lgs_snprintf(node, sizeof(node), "%016llx", (unsigned long long)app->id);
    lgs_json_obj_begin(j);
    lgs_json_key(j, "name");
    lgs_json_str(j, app->name);
    lgs_json_key(j, "node");
    lgs_json_str(j, node);
    lgs_json_key(j, "protocol");
    lgs_json_u64(j, LGS_VERSION);
    lgs_json_key(j, "share");
    lgs_json_str(j, app->share_display[0] != '\0' ? app->share_display : app->share);
    lgs_json_key(j, "games");
    lgs_json_u64(j, app->local_count);
    lgs_json_key(j, "peers");
    lgs_json_u64(j, peers);
    lgs_json_key(j, "download");
    lgs_json_str(j, dl_state_name(app->dl_state));
    lgs_json_key(j, "queued");
    lgs_json_u64(j, app->queue_count);
    lgs_json_obj_end(j);
}

static void api_local(lgs_node *app, lgs_json *j)
{
    size_t i;

    lgs_json_obj_begin(j);
    lgs_json_key(j, "games");
    lgs_json_arr_begin(j);
    for (i = 0; i < app->local_count + app->boxed_count; i++) {
        const lgs_boxed *b = i < app->local_count ? NULL : app->boxed[i - app->local_count];
        const lgs_local *g = b != NULL ? b->g : app->local[i];
        char hex[LGS_GAME_ID_LEN * 2u + 1u];
        char path[LGS_PATH_CAP];

        if (b != NULL && !b->shared) {
            continue;
        }

        lgs_id_hex(hex, g->rec.id);
        lgs_json_obj_begin(j);
        lgs_json_key(j, "id");
        lgs_json_str(j, hex);
        lgs_json_key(j, "title");
        lgs_json_str(j, g->rec.title);
        lgs_json_key(j, "size");
        lgs_json_u64(j, g->rec.size);
        lgs_json_key(j, "files");
        lgs_json_u64(j, g->manifest.count);
        lgs_json_key(j, "path");
        display_path(app, b != NULL ? b->package : g->dir, path, sizeof(path));
        lgs_json_str(j, path);
        lgs_json_key(j, "boxed");
        lgs_json_bool(j, b != NULL);
        lgs_json_obj_end(j);
    }
    lgs_json_arr_end(j);
    lgs_json_obj_end(j);
}

/* The shared folders scanned again at once, every game found shared; a game whose files are as they were keeps its
 * id. */
static void rescan(lgs_node *app)
{
    lgs_local *old[LGS_MAX_LOCAL * 2];
    const size_t old_count = app->local_count + app->pending_count;
    size_t i;

    memcpy(old, app->local, app->local_count * sizeof(old[0]));
    memcpy(old + app->local_count, app->pending, app->pending_count * sizeof(old[0]));
    app->local_count = 0;
    app->pending_count = 0;
    known_games = old;
    known_count = old_count;
    scan_share(app);
    known_games = NULL;
    known_count = 0;
    for (i = 0; i < old_count; i++) {
        free_local(old[i]);
    }
}

void lgs_node_rescan(lgs_node *app)
{
    rescan(app);
}

static int has_id(lgs_local *const *list, size_t count, const uint8_t *id)
{
    size_t i;

    for (i = 0; i < count; i++) {
        if (lgs_id_equal(list[i]->rec.id, id)) {
            return 1;
        }
    }
    return 0;
}

/* The shared folders scanned again on a timer: games gone are no longer shared; a game found this time that the last
 * scan found too, unchanged (shared then, or waiting), is shared; one found for the first time, or changed, waits for
 * the next scan, so a game still being copied in isn't shared half-copied. The inventory goes out with the next
 * announcement. */
static void periodic_rescan(lgs_node *app)
{
    /* The last scan's games: those shared, then those waiting. */
    lgs_local *old[LGS_MAX_LOCAL * 2];
    const size_t was_shared = app->local_count;
    const size_t was_waiting = app->pending_count;
    const size_t old_count = was_shared + was_waiting;
    lgs_local *found[LGS_MAX_LOCAL];
    size_t found_count;
    size_t shared = 0;
    size_t waiting = 0;
    size_t changes = 0;
    size_t i;

    memcpy(old, app->local, was_shared * sizeof(old[0]));
    memcpy(old + was_shared, app->pending, was_waiting * sizeof(old[0]));
    known_games = old;
    known_count = old_count;
    app->local_count = 0;
    /* Folder by folder, quietly: the log says what changed, not the whole share each time. */
    app->rescanning = 1;
    boxed_unsee(app);
    for (i = 0; i < app->folder_count; i++) {
        scan_folder(app, app->folders[i]);
    }
    boxed_sweep(app);
    app->rescanning = 0;
    known_games = NULL;
    known_count = 0;
    found_count = app->local_count;
    memcpy(found, app->local, found_count * sizeof(found[0]));
    for (i = 0; i < found_count; i++) {
        lgs_local *g = found[i];
        if (has_id(old, was_shared, g->rec.id)) {
            app->local[shared++] = g;
        } else if (has_id(old + was_shared, was_waiting, g->rec.id)) {
            lgs_logf("now sharing %s", g->rec.title);
            app->local[shared++] = g;
            changes++;
        } else {
            lgs_logf("found %s; shared once the next rescan finds it unchanged", g->rec.title);
            app->pending[waiting++] = g;
        }
    }
    for (i = 0; i < was_shared; i++) {
        if (!has_id(app->local, shared, old[i]->rec.id)) {
            lgs_logf("no longer sharing %s", old[i]->rec.title);
            changes++;
        }
    }
    for (i = 0; i < old_count; i++) {
        free_local(old[i]);
    }
    app->local_count = shared;
    app->pending_count = waiting;
    if (changes) {
        lgs_logf("sharing %zu game(s) from %zu folder(s)", app->local_count, app->folder_count);
        report_games(app);
    }
}

/* Fills `j` and returns the HTTP status. Every endpoint accepts GET and POST: POST is the
 * documented form for actions, GET is accepted for script hosts that only offer GET. The
 * listener is bound to 127.0.0.1, so only software on this machine can reach it. */
static int route(lgs_node *app, const lgs_http_req *req, lgs_json *j)
{
    const char *path = req->path;

    if (strcmp(req->method, "GET") != 0 && strcmp(req->method, "POST") != 0) {
        lgs_api_error(j, "use GET or POST");
        return 405;
    }
    if (app->breathing && (strcmp(path, "/api/download/cancel") == 0 || strcmp(path, "/api/rescan") == 0)) {
        lgs_api_error(j, "busy with a game's files; try again in a moment");
        return 503;
    }
    if (strcmp(path, "/api/status") == 0) {
        api_status(app, j);
    } else if (strcmp(path, "/api/peers") == 0) {
        lgs_api_peers(j, &app->peers, lgs_plat_now_ms());
    } else if (strcmp(path, "/api/games") == 0) {
        lgs_game *recs = (lgs_game *)lgs_calloc(app->local_count ? app->local_count : 1u, sizeof(*recs));
        size_t i;
        if (recs == NULL) {
            lgs_api_error(j, "out of memory");
            return 500;
        }
        for (i = 0; i < app->local_count; i++) {
            recs[i] = app->local[i]->rec;
        }
        lgs_api_catalog(j, &app->peers, app->system, recs, app->local_count,
                        dl_busy(app) ? app->want_id : NULL);
        lgs_free(recs);
    } else if (strcmp(path, "/api/local") == 0) {
        api_local(app, j);
    } else if (strcmp(path, "/api/download") == 0) {
        api_download(app, j);
    } else if (strcmp(path, "/api/download/start") == 0) {
        char hex[LGS_GAME_ID_LEN * 2u + 1u];
        uint8_t id[LGS_GAME_ID_LEN];
        lgs_seed seeds[LGS_MAX_PEERS];
        size_t seed_count = 0;
        const lgs_game *game;

        if (lgs_http_param(req->params, "id", hex, sizeof(hex)) != 0 ||
            lgs_id_from_hex(id, hex) != 0) {
            lgs_api_error(j, "id must be a 32-character lowercase hex game id");
            return 400;
        }
        if (dl_busy(app) && lgs_id_equal(app->want_id, id)) {
            lgs_api_error(j, "that game is downloading already");
            return 409;
        }
        if (find_local(app, id) != NULL) {
            lgs_api_error(j, "that game is already in the share");
            return 409;
        }
        game = lgs_peers_game(&app->peers, id, seeds, &seed_count);
        if (game == NULL || seed_count == 0u) {
            lgs_api_error(j, "no console is sharing that game");
            return 404;
        }
        if (!lgs_game_for(game, app->system)) {
            lgs_api_error(j, "this console can't run that game");
            return 409;
        }
        if (dl_busy(app)) {
            if (queued_at(app, id) >= 0) {
                lgs_api_error(j, "that game is queued already");
                return 409;
            }
            if (enqueue(app, id) != 1) {
                lgs_api_error(j, "the queue is full");
                return 409;
            }
            api_queued(app, j, id);
            return 200;
        }
        if (start_download(app, id, NULL) != 0) {
            lgs_api_error(j, "cannot start the download");
            return 500;
        }
        api_download(app, j);
    } else if (strcmp(path, "/api/download/cancel") == 0) {
        cancel_download(app);
        api_download(app, j);
    } else if (strcmp(path, "/api/queue") == 0) {
        api_queue(app, j);
    } else if (strcmp(path, "/api/queue/remove") == 0) {
        char hex[LGS_GAME_ID_LEN * 2u + 1u];
        uint8_t id[LGS_GAME_ID_LEN];

        if (lgs_http_param(req->params, "id", hex, sizeof(hex)) != 0 || lgs_id_from_hex(id, hex) != 0) {
            lgs_api_error(j, "id must be a 32-character lowercase hex game id");
            return 400;
        }
        if (lgs_node_unqueue(app, id) != 0) {
            lgs_api_error(j, "that game isn't queued");
            return 404;
        }
        api_queue(app, j);
    } else if (strcmp(path, "/api/rescan") == 0) {
        rescan(app);
        api_local(app, j);
    } else {
        lgs_api_error(j, "unknown endpoint");
        return 404;
    }
    return 200;
}

static void http_close(lgs_node *app, size_t index)
{
    lgs_http_conn *h = app->http[index];

    if (h == NULL) {
        return;
    }
    lgs_sock_close(h->sock);
    lgs_free(h->out);
    lgs_free(h);
    app->http[index] = NULL;
}

/* Queues the whole response; it is written as the socket allows. */
static void http_respond(lgs_http_conn *h, int status, lgs_json *j)
{
    static const char oom[] = "{\"error\":\"out of memory\"}";
    const char *body = j->buf;
    size_t body_len = j->len;
    char head[256];
    size_t head_len;

    if (j->failed || body == NULL) {
        status = 500;
        body = oom;
        body_len = sizeof(oom) - 1u;
    }
    head_len = lgs_http_head(head, sizeof(head), status, "application/json", body_len + 1u);
    h->out = (char *)lgs_malloc(head_len + body_len + 1u);
    if (h->out == NULL) {
        return;
    }
    memcpy(h->out, head, head_len);
    memcpy(h->out + head_len, body, body_len);
    h->out[head_len + body_len] = '\n';
    h->out_len = head_len + body_len + 1u;
    h->out_off = 0;
}

/* Returns -1 when the connection is finished or broken. */
static int http_io(lgs_node *app, lgs_http_conn *h)
{
    if (h->out == NULL) {
        lgs_http_req req;
        lgs_json j;
        long n = lgs_tcp_recv(h->sock, h->in + h->in_len, sizeof(h->in) - h->in_len);
        int rc;

        if (n <= 0) {
            return (int)n;
        }
        h->in_len += (size_t)n;
        rc = lgs_http_parse(h->in, h->in_len, &req);
        if (rc == 0 && h->in_len < sizeof(h->in)) {
            return 0;
        }
        lgs_json_init(&j);
        if (rc <= 0) {
            lgs_api_error(&j, "malformed request");
            http_respond(h, 400, &j);
        } else {
            int status = route(app, &req, &j);
            http_respond(h, status, &j);
        }
        lgs_json_free(&j);
        if (h->out == NULL) {
            return -1;
        }
    }
    while (h->out_off < h->out_len) {
        long n = lgs_tcp_send(h->sock, h->out + h->out_off, h->out_len - h->out_off);
        if (n <= 0) {
            return (int)n;
        }
        h->out_off += (size_t)n;
    }
    return -1;
}

static void http_accept(lgs_node *app)
{
    for (;;) {
        uint32_t from = 0, to = 0;
        lgs_sock fd = lgs_tcp_accept_from(app->http_sock, &from, &to);
        size_t i;

        if (fd == LGS_SOCK_NONE) {
            return;
        }
        /* This machine's own connections come from 127.x, or from the address they reached. */
        if (app->http_loopback_check && (from >> 24) != 127u && from != to) {
            lgs_logf("control API: refused a connection from %u.%u.%u.%u", (unsigned)(from >> 24),
                     (unsigned)((from >> 16) & 0xffu), (unsigned)((from >> 8) & 0xffu), (unsigned)(from & 0xffu));
            lgs_sock_close(fd);
            continue;
        }
        for (i = 0; i < LGS_MAX_HTTP; i++) {
            if (app->http[i] == NULL) {
                break;
            }
        }
        if (i == LGS_MAX_HTTP) {
            /* Full: drop the oldest so stalled or leaked clients cannot lock out the UI. */
            size_t oldest = 0;
            size_t k;
            for (k = 1; k < LGS_MAX_HTTP; k++) {
                if ((int32_t)(app->http[k]->start_ms - app->http[oldest]->start_ms) < 0) {
                    oldest = k;
                }
            }
            http_close(app, oldest);
            i = oldest;
        }
        app->http[i] = (lgs_http_conn *)lgs_calloc(1, sizeof(lgs_http_conn));
        if (app->http[i] == NULL) {
            lgs_sock_close(fd);
            continue;
        }
        app->http[i]->sock = fd;
        app->http[i]->start_ms = lgs_plat_now_ms();
    }
}

/* Called often during long work on a download's files (making or checking thousands takes a console many seconds), so that
 * the node stays on the others' lists and its API answers. Nothing here may change the download or the games shared. */
static void breathe(lgs_node *app)
{
    uint32_t now = lgs_plat_now_ms();
    size_t i;

    if (app->breathing || (int32_t)(now - app->next_breath) < 0) {
        return;
    }
    app->breathing = 1;
    if ((int32_t)(now - app->next_announce) >= 0) {
        announce(app);
        app->next_announce = now + LGS_ANNOUNCE_MS;
    }
    handle_udp(app);
    if (app->http_sock != LGS_SOCK_NONE) {
        http_accept(app);
    }
    for (i = 0; i < LGS_MAX_HTTP; i++) {
        if (app->http[i] != NULL && http_io(app, app->http[i]) != 0) {
            http_close(app, i);
        }
    }
    app->next_breath = lgs_plat_now_ms() + LGS_BREATHE_MS;
    app->breathing = 0;
}

/* Whether something else wants the node's time: a console connecting, a download to do, or a stop. */
static int wanted_elsewhere(lgs_node *app)
{
    lgs_pollent pe = { 0 };

    pe.sock = app->listener;
    pe.want_read = 1;
    return stop_asked(app) || dl_busy(app) || (lgs_poll(&pe, 1, 0) > 0 && pe.readable);
}

/* One step towards sharing the files in the next package that isn't yet: its disc opened and its files listed; then its
 * id, from an earlier run or worked out while nothing else wants the node. */
static void share_boxed(lgs_node *app, uint32_t now)
{
    lgs_boxed *b = NULL;
    dir_ctx ctx = { 0 };
    char why[64] = "";
    size_t i;

    for (i = 0; i < app->boxed_count && b == NULL; i++) {
        if (app->boxed[i]->settled && !app->boxed[i]->failed && !app->boxed[i]->shared) {
            b = app->boxed[i];
        }
    }
    if (b == NULL || (int32_t)(now - app->next_boxed) < 0) {
        return;
    }
    if (!b->listed) {
        lgs_local *g = b->g;

        g->disc = (lgs_disc *)lgs_calloc(1, sizeof(*g->disc));
        if (g->disc == NULL || lgs_disc_open(g->disc, b->package, why, sizeof(why)) != 0) {
            b->failed = 1;
        } else if (lgs_disc_list(g->disc, &g->manifest) != 0 || lgs_manifest_finish(&g->manifest) != 0 ||
                   g->manifest.total == 0u) {
            b->failed = 1;
            lgs_snprintf(why, sizeof(why), "its files can't be listed or have names that can't be shared");
        }
        if (b->failed) {
            lgs_logf("%s is shared as a package only: %s", g->rec.title, why[0] != '\0' ? why : "out of memory");
            lgs_free(g->disc);
            g->disc = NULL;
            lgs_manifest_free(&g->manifest);
            return;
        }
        g->rec.size = g->manifest.total;
        g->rec.chunk_size = lgs_chunk_size_for(g->manifest.total);
        b->listed = 1;
        b->shared = kept_id(app, g);
    }
    if (!b->shared) {
        const uint32_t from = now;

        for (i = 0; i < LGS_MAX_CONNS; i++) {
            if (app->conns[i] != NULL) {
                return;
            }
        }
        if (dl_busy(app)) {
            return;
        }
        ctx.m = &b->g->manifest;
        ctx.app = app;
        ctx.disc = b->g->disc;
        ctx.gives_way = 1;
        b->shared = lgs_manifest_compute_id(&b->g->manifest, dir_read, &ctx, b->g->rec.id) == 0;
        lgs_disc_rest(b->g->disc);
        if (!b->shared) {
            if (wanted_elsewhere(app)) {
                app->next_boxed = lgs_plat_now_ms() + LGS_BOXED_AGAIN_MS;
            } else {
                b->failed = 1;
                lgs_logf("%s is shared as a package only: it can't be read whole", b->g->rec.title);
            }
            return;
        }
        lgs_logf("read %s's package in %u ms", b->g->rec.title, (unsigned)(lgs_plat_now_ms() - from));
        report_games(app);
    }
    lgs_logf("sharing %s with original Xboxes too, %zu files from its package", b->g->rec.title, b->g->manifest.count);
}

static int open_http(lgs_node *app)
{
    if (app->http_port == 0u) {
        return 0;
    }
    app->http_sock = lgs_tcp_listen(app->http_ip, app->http_port);
    if (app->http_sock == LGS_SOCK_NONE && app->http_ip == LGS_LOOPBACK) {
        /* Where 127.0.0.1 can't be bound, every address, taking only this machine's connections. */
        app->http_sock = lgs_tcp_listen(0u, app->http_port);
        app->http_loopback_check = app->http_sock != LGS_SOCK_NONE;
        if (app->http_loopback_check) {
            lgs_logf("control API: 127.0.0.1 can't be bound here, so it listens on every address, for this machine alone");
        }
    }
    if (app->http_sock == LGS_SOCK_NONE) {
        lgs_logf("cannot listen on the control API port %u", (unsigned)app->http_port);
        return -1;
    }
    lgs_logf("control API on http://127.0.0.1:%u/api/status", (unsigned)app->http_port);
    return 0;
}

/* ---- lifecycle ---- */

void lgs_logf(const char *fmt, ...)
{
    char line[512];
    va_list ap;

    va_start(ap, fmt);
    lgs_vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    lgs_plat_log(line);
}

void lgs_node_config_defaults(lgs_node_config *cfg)
{
    memset(cfg, 0, sizeof(*cfg));
    lgs_snprintf(cfg->name, sizeof(cfg->name), "lgs");
    lgs_snprintf(cfg->share, sizeof(cfg->share), ".");
    cfg->system = LGS_SYSTEM_PC;
    cfg->udp_port = LGS_UDP_PORT;
    cfg->tcp_port = LGS_TCP_PORT;
    cfg->http_port = LGS_HTTP_PORT;
    cfg->http_ip = LGS_LOOPBACK;
    cfg->broadcast = 0xffffffffu;
}

/* A folder to share, unless it's one already (or the list is full). */
static void add_folder(lgs_node *app, const char *folder)
{
    size_t i;

    if (folder[0] == '\0' || app->folder_count >= LGS_NODE_MAX_FOLDERS) {
        return;
    }
    for (i = 0; i < app->folder_count; i++) {
        if (strcmp(app->folders[i], folder) == 0) {
            return;
        }
    }
    lgs_snprintf(app->folders[app->folder_count++], LGS_PATH_CAP, "%s", folder);
}

static lgs_node *node_alloc(const lgs_node_config *cfg)
{
    lgs_node *app = (lgs_node *)lgs_calloc(1, sizeof(*app));
    size_t i;

    if (app == NULL) {
        return NULL;
    }
    app->system = cfg->system;
    memcpy(app->name, cfg->name, sizeof(app->name));
    app->name[sizeof(app->name) - 1u] = '\0';
    memcpy(app->share, cfg->share, sizeof(app->share));
    memcpy(app->share_display, cfg->share_display, sizeof(app->share_display));
    lgs_snprintf(app->content, sizeof(app->content), "%s", cfg->content[0] != '\0' ? cfg->content : cfg->share);
    add_folder(app, app->share);
    add_folder(app, app->content);
    for (i = 0; i < cfg->folder_count && i < LGS_NODE_MAX_FOLDERS; i++) {
        add_folder(app, cfg->folders[i]);
    }
    app->title_fn = cfg->title_fn;
    app->title_ctx = cfg->title_ctx;
    app->stop_fn = cfg->stop_fn;
    app->stop_ctx = cfg->stop_ctx;
    app->scanned_fn = cfg->scanned_fn;
    app->scanned_ctx = cfg->scanned_ctx;
    if (cfg->known_count > 0u && cfg->known != NULL &&
        (app->kept = (lgs_known_game *)lgs_calloc(cfg->known_count, sizeof(*app->kept))) != NULL) {
        memcpy(app->kept, cfg->known, cfg->known_count * sizeof(*app->kept));
        app->kept_count = cfg->known_count;
    }
    lgs_snprintf(app->covers_dir, sizeof(app->covers_dir), "%s", cfg->covers);
    app->udp_port = cfg->udp_port;
    app->tcp_port = cfg->tcp_port;
    app->http_port = cfg->http_port;
    app->http_ip = cfg->http_ip;
    app->broadcast = cfg->broadcast;
    app->seed_count = cfg->seed_count > LGS_MAX_SEEDS ? LGS_MAX_SEEDS : cfg->seed_count;
    memcpy(app->seeds, cfg->seeds, app->seed_count * sizeof(app->seeds[0]));
    app->throttle_ms = cfg->throttle_ms;
    app->rescan_ms = cfg->rescan_ms;
    app->next_rescan = lgs_plat_now_ms() + cfg->rescan_ms;
    app->isvr_port = cfg->isvr_port;
    app->udp = LGS_SOCK_NONE;
    app->listener = LGS_SOCK_NONE;
    app->http_sock = LGS_SOCK_NONE;
    app->id = make_id(app->name);
    lgs_peers_init(&app->peers);
    lgs_transfer_init(&app->xfer);
    lgs_manifest_init(&app->dl_manifest);
    scan_share(app);
    app->queue_fn = cfg->queue_fn;
    app->queue_ctx = cfg->queue_ctx;
    for (i = 0; cfg->queue != NULL && i < cfg->queue_count && app->queue_count < LGS_NODE_MAX_QUEUE; i++) {
        if (find_local(app, cfg->queue[i].id) == NULL && queued_at(app, cfg->queue[i].id) < 0) {
            app->queue[app->queue_count++] = cfg->queue[i];
        }
    }
    return app;
}

lgs_node *lgs_node_create_offline(const lgs_node_config *cfg)
{
    return node_alloc(cfg);
}

lgs_node *lgs_node_create(const lgs_node_config *cfg)
{
    lgs_node *app = node_alloc(cfg);

    if (app == NULL) {
        return NULL;
    }
    if (stop_asked(app)) {
        lgs_node_destroy(app);
        return NULL;
    }
    app->udp = lgs_udp_open(app->udp_port);
    app->listener = lgs_tcp_listen(0u, app->tcp_port);
    if (app->udp == LGS_SOCK_NONE || app->listener == LGS_SOCK_NONE) {
        lgs_logf("cannot open the discovery (udp %u) or transfer (tcp %u) port",
                 (unsigned)app->udp_port, (unsigned)app->tcp_port);
        lgs_node_destroy(app);
        return NULL;
    }
    if (open_http(app) != 0) {
        lgs_node_destroy(app);
        return NULL;
    }
    /* Net Disc is extra: without its port the rest runs. */
    if (app->isvr_port != 0u) {
        app->isvr = lgs_isvr_open((const char (*)[LGS_PATH_CAP])app->folders, app->folder_count, 0u, app->isvr_port);
        if (app->isvr == NULL) {
            lgs_logf("net disc: cannot listen on tcp %u", (unsigned)app->isvr_port);
        }
    }
    return app;
}

int lgs_node_start_download(lgs_node *app, const uint8_t *id)
{
    if (dl_busy(app)) {
        return lgs_id_equal(app->want_id, id) ? -1 : enqueue(app, id);
    }
    return start_download(app, id, NULL);
}

size_t lgs_node_queue(const lgs_node *app, lgs_queued *out, size_t cap)
{
    const size_t n = app->queue_count < cap ? app->queue_count : cap;

    memcpy(out, app->queue, n * sizeof(out[0]));
    return n;
}

int lgs_node_unqueue(lgs_node *app, const uint8_t *id)
{
    const int at = queued_at(app, id);

    if (at < 0) {
        return -1;
    }
    lgs_logf("%s taken out of the queue", app->queue[at].title[0] != '\0' ? app->queue[at].title : "a game");
    unqueue_at(app, (size_t)at);
    report_queue(app);
    return 0;
}

size_t lgs_node_peer_count(const lgs_node *app)
{
    size_t peers = 0;
    size_t i;

    for (i = 0; i < app->peers.count; i++) {
        if (app->peers.peers[i].id != 0u) {
            peers++;
        }
    }
    return peers;
}

const lgs_game *lgs_node_local_game(const lgs_node *app, size_t index)
{
    return index < app->local_count ? &app->local[index]->rec : NULL;
}

size_t lgs_node_network(const lgs_node *app, lgs_net_game *out, size_t cap)
{
    size_t n = 0;
    size_t i;

    for (i = 0; i < app->peers.count; i++) {
        const lgs_peer *peer = &app->peers.peers[i];
        size_t k;

        if (peer->id == 0u || (peer->caps & LGS_CAP_SEEDER) == 0u) {
            continue;
        }
        for (k = 0; k < peer->game_count; k++) {
            const lgs_game *game = &peer->games[k];
            size_t j;

            if (!lgs_game_listed(game, app->system)) {
                continue;
            }
            for (j = 0; j < n && !lgs_id_equal(out[j].game.id, game->id); j++) {
            }
            if (j < n) {
                out[j].seeders++;
                continue;
            }
            if (n == cap) {
                continue;
            }
            out[n].game = *game;
            out[n].seeders = 1u;
            out[n].local = find_local((lgs_node *)app, game->id) != NULL;
            n++;
        }
    }
    return n;
}

/* Timers first, then one wait for socket readiness, then the ready sockets. */
void lgs_node_step(lgs_node *app, unsigned max_wait_ms)
{
    lgs_pollent ents[2 + LGS_MAX_CONNS + 1 + LGS_MAX_HTTP + 1 + LGS_ISVR_MAX_CONNS];
    size_t isvr_first;
    size_t isvr_count = 0;
    size_t conn_slot[LGS_MAX_CONNS];
    size_t http_slot[LGS_MAX_HTTP];
    size_t conn_first;
    size_t conn_count = 0;
    size_t http_listen = (size_t)-1;
    size_t http_first;
    size_t http_count = 0;
    size_t n = 0;
    uint32_t now = lgs_plat_now_ms();
    size_t i;

    lgs_peers_prune(&app->peers, now, LGS_PEER_TIMEOUT_MS);
    /* Here, a step after one ended, so its end (done, failed) is seen before the next starts. */
    advance_queue(app);
    rotate_queue(app, now);
    if (app->dl_state == LGS_DL_ACTIVE && app->xfer.done_count != app->progress_done &&
        (int32_t)(now - app->next_progress) >= 0) {
        save_progress(app);
        app->next_progress = now + LGS_PROGRESS_MS;
    }
    if ((int32_t)(now - app->next_announce) >= 0) {
        announce(app);
        app->next_announce = now + LGS_ANNOUNCE_MS;
    }
    if ((app->dl_state == LGS_DL_SEARCHING || app->dl_state == LGS_DL_ACTIVE) &&
        (int32_t)(now - app->next_search) >= 0) {
        search_seeders(app);
        app->next_search = now + LGS_SEARCH_MS;
    }
    if (app->dl_state == LGS_DL_ACTIVE && (int32_t)(now - app->next_timeout_check) >= 0) {
        check_timeouts(app);
        app->next_timeout_check = now + LGS_TIMEOUT_CHECK_MS;
    }
    if (app->dl_state == LGS_DL_VERIFYING) {
        finish_download(app);
    } else if (app->dl_state == LGS_DL_FAILED && client_count(app) > 0u) {
        close_clients(app);
    }
    pump_download(app);
    update_rate(app, now);
    for (i = 0; i < LGS_MAX_CONNS; i++) {
        const lgs_conn *c = app->conns[i];
        if (c != NULL && ((c->role == LGS_ROLE_COVERS && (uint32_t)(now - c->started_ms) > LGS_COVER_CONN_MS) ||
                          (c->out != NULL && (int32_t)(now - c->out_ms) > (int32_t)LGS_SEND_STALL_MS))) {
            conn_close(app, i);
        }
    }
    if (app->rescan_ms > 0u && (int32_t)(now - app->next_rescan) >= 0) {
        periodic_rescan(app);
        app->next_rescan = lgs_plat_now_ms() + app->rescan_ms;
    }
    share_boxed(app, now);
    if ((int32_t)(now - app->next_cover) >= 0) {
        /* Soon again while no console is known yet, so the first covers don't wait a whole round. */
        app->next_cover = now + (app->peers.count ? LGS_COVER_EVERY_MS : 1000u);
        ask_covers(app, now);
    }
    for (i = 0; i < LGS_MAX_HTTP; i++) {
        if (app->http[i] != NULL &&
            (uint32_t)(now - app->http[i]->start_ms) > LGS_HTTP_TIMEOUT_MS) {
            http_close(app, i);
        }
    }

    memset(ents, 0, sizeof(ents));
    ents[n].sock = app->udp;
    ents[n++].want_read = 1;
    ents[n].sock = app->listener;
    ents[n++].want_read = 1;
    conn_first = n;
    for (i = 0; i < LGS_MAX_CONNS; i++) {
        const lgs_conn *c = app->conns[i];
        if (c == NULL) {
            continue;
        }
        ents[n].sock = c->sock;
        ents[n].want_write = c->state == LGS_CONN_CONNECTING || c->out != NULL;
        ents[n].want_read = !ents[n].want_write;
        conn_slot[conn_count++] = i;
        n++;
    }
    if (app->http_sock != LGS_SOCK_NONE) {
        http_listen = n;
        ents[n].sock = app->http_sock;
        ents[n++].want_read = 1;
    }
    http_first = n;
    for (i = 0; i < LGS_MAX_HTTP; i++) {
        const lgs_http_conn *h = app->http[i];
        if (h == NULL) {
            continue;
        }
        ents[n].sock = h->sock;
        ents[n].want_read = h->out == NULL;
        ents[n].want_write = h->out != NULL;
        http_slot[http_count++] = i;
        n++;
    }
    isvr_first = n;
    if (app->isvr != NULL) {
        isvr_count = lgs_isvr_poll_fill(app->isvr, ents + n, sizeof(ents) / sizeof(ents[0]) - n);
        n += isvr_count;
    }

    if (lgs_poll(ents, n, max_wait_ms) <= 0) {
        return;
    }
    if (app->isvr != NULL) {
        lgs_isvr_poll_done(app->isvr, ents + isvr_first, isvr_count);
    }
    if (ents[0].readable) {
        handle_udp(app);
    }
    if (ents[1].readable) {
        accept_conns(app);
    }
    for (i = 0; i < conn_count; i++) {
        const lgs_pollent *e = &ents[conn_first + i];
        size_t slot = conn_slot[i];
        lgs_conn *c = app->conns[slot];

        if (c == NULL || c->sock != e->sock || (!e->readable && !e->writable)) {
            continue;
        }
        if (c->state == LGS_CONN_CONNECTING) {
            if (lgs_tcp_connect_result(c->sock) != 0) {
                conn_close(app, slot);
                continue;
            }
            c->state = LGS_CONN_ACTIVE;
            if ((c->role == LGS_ROLE_COVERS ? send_cover_reqs(app, c) : send_want(app, c)) != 0) {
                conn_close(app, slot);
            }
        } else if ((c->out != NULL ? reply_flush(c) : conn_read(app, c)) != 0) {
            conn_close(app, slot);
        }
    }
    for (i = 0; i < http_count; i++) {
        const lgs_pollent *e = &ents[http_first + i];
        size_t slot = http_slot[i];
        lgs_http_conn *h = app->http[slot];

        if (h != NULL && h->sock == e->sock && (e->readable || e->writable) &&
            http_io(app, h) != 0) {
            http_close(app, slot);
        }
    }
    if (http_listen != (size_t)-1 && ents[http_listen].readable) {
        http_accept(app);
    }
}

void lgs_node_destroy(lgs_node *app)
{
    size_t i;

    if (app == NULL) {
        return;
    }
    if (app->dl_state == LGS_DL_ACTIVE && app->xfer.chunks != NULL) {
        save_progress(app);
        lgs_logf("download stopped at %u of %u chunks; it carries on from there next time", app->xfer.done_count,
                 app->xfer.chunk_count);
    }
    if (app->udp != LGS_SOCK_NONE) {
        send_bye(app);
    }
    for (i = 0; i < LGS_MAX_CONNS; i++) {
        conn_close(app, i);
    }
    for (i = 0; i < LGS_MAX_HTTP; i++) {
        http_close(app, i);
    }
    lgs_isvr_close(app->isvr);
    if (app->http_sock != LGS_SOCK_NONE) {
        lgs_sock_close(app->http_sock);
    }
    if (app->listener != LGS_SOCK_NONE) {
        lgs_sock_close(app->listener);
    }
    if (app->udp != LGS_SOCK_NONE) {
        lgs_sock_close(app->udp);
    }
    for (i = 0; i < app->local_count; i++) {
        free_local(app->local[i]);
    }
    for (i = 0; i < app->pending_count; i++) {
        free_local(app->pending[i]);
    }
    for (i = 0; i < app->boxed_count; i++) {
        free_boxed(app->boxed[i]);
    }
    lgs_transfer_free(&app->xfer);
    lgs_manifest_free(&app->dl_manifest);
    lgs_free(app->kept);
    lgs_free(app);
}
