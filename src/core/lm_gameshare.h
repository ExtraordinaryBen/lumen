#ifndef LM_GAMESHARE_H
#define LM_GAMESHARE_H

#include <stddef.h>
#include <stdint.h>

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
	/* How the other consoles see this one; empty for "Xbox 360 (<the address's last number>)". */
	char name[32];
	/* Where downloaded folder games go; empty for the first game folder that's there. Every game folder is shared,
	 * and downloaded content packages go to the console's Content\0000000000000000. */
	char folder[LM_PATH_BYTES];
	/* Discovery on port, transfers on port + 1, the control API on port + 2 (loopback only). */
	uint16_t port;
	/* Where announcements go: the LAN's broadcast address unless set. */
	uint32_t broadcast;
	/* Net Disc: the shared folder's ISOs served to consoles' virtual disc drives, over NetISO's protocol on tcp 4323,
	 * while Lumen runs (src/gameshare/ags_isvr.h). On unless gameshare_netdisc = no; gameshare_netdisc_port moves it,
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
 * folder, as the library finds them, by the library's names. NULL when it couldn't start. */
lm_gameshare *lm_gameshare_start(const lm_gameshare_config *config, const lm_library *library, const char *base);
/* The library's names taken again, after a scan or a title renamed, for the games the node shares from then on (at a
 * rescan of its games, or its next start). */
void lm_gameshare_set_names(lm_gameshare *share, const lm_library *library);
/* Tells the other consoles this one is going, stops the node and waits for its thread. A download stops. */
void lm_gameshare_stop(lm_gameshare *share);

/* 1 while a download is searching, receiving or verifying. */
int lm_gameshare_busy(lm_gameshare *share);

typedef struct lm_gameshare_status {
	/* 1 once the node runs; until then state says why not. */
	int running;
	char state[64];
	char name[32];
	char folder[LM_PATH_BYTES];
	/* The control API's address, http://127.0.0.1:<port + 2>. */
	char api[64];
} lm_gameshare_status;

void lm_gameshare_status_get(lm_gameshare *share, lm_gameshare_status *status);

#endif
