#include "lm_gameshare.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>

#include "../gameshare/lgs_isvr.h"
#include "../gameshare/lgs_node.h"
#include "lm_platform.h"
#include "lm_stfs.h"

enum {
	/* The node waits this long at most for its sockets each step, so a stop is seen within it. */
	STEP_MS = 100,
	/* How often the network's games are copied for the dashboard. */
	NETWORK_EVERY_MS = 1000,
	/* Between tries at opening the node's ports, and at finding the console's address. */
	RETRY_MS = 10000,
	ADDRESS_EVERY_MS = 500,
	/* Starts and queued downloads taken out, asked for between the node's steps. */
	ASKS = 16,
};

/* A game's name in the library, by its file: a folder game's default.xex or default.xbe, or a package. */
typedef struct game_name {
	char *path;
	char *name;
	uint32_t title_id;
} game_name;

/* A download asked for, or a waiting one taken out of the queue. */
typedef struct game_ask {
	uint8_t id[16];
	int unqueue;
} game_ask;

struct lm_gameshare {
	lgs_node_config config;
	/* The library's names, sorted by path: a copy, so the node's thread never reads the library the dashboard changes.
	 * Under lock. */
	game_name *names;
	size_t name_count;
	/* The download after the node's last step, the last to end and how many have, and a stop, starts and queued
	 * downloads taken out asked for by the dashboard. Under lock. */
	lm_gameshare_download download;
	lm_gameshare_download finished;
	uint32_t finished_count;
	int cancel;
	game_ask asks[ASKS];
	size_t ask_count;
	/* The library's games changed: the node scans its folders again. */
	int rescan;
	/* The downloads to carry on with, as the node takes them; those still to do as the node last said, until the
	 * dashboard takes them (ready); and those waiting, for the dashboard to show, and their version. Under lock. */
	lgs_queued *queue;
	lm_download *downloads;
	size_t download_count;
	int downloads_ready;
	lm_download *waiting;
	size_t waiting_count;
	uint32_t waiting_version;
	unsigned peers;
	/* The network's games at the node's last look, and their version. Under lock. */
	lm_netgame *network;
	size_t network_count;
	uint32_t network_version;
	unsigned network_peers;
	/* Covers the node has had from other consoles. Under lock. */
	uint32_t covers;
	/* The ids given at the start, as the node takes them; and the last scan's, until the dashboard takes them (ready).
	 * scanned under lock. */
	lgs_known_game *known;
	lm_shared_id *scanned;
	size_t scanned_count;
	int scanned_ready;
	int scanning;
	pthread_t thread;
	pthread_mutex_t lock;
	pthread_cond_t wake;
	/* Under lock. */
	int stop;
	int running;
	int busy;
	char state[64];
};

/* lgs_plat.h's, for the node: its lines in Lumen's log. Notifications are the gameshare plugin's, so the node's are
 * only logged. */
void lgs_plat_log(const char *line)
{
	lm_log("gameshare: %s", line);
}

void lgs_plat_notify(const char *text)
{
	lm_log("gameshare: %s", text);
}

void lm_gameshare_config_init(lm_gameshare_config *config)
{
	memset(config, 0, sizeof *config);
	config->port = LM_GAMESHARE_PORT;
	config->netdisc = 1;
	config->netdisc_port = LGS_ISVR_PORT;
}

/* "a.b.c.d", or "a.b.c.d:port" when port isn't NULL; 0 when it is one. */
static int parse_address(const char *text, uint32_t *address, uint16_t *port)
{
	unsigned a, b, c, d, p = 0;
	char end;
	const int n = sscanf(text, "%u.%u.%u.%u:%u%c", &a, &b, &c, &d, &p, &end);
	if ((n != 4 && (n != 5 || port == NULL)) || a > 255 || b > 255 || c > 255 || d > 255 || p > 65535)
		return -1;
	if (n == 4 && strspn(text, "0123456789.") != strlen(text))
		return -1;
	*address = (uint32_t)a << 24 | (uint32_t)b << 16 | (uint32_t)c << 8 | d;
	if (port)
		*port = (uint16_t)p;
	return 0;
}

int lm_gameshare_read(lm_gameshare_config *config, const char *key, const char *value)
{
	if (strcmp(key, "gameshare_name") == 0) {
		snprintf(config->name, sizeof config->name, "%s", value);
	} else if (strcmp(key, "gameshare_folder") == 0) {
		snprintf(config->folder, sizeof config->folder, "%s", value);
	} else if (strcmp(key, "gameshare_port") == 0) {
		const long port = strtol(value, NULL, 10);
		if (port > 0 && port < 65534)
			config->port = (uint16_t)port;
		else
			lm_log("config: gameshare_port = %s isn't a port; using %d", value, LM_GAMESHARE_PORT);
	} else if (strcmp(key, "gameshare_broadcast") == 0) {
		if (parse_address(value, &config->broadcast, NULL) != 0)
			lm_log("config: gameshare_broadcast = %s isn't an address", value);
	} else if (strcmp(key, "gameshare_netdisc") == 0) {
		if (strcmp(value, "yes") == 0 || strcmp(value, "no") == 0)
			config->netdisc = strcmp(value, "yes") == 0;
		else
			lm_log("config: gameshare_netdisc = %s isn't yes or no; using yes", value);
	} else if (strcmp(key, "gameshare_netdisc_port") == 0) {
		const long port = strtol(value, NULL, 10);
		if (port > 0 && port < 65536)
			config->netdisc_port = (uint16_t)port;
		else
			lm_log("config: gameshare_netdisc_port = %s isn't a port; using %d", value, LGS_ISVR_PORT);
	} else if (strcmp(key, "gameshare_peer") == 0) {
		if (config->peer_count == LM_GAMESHARE_MAX_PEERS)
			lm_log("config: too many gameshare_peer lines, %s left out", value);
		else if (parse_address(value, &config->peers[config->peer_count], &config->peer_ports[config->peer_count]) != 0)
			lm_log("config: gameshare_peer = %s isn't an address, or an address and a port", value);
		else
			config->peer_count++;
	} else {
		return 0;
	}
	return 1;
}

static void set_state(lm_gameshare *share, int running, const char *state)
{
	pthread_mutex_lock(&share->lock);
	share->running = running;
	snprintf(share->state, sizeof share->state, "%s", state);
	pthread_mutex_unlock(&share->lock);
}

/* Waits ms, or less when told to stop; 1 when told to stop. */
static int wait_or_stop(lm_gameshare *share, unsigned ms)
{
	struct timespec until;
	clock_gettime(CLOCK_REALTIME, &until);
	until.tv_sec += (time_t)(ms / 1000);
	until.tv_nsec += (long)(ms % 1000) * 1000000L;
	if (until.tv_nsec >= 1000000000L) {
		until.tv_sec++;
		until.tv_nsec -= 1000000000L;
	}
	pthread_mutex_lock(&share->lock);
	while (!share->stop && pthread_cond_timedwait(&share->wake, &share->lock, &until) == 0) {
	}
	const int stop = share->stop;
	pthread_mutex_unlock(&share->lock);
	return stop;
}

static int stopping(lm_gameshare *share)
{
	pthread_mutex_lock(&share->lock);
	const int stop = share->stop;
	pthread_mutex_unlock(&share->lock);
	return stop;
}

/* For the node: a finished scan's games and their ids, for the dashboard to keep. */
static void games_scanned(void *ctx, const lgs_known_game *games, size_t count)
{
	lm_gameshare *share = ctx;
	lm_shared_id *ids = count ? calloc(count, sizeof *ids) : NULL;
	if (count && ids == NULL)
		return;
	for (size_t i = 0; i < count; i++) {
		snprintf(ids[i].dir, sizeof ids[i].dir, "%s", games[i].dir);
		snprintf(ids[i].start, sizeof ids[i].start, "%s", games[i].start);
		memcpy(ids[i].stamp, games[i].stamp, sizeof ids[i].stamp);
		memcpy(ids[i].id, games[i].id, sizeof ids[i].id);
	}
	pthread_mutex_lock(&share->lock);
	free(share->scanned);
	share->scanned = ids;
	share->scanned_count = count;
	share->scanned_ready = 1;
	pthread_mutex_unlock(&share->lock);
}

int lm_gameshare_take_ids(lm_gameshare *share, lm_shared_id **ids, size_t *count)
{
	*ids = NULL;
	*count = 0;
	if (share == NULL)
		return 0;
	pthread_mutex_lock(&share->lock);
	const int ready = share->scanned_ready;
	if (ready) {
		*ids = share->scanned;
		*count = share->scanned_count;
		share->scanned = NULL;
		share->scanned_count = 0;
		share->scanned_ready = 0;
	}
	pthread_mutex_unlock(&share->lock);
	return ready;
}

static void to_download(lm_download *out, const lgs_queued *in)
{
	memcpy(out->id, in->id, sizeof out->id);
	snprintf(out->title, sizeof out->title, "%s", in->title);
	out->size = in->size;
}

/* For the node: the downloads still to do, for the dashboard to keep in lumen.db and show. */
static void queue_changed(void *ctx, const lgs_queued *running, const lgs_queued *waiting, size_t count)
{
	lm_gameshare *share = ctx;
	if (count > LGS_NODE_MAX_QUEUE)
		count = LGS_NODE_MAX_QUEUE;
	const size_t total = count + (running != NULL);
	lm_download *all = total ? calloc(total, sizeof *all) : NULL;
	lm_download *rest = count ? calloc(count, sizeof *rest) : NULL;
	if ((total && all == NULL) || (count && rest == NULL)) {
		free(all);
		free(rest);
		return;
	}
	size_t n = 0;
	if (running)
		to_download(&all[n++], running);
	for (size_t i = 0; i < count; i++) {
		to_download(&all[n++], &waiting[i]);
		to_download(&rest[i], &waiting[i]);
	}
	pthread_mutex_lock(&share->lock);
	free(share->downloads);
	share->downloads = all;
	share->download_count = total;
	share->downloads_ready = 1;
	free(share->waiting);
	share->waiting = rest;
	share->waiting_count = count;
	share->waiting_version++;
	pthread_mutex_unlock(&share->lock);
}

int lm_gameshare_take_downloads(lm_gameshare *share, lm_download **downloads, size_t *count)
{
	*downloads = NULL;
	*count = 0;
	if (share == NULL)
		return 0;
	pthread_mutex_lock(&share->lock);
	const int ready = share->downloads_ready;
	if (ready) {
		*downloads = share->downloads;
		*count = share->download_count;
		share->downloads = NULL;
		share->download_count = 0;
		share->downloads_ready = 0;
	}
	pthread_mutex_unlock(&share->lock);
	return ready;
}

static void set_scanning(lm_gameshare *share, int scanning)
{
	pthread_mutex_lock(&share->lock);
	share->scanning = scanning;
	pthread_mutex_unlock(&share->lock);
}

/* For the node: stop its scan when Lumen is stopping it (a launch waits for the stop). */
static int stop_wanted(void *ctx)
{
	return stopping(ctx);
}

/* The network's games copied for the dashboard, its version moved on when they changed. */
static void copy_network(lm_gameshare *share, lgs_node *node, lgs_net_game *scratch, size_t cap)
{
	if (scratch == NULL)
		return;
	const size_t count = lgs_node_network(node, scratch, cap);
	lm_netgame *games = count ? calloc(count, sizeof *games) : NULL;
	if (count && games == NULL)
		return;
	for (size_t i = 0; i < count; i++) {
		memcpy(games[i].id, scratch[i].game.id, sizeof games[i].id);
		snprintf(games[i].title, sizeof games[i].title, "%s", scratch[i].game.title);
		games[i].size = scratch[i].game.size;
		games[i].title_id = scratch[i].game.title_id;
		games[i].content_type = scratch[i].game.content_type;
		games[i].xbe = (scratch[i].game.flags & LGS_GAME_XBE) != 0;
		games[i].seeders = scratch[i].seeders;
		games[i].local = scratch[i].local;
	}
	const unsigned peers = (unsigned)lgs_node_peer_count(node);
	pthread_mutex_lock(&share->lock);
	/* The consoles seen changing count too: On the network says when there are none. */
	const int same = count == share->network_count && peers == share->network_peers &&
		(count == 0 || memcmp(games, share->network, count * sizeof *games) == 0);
	lm_netgame *old = share->network;
	share->network_peers = peers;
	if (!same) {
		share->network = games;
		share->network_count = count;
		share->network_version++;
	}
	pthread_mutex_unlock(&share->lock);
	free(same ? games : old);
}

static void *run(void *arg)
{
	lm_gameshare *share = arg;
	/* For the node to list the network's games into, once a second. */
	const size_t scratch_cap = (size_t)LGS_MAX_PEERS * LGS_MAX_GAMES;
	lgs_net_game *scratch = malloc(scratch_cap * sizeof *scratch);
	/* The console's network comes up after Lumen starts; a PC's is up, or loopback will do. */
	char address[64] = "";
	while (lm_address(address, sizeof address) != 0) {
		if (strcmp(lm_platform_name, "host") == 0) {
			address[0] = '\0';
			break;
		}
		set_state(share, 0, "waiting for the network");
		if (wait_or_stop(share, ADDRESS_EVERY_MS)) {
			free(scratch);
			return NULL;
		}
	}
	pthread_mutex_lock(&share->lock);
	if (share->config.name[0] == '\0') {
		const char *last = strrchr(address, '.');
		if (last)
			snprintf(share->config.name, sizeof share->config.name, "%s (%s)", lm_gameshare_console(), last + 1);
		else
			snprintf(share->config.name, sizeof share->config.name, "%s", lm_gameshare_console());
	}
	pthread_mutex_unlock(&share->lock);
	lm_log("gameshare: sharing %u game folder(s) as %s; downloads to %s%s%s", (unsigned)share->config.folder_count,
		share->config.name, share->config.share, share->config.content[0] ? ", packages to " : "", share->config.content);
	while (!stopping(share)) {
		set_scanning(share, 1);
		lgs_node *node = lgs_node_create(&share->config);
		if (node == NULL)
			set_scanning(share, 0);
		if (node == NULL && stopping(share))
			break;
		if (node == NULL) {
			set_state(share, 0, "its ports wouldn't open; trying again");
			if (wait_or_stop(share, RETRY_MS))
				break;
			continue;
		}
		set_state(share, 1, "running");
		set_scanning(share, 0);
		uint64_t next_network = 0;
		int seen_end = 0;
		game_ask asks[ASKS];
		while (!stopping(share)) {
			lgs_node_step(node, STEP_MS);
			const int busy = lgs_node_busy(node);
			lgs_dl_status status;
			char path[LGS_PATH_CAP];
			lgs_node_download(node, &status, path, sizeof path);
			pthread_mutex_lock(&share->lock);
			share->busy = busy;
			lm_gameshare_download *d = &share->download;
			d->active = busy;
			snprintf(d->state, sizeof d->state, "%s", status.state ? status.state : "idle");
			snprintf(d->title, sizeof d->title, "%s", status.title ? status.title : "");
			d->size = status.size;
			d->received = status.received;
			d->rate = status.rate;
			d->seeders = status.seeders;
			snprintf(d->error, sizeof d->error, "%s", status.error ? status.error : "");
			snprintf(d->path, sizeof d->path, "%s", status.path ? status.path : "");
			if (status.id)
				memcpy(d->id, status.id, sizeof d->id);
			else
				memset(d->id, 0, sizeof d->id);
			/* A download's end, kept until the next's: the node starts the next waiting a step after one ends. */
			const int ended = strcmp(d->state, "done") == 0 || strcmp(d->state, "failed") == 0;
			if (ended && !seen_end) {
				share->finished = *d;
				share->finished_count++;
			}
			seen_end = ended;
			const int cancel = share->cancel, rescan = share->rescan;
			const size_t ask_count = share->ask_count;
			memcpy(asks, share->asks, ask_count * sizeof asks[0]);
			share->cancel = share->rescan = 0;
			share->ask_count = 0;
			share->covers = lgs_node_covers_received(node);
			share->peers = (unsigned)lgs_node_peer_count(node);
			pthread_mutex_unlock(&share->lock);
			if (cancel)
				lgs_node_cancel_download(node);
			for (size_t i = 0; i < ask_count; i++) {
				if (asks[i].unqueue)
					lgs_node_unqueue(node, asks[i].id);
				else if (lgs_node_start_download(node, asks[i].id) < 0)
					lm_log("gameshare: that game is downloading or queued already, or the queue is full");
			}
			if (rescan)
				lgs_node_rescan(node);
			if (lm_now_ms() >= next_network) {
				next_network = lm_now_ms() + NETWORK_EVERY_MS;
				copy_network(share, node, scratch, scratch_cap);
			}
		}
		lgs_node_destroy(node);
	}
	set_state(share, 0, "stopped");
	free(scratch);
	return NULL;
}

static int by_path(const void *a, const void *b)
{
	return strcmp(((const game_name *)a)->path, ((const game_name *)b)->path);
}

static void free_names(game_name *names, size_t count)
{
	for (size_t i = 0; i < count; i++) {
		free(names[i].path);
		free(names[i].name);
	}
	free(names);
}

const char *lm_gameshare_console(void)
{
	return strcmp(lm_platform_name, "xbox") == 0 ? "Xbox" : "Xbox 360";
}

/* The library's names copied, sorted by path; *count 0 and NULL when there are none or there's no memory. */
static game_name *copy_names(const lm_library *library, size_t *count)
{
	*count = 0;
	game_name *names = library->count ? calloc(library->count, sizeof *names) : NULL;
	if (names == NULL)
		return NULL;
	for (size_t i = 0; i < library->count; i++) {
		const lm_game *game = &library->games[i];
		if (game->kind == LM_GAME_DISC || !game->name[0])
			continue;
		names[*count].path = strdup(game->path);
		names[*count].name = strdup(game->name);
		names[*count].title_id = game->title_id;
		if (names[*count].path == NULL || names[*count].name == NULL) {
			free(names[*count].path);
			free(names[*count].name);
			continue;
		}
		(*count)++;
	}
	qsort(names, *count, sizeof *names, by_path);
	return names;
}

void lm_gameshare_set_names(lm_gameshare *share, const lm_library *library)
{
	if (share == NULL)
		return;
	size_t count;
	game_name *names = copy_names(library, &count);
	pthread_mutex_lock(&share->lock);
	game_name *old = share->names;
	const size_t old_count = share->name_count;
	share->names = names;
	share->name_count = count;
	/* Games found or gone, or renamed: shared as the library has them now, which costs reading only games new since. */
	share->rescan = 1;
	pthread_mutex_unlock(&share->lock);
	free_names(old, old_count);
}

/* For the node: a game's name as the library has it, and whether a package is a game. A package the library doesn't
 * know (one added since its scan) is named, and taken for a game or not, by its header. */
static int game_title(void *ctx, const char *path, char *title, size_t cap, uint32_t *title_id)
{
	lm_gameshare *share = ctx;
	const game_name key = { (char *)path, NULL, 0 };
	pthread_mutex_lock(&share->lock);
	const game_name *known = share->name_count ? bsearch(&key, share->names, share->name_count, sizeof key, by_path) : NULL;
	if (known) {
		snprintf(title, cap, "%s", known->name);
		*title_id = known->title_id;
	}
	pthread_mutex_unlock(&share->lock);
	const size_t length = strlen(path);
	if (known || (length >= 11 && (strcasecmp(path + length - 11, "default.xex") == 0 ||
			strcasecmp(path + length - 11, "default.xbe") == 0)))
		return 1;
	lm_stfs_info info;
	char error[128];
	const int game = lm_stfs_read(path, &info, error, sizeof error) == 0 && lm_stfs_is_game(info.content_type);
	if (game) {
		snprintf(title, cap, "%s", info.name);
		*title_id = info.title_id;
	}
	lm_stfs_info_free(&info);
	return game;
}

static int is_folder(const char *path)
{
	struct stat info;
	return stat(path, &info) == 0 && S_ISDIR(info.st_mode);
}

lm_gameshare *lm_gameshare_start(const lm_gameshare_config *config, const lm_library *library, const char *base,
	const lm_shared_id *known, size_t known_count, const lm_download *queue, size_t queue_count)
{
	lm_gameshare *share = calloc(1, sizeof *share);
	if (share == NULL)
		return NULL;
	/* The downloads still to do, as the node takes them, copying them when it's made. */
	if (queue_count && (share->queue = calloc(queue_count, sizeof *share->queue)) != NULL) {
		for (size_t i = 0; i < queue_count; i++) {
			memcpy(share->queue[i].id, queue[i].id, sizeof share->queue[i].id);
			snprintf(share->queue[i].title, sizeof share->queue[i].title, "%s", queue[i].title);
			share->queue[i].size = queue[i].size;
		}
	}
	/* The ids from an earlier run, as the node takes them; it copies them when it's made, on its thread. */
	if (known_count && (share->known = calloc(known_count, sizeof *share->known)) != NULL) {
		for (size_t i = 0; i < known_count; i++) {
			snprintf(share->known[i].dir, sizeof share->known[i].dir, "%s", known[i].dir);
			snprintf(share->known[i].start, sizeof share->known[i].start, "%s", known[i].start);
			memcpy(share->known[i].stamp, known[i].stamp, sizeof share->known[i].stamp);
			memcpy(share->known[i].id, known[i].id, sizeof share->known[i].id);
		}
	}
	const char (*folders)[LM_PATH_BYTES] = library->root_count ? library->roots : (const char (*)[LM_PATH_BYTES])base;
	const size_t count = library->root_count ? library->root_count : 1;
	share->names = copy_names(library, &share->name_count);
	lgs_node_config *node = &share->config;
	lgs_node_config_defaults(node);
	snprintf(node->name, sizeof node->name, "%s", config->name);
	/* Folder games are downloaded to the config's folder, or the first game folder that's there (the first made, when
	 * none is). */
	const char *download = config->folder;
	for (size_t i = 0; i < count && !download[0]; i++)
		if (is_folder(folders[i]))
			download = folders[i];
	if (!download[0])
		download = count ? folders[0] : ".";
	snprintf(node->share, sizeof node->share, "%s", download);
	/* Every game folder that's there is shared too, and content packages go where the console keeps them. */
	for (size_t i = 0; i < count && node->folder_count < LGS_NODE_MAX_FOLDERS; i++)
		if (is_folder(folders[i]))
			snprintf(node->folders[node->folder_count++], sizeof node->folders[0], "%s", folders[i]);
	node->system = strcmp(lm_platform_name, "xbox360") == 0 ? LGS_SYSTEM_XBOX360 :
		strcmp(lm_platform_name, "xbox") == 0 ? LGS_SYSTEM_XBOX : LGS_SYSTEM_PC;
	if (strcmp(lm_platform_name, "xbox360") == 0)
		snprintf(node->content, sizeof node->content, "%s", "hdd:\\Content\\0000000000000000");
	node->title_fn = game_title;
	/* The covers folder the covers plugin fills and the shell shows covers from, shared with the other consoles. */
	lm_path_join(node->covers, sizeof node->covers, base, "covers");
	node->title_ctx = share;
	node->stop_fn = stop_wanted;
	node->stop_ctx = share;
	node->scanned_fn = games_scanned;
	node->scanned_ctx = share;
	if (share->known) {
		node->known = share->known;
		node->known_count = known_count;
	}
	if (share->queue) {
		node->queue = share->queue;
		node->queue_count = queue_count;
	}
	node->queue_fn = queue_changed;
	node->queue_ctx = share;
	node->udp_port = config->port;
	node->tcp_port = (uint16_t)(config->port + 1);
	node->http_port = (uint16_t)(config->port + 2);
	if (config->broadcast)
		node->broadcast = config->broadcast;
	node->isvr_port = config->netdisc ? config->netdisc_port : 0;
	for (size_t i = 0; i < config->peer_count && i < LGS_NODE_MAX_SEEDS; i++) {
		node->seeds[i].ipv4 = config->peers[i];
		node->seeds[i].port = config->peer_ports[i] ? config->peer_ports[i] : config->port;
		node->seed_count++;
	}
	/* The folder made if it isn't there; its parent has to be. */
	mkdir(node->share, 0755);
	snprintf(share->state, sizeof share->state, "starting");
	pthread_mutex_init(&share->lock, NULL);
	pthread_cond_init(&share->wake, NULL);
	if (pthread_create(&share->thread, NULL, run, share) != 0) {
		lm_log("gameshare: its thread didn't start");
		pthread_cond_destroy(&share->wake);
		pthread_mutex_destroy(&share->lock);
		free_names(share->names, share->name_count);
		free(share->known);
		free(share->queue);
		free(share);
		return NULL;
	}
	return share;
}

int lm_gameshare_stop(lm_gameshare *share, lm_download **downloads, size_t *count)
{
	*downloads = NULL;
	*count = 0;
	if (share == NULL)
		return 0;
	const uint64_t start = lm_now_ms();
	pthread_mutex_lock(&share->lock);
	share->stop = 1;
	pthread_cond_signal(&share->wake);
	pthread_mutex_unlock(&share->lock);
	pthread_join(share->thread, NULL);
	pthread_cond_destroy(&share->wake);
	pthread_mutex_destroy(&share->lock);
	lm_log("gameshare: stopped in %u ms", (unsigned)(lm_now_ms() - start));
	/* The node's last word on them, said as it ended or not yet taken. */
	const int ready = share->downloads_ready;
	if (ready) {
		*downloads = share->downloads;
		*count = share->download_count;
		share->downloads = NULL;
	}
	free_names(share->names, share->name_count);
	free(share->network);
	free(share->known);
	free(share->scanned);
	free(share->queue);
	free(share->downloads);
	free(share->waiting);
	free(share);
	return ready;
}

int lm_gameshare_busy(lm_gameshare *share)
{
	if (share == NULL)
		return 0;
	pthread_mutex_lock(&share->lock);
	const int busy = share->busy;
	pthread_mutex_unlock(&share->lock);
	return busy;
}

void lm_gameshare_download_get(lm_gameshare *share, lm_gameshare_download *download)
{
	memset(download, 0, sizeof *download);
	snprintf(download->state, sizeof download->state, "idle");
	if (share == NULL)
		return;
	pthread_mutex_lock(&share->lock);
	*download = share->download;
	pthread_mutex_unlock(&share->lock);
	if (!download->state[0])
		snprintf(download->state, sizeof download->state, "idle");
}

static void ask(lm_gameshare *share, const uint8_t id[16], int unqueue)
{
	if (share == NULL)
		return;
	pthread_mutex_lock(&share->lock);
	if (share->ask_count < ASKS) {
		memcpy(share->asks[share->ask_count].id, id, sizeof share->asks[0].id);
		share->asks[share->ask_count++].unqueue = unqueue;
	}
	pthread_mutex_unlock(&share->lock);
}

void lm_gameshare_request(lm_gameshare *share, const uint8_t id[16])
{
	ask(share, id, 0);
}

void lm_gameshare_unqueue(lm_gameshare *share, const uint8_t id[16])
{
	ask(share, id, 1);
}

uint32_t lm_gameshare_finished(lm_gameshare *share, lm_gameshare_download *download)
{
	memset(download, 0, sizeof *download);
	if (share == NULL)
		return 0;
	pthread_mutex_lock(&share->lock);
	const uint32_t count = share->finished_count;
	*download = share->finished;
	pthread_mutex_unlock(&share->lock);
	return count;
}

uint32_t lm_gameshare_queue_version(lm_gameshare *share)
{
	if (share == NULL)
		return 0;
	pthread_mutex_lock(&share->lock);
	const uint32_t version = share->waiting_version;
	pthread_mutex_unlock(&share->lock);
	return version;
}

void lm_gameshare_queue_get(lm_gameshare *share, lm_download **waiting, size_t *count)
{
	*waiting = NULL;
	*count = 0;
	if (share == NULL)
		return;
	pthread_mutex_lock(&share->lock);
	if (share->waiting_count && (*waiting = malloc(share->waiting_count * sizeof **waiting)) != NULL) {
		memcpy(*waiting, share->waiting, share->waiting_count * sizeof **waiting);
		*count = share->waiting_count;
	}
	pthread_mutex_unlock(&share->lock);
}

uint32_t lm_gameshare_covers(lm_gameshare *share)
{
	if (share == NULL)
		return 0;
	pthread_mutex_lock(&share->lock);
	const uint32_t covers = share->covers;
	pthread_mutex_unlock(&share->lock);
	return covers;
}

uint32_t lm_gameshare_network_version(lm_gameshare *share)
{
	if (share == NULL)
		return 0;
	pthread_mutex_lock(&share->lock);
	const uint32_t version = share->network_version;
	pthread_mutex_unlock(&share->lock);
	return version;
}

void lm_gameshare_network_get(lm_gameshare *share, lm_netgame **games, size_t *count)
{
	*games = NULL;
	*count = 0;
	if (share == NULL)
		return;
	pthread_mutex_lock(&share->lock);
	if (share->network_count && (*games = malloc(share->network_count * sizeof **games)) != NULL) {
		memcpy(*games, share->network, share->network_count * sizeof **games);
		*count = share->network_count;
	}
	pthread_mutex_unlock(&share->lock);
}

void lm_gameshare_destination(lm_gameshare *share, int package, char *path, size_t path_bytes)
{
	snprintf(path, path_bytes, "%s",
		share == NULL ? "" : package && share->config.content[0] ? share->config.content : share->config.share);
}

void lm_gameshare_cancel(lm_gameshare *share)
{
	if (share == NULL)
		return;
	pthread_mutex_lock(&share->lock);
	share->cancel = 1;
	pthread_mutex_unlock(&share->lock);
}

void lm_gameshare_status_get(lm_gameshare *share, lm_gameshare_status *status)
{
	memset(status, 0, sizeof *status);
	pthread_mutex_lock(&share->lock);
	status->running = share->running;
	status->scanning = share->scanning;
	snprintf(status->state, sizeof status->state, "%s", share->state);
	snprintf(status->name, sizeof status->name, "%s", share->config.name);
	status->peers = share->peers;
	pthread_mutex_unlock(&share->lock);
	snprintf(status->folder, sizeof status->folder, "%s", share->config.share);
	snprintf(status->api, sizeof status->api, "http://127.0.0.1:%u", (unsigned)share->config.http_port);
}
