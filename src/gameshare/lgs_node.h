#ifndef LGS_NODE_H
#define LGS_NODE_H

#include "lgs_api.h"
#include "lgs_manifest.h"
#include "lgs_peers.h"
#include "lgs_plat.h"

/* One Game Share node: LAN discovery, seeding, one download at a time with more waiting their turn, and the control
 * API. All I/O goes through lgs_plat.h; the caller drives it with lgs_node_step. */

#define LGS_NODE_MAX_SEEDS 16
/* The most downloads waiting their turn behind the one running. */
#define LGS_NODE_MAX_QUEUE 32
/* The most folders shared: the share, the content folder and the others. */
#define LGS_NODE_MAX_FOLDERS 16
#define LGS_LOOPBACK 0x7f000001u

typedef struct lgs_node lgs_node;

/* Whether a game's file at path (a folder game's default.xex or default.xbe, or a content package's first package) is a game to
 * share, with its title written into title (cap bytes), or left empty for its folder's name or its title ID, and its
 * title ID into *title_id when it's known: 1 when it is, 0 to leave it out (a save, or not a package). Called on the
 * node's thread. */
typedef int (*lgs_title_fn)(void *ctx, const char *path, char *title, size_t cap, uint32_t *title_id);

/* Whether the node's owner wants it stopped: asked between games while the shared folders are scanned (reading both
 * ends of every file of every game takes seconds), so a stop isn't held up by a scan. Called on the node's thread. */
typedef int (*lgs_stop_fn)(void *ctx);

/* A game's id as a scan worked it out, for the node's owner to keep between runs (Lumen keeps them in lumen.db) and
 * give back, so the next scan needn't read every file's ends again. dir and start name the game as the scan finds it
 * (a folder game's folder and ""; a package's shared folder and "<title ID>/<type>"); stamp sums up its files' paths,
 * sizes and dates, so a game whose files changed has its id worked out again. */
typedef struct {
    char dir[LGS_PATH_CAP];
    char start[LGS_MAX_PATH + 1u];
    uint8_t stamp[LGS_GAME_ID_LEN];
    uint8_t id[LGS_GAME_ID_LEN];
} lgs_known_game;

/* The games a scan found, each with its id, once it finishes (and after a download is added): for the owner to keep.
 * Called on the node's thread; games is the node's until it returns. */
typedef void (*lgs_scanned_fn)(void *ctx, const lgs_known_game *games, size_t count);

/* A download to do: the game's id, and its title and size as far as they're known (empty and 0 for a game no console
 * has been seen sharing yet). */
typedef struct {
    uint8_t id[LGS_GAME_ID_LEN];
    char title[LGS_TITLE_LEN];
    uint64_t size;
} lgs_queued;

/* The downloads still to do, whenever they change: the one running (NULL when none is), then those waiting, in turn.
 * For the owner to keep between runs (Lumen keeps them in lumen.db) and give back, so downloads stopped by the node's
 * end carry on when it's made again, from where they were. Called on the node's thread; the entries are the node's
 * until it returns. */
typedef void (*lgs_queue_fn)(void *ctx, const lgs_queued *running, const lgs_queued *waiting, size_t count);

typedef struct {
    char name[LGS_NAME_LEN];
    /* What this node runs on (LGS_SYSTEM_...), announced to the others, and what decides which of their games it's
     * offered (lgs_game_for): a PC unless set. */
    uint16_t system;
    /* Native path of the share folder, where downloaded folder games go. It and the other folders are shared alike:
     * a folder in one holding a default.xex or default.xbe is a game, and so is each <title ID>\<type> folder of content packages
     * (Games on Demand 00007000, arcade 000D0000, original Xbox 00005000), there or in a folder in it. */
    char share[LGS_PATH_CAP];
    /* Where downloaded content packages go, as <title ID>\<type>, shared too: the console's
     * Content\0000000000000000; empty for the share. */
    char content[LGS_PATH_CAP];
    /* More folders shared, as the share is. */
    char folders[LGS_NODE_MAX_FOLDERS][LGS_PATH_CAP];
    size_t folder_count;
    /* Where covers are kept as <title ID>.jpg or .png, shared with the other consoles and filled from theirs: empty
     * for none. */
    char covers[LGS_PATH_CAP];
    /* Names games, and says which packages are games; NULL to share each, by its folder's name or its title ID. */
    lgs_title_fn title_fn;
    void *title_ctx;
    /* NULL for a scan that always runs to its end. */
    lgs_stop_fn stop_fn;
    void *stop_ctx;
    /* Games' ids from an earlier run, copied when the node is made; NULL to work every one out. */
    const lgs_known_game *known;
    size_t known_count;
    /* NULL when the owner keeps no ids. */
    lgs_scanned_fn scanned_fn;
    void *scanned_ctx;
    /* Downloads from an earlier run, started in turn (a game shared here already is left out); NULL for none. */
    const lgs_queued *queue;
    size_t queue_count;
    /* NULL when the owner keeps no downloads. */
    lgs_queue_fn queue_fn;
    void *queue_ctx;
    /* how the share folder is shown in the API (e.g. "Hdd:\Games"); empty = share */
    char share_display[LGS_PATH_CAP];
    uint16_t udp_port;
    uint16_t tcp_port;
    uint16_t http_port;       /* 0 disables the control API */
    uint32_t http_ip;         /* address the API binds to, normally LGS_LOOPBACK */
    uint32_t broadcast;
    lgs_seed seeds[LGS_NODE_MAX_SEEDS];   /* extra peers announced to by unicast */
    size_t seed_count;
    unsigned throttle_ms;     /* delay per served chunk, tests only */
    /* How often the shared folders are scanned again for games added, changed or taken away; 0 never. A game a
     * rescan finds is shared once a second rescan finds it unchanged, so one still being copied in isn't. */
    unsigned rescan_ms;
    uint16_t isvr_port;       /* Net Disc (lgs_isvr.h): the share's ISOs over NetISO's protocol; 0 disables */
} lgs_node_config;

void lgs_node_config_defaults(lgs_node_config *cfg);

/* Scans the share and opens the sockets. NULL on failure (logged), or when stop_fn asked for a stop during the scan. */
lgs_node *lgs_node_create(const lgs_node_config *cfg);
/* Scans the share only, no sockets: for listing games. */
lgs_node *lgs_node_create_offline(const lgs_node_config *cfg);
/* Runs timers and handles whatever I/O is ready, waiting at most max_wait_ms. */
void lgs_node_step(lgs_node *node, unsigned max_wait_ms);
/* Announces BYE, closes everything and frees the node. */
void lgs_node_destroy(lgs_node *node);

/* 0 = started (looking for consoles that share it until one is found), 1 = queued behind the download running, -1 =
 * it's running or queued already, or the queue is full. A download whose partial folder a stopped one left carries
 * on from where that got to. */
int lgs_node_start_download(lgs_node *node, const uint8_t *id);
/* The downloads waiting their turn into out, at most cap of them: how many. */
size_t lgs_node_queue(const lgs_node *node, lgs_queued *out, size_t cap);
/* A waiting download taken out of the queue: 0 when it was there. */
int lgs_node_unqueue(lgs_node *node, const uint8_t *id);
/* How many other consoles are seen on the network. */
size_t lgs_node_peer_count(const lgs_node *node);
/* The shared folders scanned again now, as POST /api/rescan does: every game found is shared, those whose files are as
 * they were keeping their ids, so only new or changed games are read. */
void lgs_node_rescan(lgs_node *node);
/* 1 while a download is searching, receiving or verifying. */
int lgs_node_busy(const lgs_node *node);
/* The download, as /api/download has it: its strings point into the node until its next step, and the path into
 * path_buf (cap bytes). */
void lgs_node_download(lgs_node *node, lgs_dl_status *status, char *path_buf, size_t cap);
/* Stops the download and deletes what had come, as /api/download/cancel does; the next waiting starts. (The node's
 * end stops a download too, keeping what had come for the next run to carry on from.) */
void lgs_node_cancel_download(lgs_node *node);
/* Shared games: 0..count-1, NULL past the end. */
const lgs_game *lgs_node_local_game(const lgs_node *node, size_t index);

/* A game on the network: the other consoles' games, one row per game however many share it. */
typedef struct {
    lgs_game game;
    /* How many consoles share it, and whether this one has it too. */
    uint32_t seeders;
    int local;
} lgs_net_game;

/* The network's games this node is offered (lgs_game_for) into out, at most cap of them, in the order they were first
 * seen: how many. */
size_t lgs_node_network(const lgs_node *node, lgs_net_game *out, size_t cap);
/* Goes up with each cover another console has sent, written to the covers folder. */
uint32_t lgs_node_covers_received(const lgs_node *node);

/* printf-style logging through lgs_plat_log. */
void lgs_logf(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

#endif
