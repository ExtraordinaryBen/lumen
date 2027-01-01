#ifndef LM_GAMESHARE_H
#define LM_GAMESHARE_H

#include <stddef.h>
#include <stdint.h>

#include "lm_db.h"
#include "lm_library.h"

/* Game Share: sharing games with the other consoles on the LAN running Lumen, and downloading theirs
 * (docs/GAMESHARE.md). The node (src/gameshare) runs on a thread of its own while Lumen runs, and only then: starting a
 * game ends it, so nothing is shared during play. The gameshare plugin is its UI, through the node's control API on
 * loopback (docs/gameshare/API.md). */

enum {
	LM_GAMESHARE_PORT = 49700,
	LM_GAMESHARE_MAX_PEERS = 8,
};

/* lumen.ini's gameshare_* lines. The on/off setting is the "gameshare" one (lm_settings.h). */
typedef struct lm_gameshare_config {
	/* How the other consoles see this one; empty for "Xbox 360 (<the address's last number>)", or "Xbox (...)". */
	char name[32];
	/* Where downloaded folder games go; empty for the first game folder that's there. Every game folder is shared,
	 * and downloaded content packages go to the console's Content\0000000000000000. */
	char folder[LM_PATH_BYTES];
	/* Discovery on port, transfers on port + 1, the control API on port + 2 (loopback only). */
	uint16_t port;
	/* Where announcements go: the LAN's broadcast address unless set. */
	uint32_t broadcast;
	/* Net Disc: the shared folder's ISOs served to consoles' virtual disc drives, over NetISO's protocol on tcp 4323,
	 * while Lumen runs (src/gameshare/lgs_isvr.h). On unless gameshare_netdisc = no; gameshare_netdisc_port moves it,
	 * though consoles' drives ask on 4323. */
	int netdisc;
	uint16_t netdisc_port;
	/* Consoles announced to directly as well, for a LAN that drops broadcasts: address and discovery port. */
	uint32_t peers[LM_GAMESHARE_MAX_PEERS];
	uint16_t peer_ports[LM_GAMESHARE_MAX_PEERS];
	size_t peer_count;
} lm_gameshare_config;

typedef struct lm_gameshare lm_gameshare;

void lm_gameshare_config_init(lm_gameshare_config *config);
/* A lumen.ini line: 1 when key is one of Game Share's (gameshare_name, _folder, _port, _broadcast, _peer,
 * _netdisc). */
int lm_gameshare_read(lm_gameshare_config *config, const char *key, const char *value);

/* Starts the node's thread, sharing the games in the library's folders (base when it has none) and in the config's
 * folder, as the library finds them, by the library's names, with the ids kept from an earlier run (known, from
 * lumen.db) for games whose files are as they were; and carrying on with the downloads an earlier run had still to do
 * (queue, from lumen.db), in turn. NULL when it couldn't start. */
lm_gameshare *lm_gameshare_start(const lm_gameshare_config *config, const lm_library *library, const char *base,
	const lm_shared_id *known, size_t known_count, const lm_download *queue, size_t queue_count);
/* The games' ids from the node's last scan, malloc'd into *ids, once each time there's a new one: 1 then, for the
 * dashboard to keep in lumen.db. */
int lm_gameshare_take_ids(lm_gameshare *share, lm_shared_id **ids, size_t *count);
/* The downloads still to do, the one running first, malloc'd into *downloads, once each time they change: 1 then, for
 * the dashboard to keep in lumen.db. */
int lm_gameshare_take_downloads(lm_gameshare *share, lm_download **downloads, size_t *count);
/* The library's names taken again, after a scan or a title renamed, and the node's folders scanned again, so it
 * shares what the library has now, by its names (reading only the games new since: the others keep their ids). */
void lm_gameshare_set_names(lm_gameshare *share, const lm_library *library);
/* Tells the other consoles this one is going, stops the node and waits for its thread. A download stops, keeping what
 * had come to carry on from next time. When the downloads still to do changed since last taken, they're malloc'd into
 * *downloads for the dashboard to keep, and it returns 1; 0 when they didn't. */
int lm_gameshare_stop(lm_gameshare *share, lm_download **downloads, size_t *count);

/* 1 while a download is searching, receiving or verifying. */
int lm_gameshare_busy(lm_gameshare *share);

typedef struct lm_gameshare_status {
	/* 1 once the node runs; until then state says why not. scanning is 1 while it looks through the game folders for
	 * what to share, which takes a while for games it hasn't kept an id for. */
	int running;
	int scanning;
	char state[64];
	char name[32];
	char folder[LM_PATH_BYTES];
	/* The control API's address, http://127.0.0.1:<port + 2>. */
	char api[64];
	/* How many other consoles it sees. */
	unsigned peers;
} lm_gameshare_status;

void lm_gameshare_status_get(lm_gameshare *share, lm_gameshare_status *status);

/* The download, as the node had it after its last step. */
typedef struct lm_gameshare_download {
	/* 1 while it's looking for consoles, receiving, or checking what came; then state says which. */
	int active;
	/* "idle", "searching", "downloading", "verifying", "done" or "failed", as docs/gameshare/API.md has them. */
	char state[16];
	char title[64];
	uint64_t size;
	uint64_t received;
	/* Bytes a second. */
	uint64_t rate;
	uint32_t seeders;
	char error[128];
	/* The game's content ID, all zeros with none. */
	uint8_t id[16];
	/* Where a finished download went: a folder game's folder, or a package's <title ID>\<type> folder. */
	char path[LM_PATH_BYTES];
} lm_gameshare_download;

/* The download as it was after the node's last step; idle when there's no node. */
void lm_gameshare_download_get(lm_gameshare *share, lm_gameshare_download *download);
/* The last download to end, done or failed, into *download: goes up with each, so none is missed when the next
 * waiting starts at once. 0 before any has. */
uint32_t lm_gameshare_finished(lm_gameshare *share, lm_gameshare_download *download);
/* Stops the download at the node's next step, deleting what had come; the next waiting starts. */
void lm_gameshare_cancel(lm_gameshare *share);
/* Starts downloading the game with content ID id at the node's next step, or queues it behind the download running. */
void lm_gameshare_request(lm_gameshare *share, const uint8_t id[16]);
/* Takes a waiting download out of the queue at the node's next step. */
void lm_gameshare_unqueue(lm_gameshare *share, const uint8_t id[16]);
/* Goes up when the downloads waiting change. */
uint32_t lm_gameshare_queue_version(lm_gameshare *share);
/* The downloads waiting, in turn, malloc'd into *waiting (free it), *count of them; 0 and NULL with none. */
void lm_gameshare_queue_get(lm_gameshare *share, lm_download **waiting, size_t *count);

/* What the console is called in Game Share's name for it: "Xbox 360", or "Xbox" on the original. */
const char *lm_gameshare_console(void);

/* A game on the network, as the node had it at its last look (once a second). */
typedef struct lm_netgame {
	uint8_t id[16];
	char title[64];
	uint64_t size;
	/* 0 when it isn't known; and the package's content type, 0 for a folder game. */
	uint32_t title_id;
	uint32_t content_type;
	/* A folder game holding a default.xbe: an original Xbox game. */
	int xbe;
	/* How many consoles share it, and whether this console has it too. */
	uint32_t seeders;
	int local;
} lm_netgame;

/* Goes up with each cover another console has sent into Lumen's covers folder. */
uint32_t lm_gameshare_covers(lm_gameshare *share);
/* Goes up when the network's games change. */
uint32_t lm_gameshare_network_version(lm_gameshare *share);
/* The network's games, malloc'd into *games (free it), *count of them; 0 and NULL with none. */
void lm_gameshare_network_get(lm_gameshare *share, lm_netgame **games, size_t *count);
/* Where a game downloads to, a content package (into the console's content folder) or a folder game (into the
 * download folder), into path. */
void lm_gameshare_destination(lm_gameshare *share, int package, char *path, size_t path_bytes);

#endif
