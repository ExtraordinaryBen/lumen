#ifndef AGS_NODE_H
#define AGS_NODE_H

#include "ags_api.h"
#include "ags_manifest.h"
#include "ags_peers.h"
#include "ags_plat.h"

/* One Game Share node: LAN discovery, seeding, one download at a time with more waiting their turn, and the control
 * API. All I/O goes through ags_plat.h; the caller drives it with ags_node_step. */

#define AGS_NODE_MAX_SEEDS 16
/* The most downloads waiting their turn behind the one running. */
#define AGS_NODE_MAX_QUEUE 32
/* The most folders shared: the share, the content folder and the others. */
#define AGS_NODE_MAX_FOLDERS 16
#define AGS_LOOPBACK 0x7f000001u

typedef struct ags_node ags_node;

/* Whether a game's file at path (a folder game's default.xex, or a content package's first package) is a game to
 * share, with its title written into title (cap bytes), or left empty for its folder's name or its title ID, and its
 * title ID into *title_id when it's known: 1 when it is, 0 to leave it out (a save, or not a package). Called on the
 * node's thread. */
typedef int (*ags_title_fn)(void *ctx, const char *path, char *title, size_t cap, uint32_t *title_id);

/* Whether the node's owner wants it stopped: asked between games while the shared folders are scanned (reading both
 * ends of every file of every game takes seconds), so a stop isn't held up by a scan. Called on the node's thread. */
typedef int (*ags_stop_fn)(void *ctx);

/* A game's id as a scan worked it out, for the node's owner to keep between runs (Lumen keeps them in lumen.db) and
 * give back, so the next scan needn't read every file's ends again. dir and start name the game as the scan finds it
 * (a folder game's folder and ""; a package's shared folder and "<title ID>/<type>"); stamp sums up its files' paths,
 * sizes and dates, so a game whose files changed has its id worked out again. */
typedef struct {
    char dir[AGS_PATH_CAP];
    char start[AGS_MAX_PATH + 1u];
    uint8_t stamp[AGS_GAME_ID_LEN];
    uint8_t id[AGS_GAME_ID_LEN];
} ags_known_game;

/* The games a scan found, each with its id, once it finishes (and after a download is added): for the owner to keep.
 * Called on the node's thread; games is the node's until it returns. */
typedef void (*ags_scanned_fn)(void *ctx, const ags_known_game *games, size_t count);

/* A download to do: the game's id, and its title and size as far as they're known (empty and 0 for a game no console
 * has been seen sharing yet). */
typedef struct {
    uint8_t id[AGS_GAME_ID_LEN];
    char title[AGS_TITLE_LEN];
    uint64_t size;
} ags_queued;

/* The downloads still to do, whenever they change: the one running (NULL when none is), then those waiting, in turn.
 * For the owner to keep between runs (Lumen keeps them in lumen.db) and give back, so downloads stopped by the node's
 * end carry on when it's made again, from where they were. Called on the node's thread; the entries are the node's
 * until it returns. */
typedef void (*ags_queue_fn)(void *ctx, const ags_queued *running, const ags_queued *waiting, size_t count);

typedef struct {
    char name[AGS_NAME_LEN];
    /* Native path of the share folder, where downloaded folder games go. It and the other folders are shared alike:
     * a folder in one holding a default.xex is a game, and so is each <title ID>\<type> folder of content packages
     * (Games on Demand 00007000, arcade 000D0000, original Xbox 00005000), there or in a folder in it. */
    char share[AGS_PATH_CAP];
    /* Where downloaded content packages go, as <title ID>\<type>, shared too: the console's
     * Content\0000000000000000; empty for the share. */
    char content[AGS_PATH_CAP];
    /* More folders shared, as the share is. */
    char folders[AGS_NODE_MAX_FOLDERS][AGS_PATH_CAP];
    size_t folder_count;
    /* Where covers are kept as <title ID>.jpg or .png, shared with the other consoles and filled from theirs: empty
     * for none. */
    char covers[AGS_PATH_CAP];
    /* Names games, and says which packages are games; NULL to share each, by its folder's name or its title ID. */
    ags_title_fn title_fn;
    void *title_ctx;
    /* NULL for a scan that always runs to its end. */
    ags_stop_fn stop_fn;
    void *stop_ctx;
    /* Games' ids from an earlier run, copied when the node is made; NULL to work every one out. */
    const ags_known_game *known;
    size_t known_count;
    /* NULL when the owner keeps no ids. */
    ags_scanned_fn scanned_fn;
    void *scanned_ctx;
    /* Downloads from an earlier run, started in turn (a game shared here already is left out); NULL for none. */
    const ags_queued *queue;
    size_t queue_count;
    /* NULL when the owner keeps no downloads. */
    ags_queue_fn queue_fn;
    void *queue_ctx;
    /* how the share folder is shown in the API (e.g. "Hdd:\Games"); empty = share */
    char share_display[AGS_PATH_CAP];
    uint16_t udp_port;
    uint16_t tcp_port;
    uint16_t http_port;       /* 0 disables the control API */
    uint32_t http_ip;         /* address the API binds to, normally AGS_LOOPBACK */
    uint32_t broadcast;
    ags_seed seeds[AGS_NODE_MAX_SEEDS];   /* extra peers announced to by unicast */
    size_t seed_count;
    unsigned throttle_ms;     /* delay per served chunk, tests only */
    /* How often the shared folders are scanned again for games added, changed or taken away; 0 never. A game a
     * rescan finds is shared once a second rescan finds it unchanged, so one still being copied in isn't. */
    unsigned rescan_ms;
    uint16_t isvr_port;       /* Net Disc (ags_isvr.h): the share's ISOs over NetISO's protocol; 0 disables */
} ags_node_config;

void ags_node_config_defaults(ags_node_config *cfg);

/* Scans the share and opens the sockets. NULL on failure (logged), or when stop_fn asked for a stop during the scan. */
ags_node *ags_node_create(const ags_node_config *cfg);
/* Scans the share only, no sockets: for listing games. */
ags_node *ags_node_create_offline(const ags_node_config *cfg);
/* Runs timers and handles whatever I/O is ready, waiting at most max_wait_ms. */
void ags_node_step(ags_node *node, unsigned max_wait_ms);
/* Announces BYE, closes everything and frees the node. */
void ags_node_destroy(ags_node *node);

/* 0 = started (looking for consoles that share it until one is found), 1 = queued behind the download running, -1 =
 * it's running or queued already, or the queue is full. A download whose partial folder a stopped one left carries
 * on from where that got to. */
int ags_node_start_download(ags_node *node, const uint8_t *id);
/* The downloads waiting their turn into out, at most cap of them: how many. */
size_t ags_node_queue(const ags_node *node, ags_queued *out, size_t cap);
/* A waiting download taken out of the queue: 0 when it was there. */
int ags_node_unqueue(ags_node *node, const uint8_t *id);
/* How many other consoles are seen on the network. */
size_t ags_node_peer_count(const ags_node *node);
/* The shared folders scanned again now, as POST /api/rescan does: every game found is shared, those whose files are as
 * they were keeping their ids, so only new or changed games are read. */
void ags_node_rescan(ags_node *node);
/* 1 while a download is searching, receiving or verifying. */
int ags_node_busy(const ags_node *node);
/* The download, as /api/download has it: its strings point into the node until its next step, and the path into
 * path_buf (cap bytes). */
void ags_node_download(ags_node *node, ags_dl_status *status, char *path_buf, size_t cap);
/* Stops the download and deletes what had come, as /api/download/cancel does; the next waiting starts. (The node's
 * end stops a download too, keeping what had come for the next run to carry on from.) */
void ags_node_cancel_download(ags_node *node);
/* Shared games: 0..count-1, NULL past the end. */
const ags_game *ags_node_local_game(const ags_node *node, size_t index);

/* A game on the network: the other consoles' games, one row per game however many share it. */
typedef struct {
    ags_game game;
    /* How many consoles share it, and whether this one has it too. */
    uint32_t seeders;
    int local;
} ags_net_game;

/* The network's games into out, at most cap of them, in the order they were first seen: how many. */
size_t ags_node_network(const ags_node *node, ags_net_game *out, size_t cap);
/* Goes up with each cover another console has sent, written to the covers folder. */
uint32_t ags_node_covers_received(const ags_node *node);

/* printf-style logging through ags_plat_log. */
void ags_logf(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

#endif
