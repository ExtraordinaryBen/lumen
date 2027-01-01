#include "lm_netgames.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/statvfs.h>

#include "lm_app.h"
#include "lm_games.h"
#include "lm_lua.h"
#include "lm_platform.h"

enum {
	/* How often Game Share's download is looked at for what the screen shows. */
	DOWNLOAD_POLL_MS = 250,
	/* How long Game Share's scan of the game folders runs before a toast says it's starting up. */
	SCAN_TOAST_MS = 1000,
	/* How long a game on the network shows, greyed, after its console stops sharing it. */
	NET_GONE_MS = 60000,
};

static const char DOWNLOAD_TITLE[] = "Download";

/* On the network */

/* Game Share's download, on the games after the disc while it's active. Its progress is the shell's to show, with how
 * many wait their turn behind it. */
void lm_netgames_add_download(lm_app *app, lm_page *page)
{
	char detail[LM_LABEL_BYTES];
	if (app->queue_count)
		snprintf(detail, sizeof detail, "%s \xC2\xB7 %u more waiting", app->download_progress, (unsigned)app->queue_count);
	else
		snprintf(detail, sizeof detail, "%s", app->download_progress);
	lm_page_add(page, app->download.title[0] ? app->download.title : "Download", detail, LM_ACT_DOWNLOAD, -1);
}

/* Where a game is in the queue of downloads waiting, from 0; -1 when it isn't in it. */
static int queued_at(const lm_app *app, const uint8_t id[16])
{
	for (size_t i = 0; i < app->queue_count; i++)
		if (memcmp(app->queue[i].id, id, 16) == 0)
			return (int)i;
	return -1;
}

void lm_netgames_keep_downloads(lm_app *app, const lm_download *downloads, size_t count)
{
	if (app->db && lm_db_set_downloads(app->db, downloads, count) != 0)
		lm_log("db: Game Share's downloads still to do couldn't be saved");
}

/* What a game on the network is, as the games say it. */
static const char *net_kind(const lm_netgame *game)
{
	return game->content_type == 0x00007000 ? "Games on Demand" :
		game->content_type == 0x000D0000    ? "Arcade" :
		game->content_type == 0x00005000 || game->xbe ? "Xbox" :
										"Folder game";
}

/* A game on the network this console has: the same files, the same title, or the one downloading. */
static int net_hidden(const lm_app *app, const lm_app_netgame *net)
{
	if (net->game.local || (app->download.active && memcmp(app->download.id, net->game.id, sizeof net->game.id) == 0))
		return 1;
	if (net->game.title_id)
		for (size_t i = 0; i < app->library.count; i++)
			if (app->library.games[i].title_id == net->game.title_id && app->library.games[i].kind != LM_GAME_DISC)
				return 1;
	return 0;
}

static void net_detail(const lm_app *app, const lm_app_netgame *net, char *out, size_t out_bytes)
{
	char size[32];
	lm_size_text(net->game.size, size, sizeof size);
	if (queued_at(app, net->game.id) >= 0)
		snprintf(out, out_bytes, "%s \xC2\xB7 waiting to download", size);
	else if (net->gone_ms)
		snprintf(out, out_bytes, "%s \xC2\xB7 its console has gone", size);
	else
		snprintf(out, out_bytes, "%s \xC2\xB7 %s \xC2\xB7 %u console%s", size, net_kind(&net->game),
			(unsigned)net->game.seeders, net->game.seeders == 1 ? "" : "s");
}

/* The games page as the games on the network: what other consoles share that this one hasn't got, by title, the
 * download first while one runs; the game selected stays so when it can. */
void lm_netgames_fill(lm_app *app, lm_page *page)
{
	uint8_t was[16];
	int had = 0, was_download = 0;
	if (page->count && page->selected < page->count) {
		const lm_item *item = &page->items[page->selected];
		was_download = item->action == LM_ACT_DOWNLOAD;
		if (item->action == LM_ACT_NETGAME && item->arg >= 0 && (size_t)item->arg < app->net_count) {
			memcpy(was, app->net[item->arg].game.id, sizeof was);
			had = 1;
		}
	}
	lm_page_clear(page);
	snprintf(page->title, sizeof page->title, "%s", lm_games_category_name(LM_CATEGORY_NETWORK));
	size_t select = 0;
	if (app->download.active)
		lm_netgames_add_download(app, page);
	for (size_t i = 0; i < app->net_count; i++) {
		const lm_app_netgame *net = &app->net[i];
		if (net_hidden(app, net))
			continue;
		if (had && memcmp(was, net->game.id, sizeof was) == 0)
			select = page->count;
		char detail[LM_LABEL_BYTES];
		net_detail(app, net, detail, sizeof detail);
		lm_page_add(page, net->game.title, detail, LM_ACT_NETGAME, (int)i);
	}
	if (was_download)
		select = 0;
	page->selected = select;
	lm_gameshare_status status = { 0 };
	if (app->gameshare)
		lm_gameshare_status_get(app->gameshare, &status);
	if (app->gameshare && !status.running)
		snprintf(page->empty, sizeof page->empty, "Game Share is starting up: %s.", status.state);
	else if (app->gameshare && status.peers == 0)
		snprintf(page->empty, sizeof page->empty,
			"No other console can be seen. Game Share finds consoles on this network running Lumen with Game Share on, "
			"and lgsd on a PC. If one is, a firewall may be blocking it (docs/GAMESHARE.md).");
	else if (app->gameshare)
		snprintf(page->empty, sizeof page->empty, "Nothing on the network this console hasn't got: %u console%s share%s "
			"only games it has.", status.peers, status.peers == 1 ? "" : "s", status.peers == 1 ? "s" : "");
	else
		snprintf(page->empty, sizeof page->empty,
			"Game Share is off. Menu > Game Share turns it on, to see the games other consoles share.");
	lm_page_clamp(page);
	lm_page_changed(page);
}

static const lm_app_netgame *net_find(const lm_app *app, const uint8_t id[16])
{
	for (size_t i = 0; i < app->net_count; i++)
		if (memcmp(app->net[i].game.id, id, 16) == 0)
			return &app->net[i];
	return NULL;
}

/* The bytes free where path is, or its nearest folder that's there: 0 when known. */
static int free_bytes(const char *path, uint64_t *free)
{
	char dir[LM_PATH_BYTES], parent[LM_PATH_BYTES];
	snprintf(dir, sizeof dir, "%s", path);
	for (int up = 0; up < 4 && dir[0]; up++) {
		struct statvfs info;
		if (statvfs(dir, &info) == 0 && info.f_blocks) {
			*free = (uint64_t)info.f_bavail * (info.f_frsize ? info.f_frsize : info.f_bsize);
			return 0;
		}
		if (lm_path_parent(dir, parent, sizeof parent, NULL, 0) != 0 || strcmp(parent, dir) == 0)
			break;
		snprintf(dir, sizeof dir, "%s", parent);
	}
	return -1;
}

/* A game on the network's page: what it is, and Download to this console when it can be. */
static void fill_netgame(lm_app *app, lm_page *page)
{
	const lm_app_netgame *net = net_find(app, app->net_open_id);
	char text[LM_LABEL_BYTES];
	lm_page_clear(page);
	if (net == NULL) {
		snprintf(page->empty, sizeof page->empty, "It's no longer on the network. B goes back.");
		return;
	}
	lm_size_text(net->game.size, text, sizeof text);
	lm_page_add(page, "Size", text, LM_ACT_NONE, 0);
	lm_page_add(page, "Kind", net_kind(&net->game), LM_ACT_NONE, 0);
	if (net->game.title_id) {
		snprintf(text, sizeof text, "%08X", (unsigned)net->game.title_id);
		lm_page_add(page, "Title ID", text, LM_ACT_NONE, 0);
	}
	snprintf(text, sizeof text, "%u", (unsigned)net->game.seeders);
	lm_page_add(page, "Consoles sharing it", net->gone_ms ? "none now" : text, LM_ACT_NONE, 0);
	char where[LM_PATH_BYTES], free_text[32], size[32];
	lm_gameshare_destination(app->gameshare, net->game.content_type != 0, where, sizeof where);
	uint64_t free = 0;
	const int known = where[0] && free_bytes(where, &free) == 0;
	if (known)
		lm_size_text(free, free_text, sizeof free_text);
	const int at = queued_at(app, net->game.id);
	if (app->download.active && memcmp(app->download.id, net->game.id, 16) == 0) {
		lm_page_add(page, "Downloading", app->download_progress, LM_ACT_DOWNLOAD, 0);
	} else if (at >= 0) {
		snprintf(text, sizeof text, "%s in the queue: A takes it out", at == 0 ? "next" : "waiting");
		lm_page_add(page, "Waiting to download", text, LM_ACT_DOWNLOAD_UNQUEUE, at);
	} else if (net->gone_ms) {
		lm_page_add(page, "Its console has gone", "it can't be downloaded", LM_ACT_NONE, 0);
	} else if (known && free < net->game.size) {
		lm_size_text(net->game.size, size, sizeof size);
		snprintf(text, sizeof text, "needs %s, %s free", size, free_text);
		lm_page_add(page, "Not enough space", text, LM_ACT_NONE, 0);
	} else if (app->download.active) {
		snprintf(text, sizeof text, "after %s%s", app->download.title[0] ? app->download.title : "the download",
			app->queue_count ? " and those waiting" : "");
		lm_page_add(page, "Download next", text, LM_ACT_NETGAME_GET, 0);
	} else {
		snprintf(text, sizeof text, "%s free", known ? free_text : "");
		lm_page_add(page, "Download to this console", known ? text : "", LM_ACT_NETGAME_GET, 0);
	}
	page->selected = page->count - 1;
}

static int by_net_title(const void *a, const void *b)
{
	const lm_app_netgame *left = a, *right = b;
	const int order = strcasecmp(left->game.title, right->game.title);
	return order ? order : memcmp(left->game.id, right->game.id, sizeof left->game.id);
}

/* On the network filled again where it shows, and a network game's page when it's open. */
static void refill_network(lm_app *app)
{
	for (size_t i = 0; i < app->depth; i++)
		if (app->stack[i]->kind == LM_PAGE_GAMES && app->category == LM_CATEGORY_NETWORK)
			lm_games_fill(app, app->stack[i]);
	lm_page *page = app->net_page_id ? lm_app_find_page(app, app->net_page_id) : NULL;
	if (page)
		fill_netgame(app, page);
}

/* The games on the network taken again when Game Share's have changed, those gone kept, greyed, for NET_GONE_MS; the
 * games page filled again when it shows them, and a game's page when it's open. */
static void poll_network(lm_app *app)
{
	int changed = 0;
	const uint32_t version = lm_gameshare_network_version(app->gameshare);
	if (version != app->net_version || (app->gameshare == NULL && app->net_count)) {
		app->net_version = version;
		lm_netgame *games;
		size_t count;
		lm_gameshare_network_get(app->gameshare, &games, &count);
		lm_app_netgame *merged = calloc(count + app->net_count + 1, sizeof *merged);
		if (merged) {
			size_t n = 0;
			for (size_t i = 0; i < count; i++)
				merged[n++] = (lm_app_netgame){ games[i], 0 };
			for (size_t i = 0; i < app->net_count && app->gameshare; i++) {
				size_t j = 0;
				while (j < count && memcmp(games[j].id, app->net[i].game.id, sizeof games[j].id) != 0)
					j++;
				if (j == count) {
					merged[n] = app->net[i];
					if (!merged[n].gone_ms)
						merged[n].gone_ms = app->now_ms ? app->now_ms : 1;
					n++;
				}
			}
			qsort(merged, n, sizeof *merged, by_net_title);
			free(app->net);
			app->net = merged;
			app->net_count = n;
			changed = 1;
		}
		free(games);
	}
	for (size_t i = 0; i < app->net_count;) {
		if (app->net[i].gone_ms && app->now_ms - app->net[i].gone_ms >= NET_GONE_MS) {
			memmove(&app->net[i], &app->net[i + 1], (app->net_count - i - 1) * sizeof *app->net);
			app->net_count--;
			changed = 1;
		} else {
			i++;
		}
	}
	if (!changed)
		return;
	refill_network(app);
	if (app->lua)
		lm_lua_event(app->lua, "network");
}

/* The download */

/* The Download page, which A on the download's row opens: how it's going, and Stop download while it runs. */
static void fill_download(lm_app *app, lm_page *page)
{
	const lm_gameshare_download *d = &app->download;
	char text[LM_LABEL_BYTES], amount[32];
	lm_page_clear(page);
	const char *state = strcmp(d->state, "searching") == 0 ? "Looking for consoles that have it" :
		strcmp(d->state, "downloading") == 0              ? "Downloading" :
		strcmp(d->state, "verifying") == 0                ? "Checking what came" :
		strcmp(d->state, "done") == 0                     ? "Downloaded" :
		strcmp(d->state, "failed") == 0                   ? "Failed" :
															"No download";
	lm_page_add(page, d->title[0] ? d->title : "Game Share", state, LM_ACT_NONE, 0);
	if (strcmp(d->state, "failed") == 0 && d->error[0])
		lm_page_add(page, "Why", d->error, LM_ACT_NONE, 0);
	if (d->active || strcmp(d->state, "done") == 0)
		lm_page_add(page, "Progress", app->download_progress, LM_ACT_NONE, 0);
	if (d->active) {
		lm_size_text(d->rate, amount, sizeof amount);
		snprintf(text, sizeof text, "%s/s", d->rate ? amount : "0 MB");
		lm_page_add(page, "Speed", text, LM_ACT_NONE, 0);
		if (d->rate && d->size > d->received) {
			const uint64_t seconds = (d->size - d->received) / d->rate;
			if (seconds >= 60)
				snprintf(text, sizeof text, "%u min", (unsigned)((seconds + 30) / 60));
			else
				snprintf(text, sizeof text, "%u s", (unsigned)seconds);
		} else {
			snprintf(text, sizeof text, "not known yet");
		}
		lm_page_add(page, "Time left", text, LM_ACT_NONE, 0);
		snprintf(text, sizeof text, "%u", (unsigned)d->seeders);
		lm_page_add(page, "Consoles sending", text, LM_ACT_NONE, 0);
		lm_page_add(page, "Stop download", app->queue_count ? "deletes what's come; the next starts" :
			"deletes what's come", LM_ACT_DOWNLOAD_STOP, 0);
	}
	/* Those waiting, in turn: A on one takes it out of the queue. */
	for (size_t i = 0; i < app->queue_count; i++) {
		const lm_download *next = &app->queue[i];
		char label[LM_LABEL_BYTES];
		snprintf(label, sizeof label, "%s %s", i == 0 ? "Next:" : "Then:", next->title[0] ? next->title : "a game");
		if (next->size)
			lm_size_text(next->size, amount, sizeof amount);
		snprintf(text, sizeof text, "%s%sA takes it out", next->size ? amount : "", next->size ? " \xC2\xB7 " : "");
		lm_page_add(page, label, text, LM_ACT_DOWNLOAD_UNQUEUE, (int)i);
	}
	if (page->selected >= page->count)
		page->selected = page->count ? page->count - 1 : 0;
}

static lm_page *find_download_page(lm_app *app)
{
	for (size_t i = 0; i < app->depth; i++)
		if (!app->stack[i]->lua && app->stack[i]->kind == LM_PAGE_LIST && strcmp(app->stack[i]->title, DOWNLOAD_TITLE) == 0)
			return app->stack[i];
	return NULL;
}

/* A path inside folder, or folder itself, ignoring case, as drives' paths compare. */
static int path_within(const char *path, const char *folder)
{
	const size_t length = strlen(folder);
	return length && strncasecmp(path, folder, length) == 0 && (path[length] == '\0' || path[length] == lm_sep);
}

/* A download finished: the games scanned again, quietly, so it's on the games at once, and told: where to add it when
 * it went into a folder that isn't a game folder. */
static void download_finished(lm_app *app, const lm_gameshare_download *d)
{
	lm_games_scan(app, 0);
	lm_log("library: rescanned after a download");
	int listed = 0;
	for (size_t i = 0; i < app->library.count && !listed && d->path[0]; i++)
		listed = path_within(app->library.games[i].dir, d->path) || path_within(app->library.games[i].path, d->path);
	char text[LM_LABEL_BYTES + LM_PATH_BYTES], folder[LM_PATH_BYTES], up[LM_PATH_BYTES], name[LM_NAME_BYTES];
	const char *title = d->title[0] ? d->title : "The game";
	if (listed || !d->path[0]) {
		snprintf(text, sizeof text, "%s downloaded", title);
	} else {
		/* The folder to add: a folder game's parent, or a package's content folder, above <title ID>\<type>. */
		snprintf(folder, sizeof folder, "%s", d->path);
		if (lm_path_parent(d->path, up, sizeof up, name, sizeof name) == 0) {
			snprintf(folder, sizeof folder, "%s", up);
			if (strlen(name) == 8 && strncmp(name, "000", 3) == 0 && lm_path_parent(up, folder, sizeof folder, NULL, 0) != 0)
				snprintf(folder, sizeof folder, "%s", up);
		}
		snprintf(text, sizeof text, "%s downloaded: add %s in Menu > Games > Game folders to see it", title, folder);
	}
	lm_log("gameshare: %s, %s", text, listed ? "on the games" : "not in a game folder");
	lm_app_notify(app, text);
}

/* Game Share's download looked at again: what the screen shows of it worked out, the download's row put on the games
 * or taken off when it starts or ends, and the Download page, when it's open, filled again. */
static const char STARTING[] = "Game Share is starting up: finding the games to share";

/* Game Share's start: a scan of the game folders taking a while (reading the games it hasn't an id for yet) says so in
 * a toast, kept showing until it's done; and each scan's ids kept in lumen.db for the next start. */
static void watch_start(lm_app *app)
{
	lm_gameshare_status status;
	int scanning = 0;
	if (app->gameshare) {
		lm_gameshare_status_get(app->gameshare, &status);
		scanning = status.scanning;
	}
	if (scanning && !app->gameshare_scan_ms)
		app->gameshare_scan_ms = app->now_ms;
	if (!scanning)
		app->gameshare_scan_ms = 0;
	lm_toast *toast = &app->toasts[app->gameshare_toast_slot];
	if (scanning && !app->gameshare_toast && app->now_ms - app->gameshare_scan_ms >= SCAN_TOAST_MS) {
		app->gameshare_toast_slot = lm_app_notify(app, STARTING);
		app->gameshare_toast = 1;
	} else if (scanning && app->gameshare_toast && strcmp(toast->text, STARTING) == 0) {
		toast->until_ms = app->now_ms + LM_TOAST_MS;
	}
	lm_shared_id *ids = NULL;
	size_t count = 0;
	if (lm_gameshare_take_ids(app->gameshare, &ids, &count)) {
		app->gameshare_games = count;
		if (app->db && !lm_shared_ids_equal(ids, count, app->shared_ids, app->shared_id_count)) {
			if (lm_db_set_shared_ids(app->db, ids, count) != 0) {
				lm_log("db: Game Share's ids couldn't be saved");
			} else {
				free(app->shared_ids);
				app->shared_ids = ids;
				app->shared_id_count = count;
				ids = NULL;
			}
		}
	}
	free(ids);
	if (!scanning && app->gameshare_toast) {
		app->gameshare_toast = 0;
		/* Stopped meanwhile (a launch, or turned off): it goes with its toast. */
		if (strcmp(toast->text, STARTING) == 0)
			toast->until_ms = app->now_ms;
		if (app->gameshare && status.running) {
			char text[LM_LABEL_BYTES];
			snprintf(text, sizeof text, "Game Share is ready: sharing %u game%s", (unsigned)app->gameshare_games,
				app->gameshare_games == 1 ? "" : "s");
			lm_app_notify(app, text);
		}
	}
}

void lm_netgames_poll(lm_app *app)
{
	if (app->now_ms < app->download_poll_ms)
		return;
	app->download_poll_ms = app->now_ms + DOWNLOAD_POLL_MS;
	watch_start(app);
	lm_gameshare_download d;
	lm_gameshare_download_get(app->gameshare, &d);
	int row_changed = d.active != app->download.active || (d.active && strcmp(d.title, app->download.title) != 0);
	app->download = d;
	/* Each download's end, done or failed, though the next waiting starts at once. */
	lm_gameshare_download ended;
	const uint32_t ended_count = lm_gameshare_finished(app->gameshare, &ended);
	if (app->gameshare && ended_count != app->downloads_ended) {
		app->downloads_ended = ended_count;
		if (strcmp(ended.state, "done") == 0) {
			download_finished(app, &ended);
		} else {
			char text[LM_LABEL_BYTES + 160];
			snprintf(text, sizeof text, "%s failed: %s", ended.title[0] ? ended.title : "The download",
				ended.error[0] ? ended.error : "no reason given");
			lm_app_notify(app, text);
		}
	}
	/* The downloads still to do kept in lumen.db as they change, and those waiting taken for the pages showing them. */
	lm_download *downloads;
	size_t download_count;
	if (lm_gameshare_take_downloads(app->gameshare, &downloads, &download_count))
		lm_netgames_keep_downloads(app, downloads, download_count);
	free(downloads);
	const uint32_t queue_version = lm_gameshare_queue_version(app->gameshare);
	if (queue_version != app->queue_version || (app->gameshare == NULL && app->queue_count)) {
		app->queue_version = queue_version;
		free(app->queue);
		lm_gameshare_queue_get(app->gameshare, &app->queue, &app->queue_count);
		row_changed = 1;
		refill_network(app);
	}
	char progress[LM_LABEL_BYTES], header[LM_LABEL_BYTES], card[32];
	int percent = -1;
	const char *title = d.title[0] ? d.title : "A game";
	if (strcmp(d.state, "downloading") == 0 && d.size) {
		char got[32], total[32];
		percent = (int)(d.received * 100 / d.size);
		lm_size_text(d.received, got, sizeof got);
		lm_size_text(d.size, total, sizeof total);
		snprintf(progress, sizeof progress, "%d%% \xC2\xB7 %s of %s", percent, got, total);
		/* Under 1%, which a big game over a slow link is for minutes, what's come, so it doesn't look stuck. */
		if (percent == 0) {
			snprintf(header, sizeof header, "%s \xC2\xB7 %s", title, got);
			snprintf(card, sizeof card, "%s", got);
		} else {
			snprintf(header, sizeof header, "%s \xC2\xB7 %d%%", title, percent);
			snprintf(card, sizeof card, "%d%%", percent);
		}
	} else if (strcmp(d.state, "searching") == 0) {
		snprintf(progress, sizeof progress, "Looking for consoles");
		snprintf(header, sizeof header, "%s \xC2\xB7 looking", title);
		snprintf(card, sizeof card, "Looking");
	} else if (strcmp(d.state, "verifying") == 0) {
		percent = 100;
		snprintf(progress, sizeof progress, "Checking what came");
		snprintf(header, sizeof header, "%s \xC2\xB7 checking", title);
		snprintf(card, sizeof card, "Checking");
	} else if (strcmp(d.state, "done") == 0) {
		percent = 100;
		snprintf(progress, sizeof progress, "Downloaded");
		header[0] = card[0] = '\0';
	} else {
		progress[0] = header[0] = card[0] = '\0';
	}
	if (percent != app->download_percent || strcmp(progress, app->download_progress) != 0 ||
		strcmp(header, app->download_header) != 0 || strcmp(card, app->download_card) != 0) {
		app->download_percent = percent;
		snprintf(app->download_progress, sizeof app->download_progress, "%s", progress);
		snprintf(app->download_card, sizeof app->download_card, "%s", card);
		snprintf(app->download_header, sizeof app->download_header, "%s", header);
		app->download_version++;
	}
	if (row_changed)
		for (size_t i = 0; i < app->depth; i++)
			if (app->stack[i]->kind == LM_PAGE_GAMES)
				lm_games_fill(app, app->stack[i]);
	lm_page *page = find_download_page(app);
	if (page)
		fill_download(app, page);
	poll_network(app);
	/* Covers another console sent: the shell looks for covers again. */
	const uint32_t covers = lm_gameshare_covers(app->gameshare);
	if (covers != app->covers_received) {
		if (covers > app->covers_received)
			app->art_version++;
		app->covers_received = covers;
	}
}

/* The answer to whether to stop the download; arg is the Download page's id. */
static void stop_answered(lm_app *app, int answer, int arg)
{
	/* It may have finished meanwhile. */
	if (answer != 2 || !app->download.active)
		return;
	lm_gameshare_cancel(app->gameshare);
	lm_app_notify(app, "Download stopped");
	if (!app->queue_count)
		lm_app_close_page(app, arg);
}

static void ask_stop(lm_app *app, int page_id)
{
	char title[LM_LABEL_BYTES], text[LM_LABEL_BYTES + 64];
	snprintf(title, sizeof title, "Stop downloading %s?", app->download.title[0] ? app->download.title : "this game");
	snprintf(text, sizeof text, "What's here so far is deleted: %s.", app->download_progress);
	static const char *const buttons[] = { "Keep downloading", "Stop" };
	lm_dialog_ask(app, title, text, buttons, 2, 0, stop_answered, page_id);
}

int lm_netgames_activate(lm_app *app, lm_page *page, const lm_item *item)
{
	switch (item->action) {
	case LM_ACT_DOWNLOAD: {
		lm_page *opened = lm_app_push_page(app, DOWNLOAD_TITLE, 0);
		if (opened)
			fill_download(app, opened);
		return 1;
	}
	case LM_ACT_NETGAME: {
		if (item->arg < 0 || (size_t)item->arg >= app->net_count)
			return 1;
		const lm_app_netgame *net = &app->net[item->arg];
		memcpy(app->net_open_id, net->game.id, sizeof app->net_open_id);
		lm_page *opened = lm_app_push_page(app, net->game.title, 0);
		if (opened) {
			app->net_page_id = opened->id;
			fill_netgame(app, opened);
		}
		return 1;
	}
	case LM_ACT_NETGAME_GET: {
		const lm_app_netgame *net = net_find(app, app->net_open_id);
		if (net == NULL || net->gone_ms)
			return 1;
		char text[LM_LABEL_BYTES + 48];
		if (app->download.active)
			snprintf(text, sizeof text, "%s waits its turn: %u ahead of it", net->game.title,
				(unsigned)app->queue_count + 1);
		else
			snprintf(text, sizeof text, "Downloading %s", net->game.title);
		lm_log("gameshare: %s %s", app->download.active ? "queueing" : "downloading", net->game.title);
		lm_gameshare_request(app->gameshare, net->game.id);
		lm_app_notify(app, text);
		lm_app_close_page(app, page->id);
		app->net_page_id = 0;
		app->download_poll_ms = 0;
		return 1;
	}
	case LM_ACT_DOWNLOAD_STOP:
		ask_stop(app, page->id);
		return 1;
	case LM_ACT_DOWNLOAD_UNQUEUE: {
		if (item->arg < 0 || (size_t)item->arg >= app->queue_count)
			return 1;
		const lm_download *next = &app->queue[item->arg];
		char text[LM_LABEL_BYTES + 32];
		snprintf(text, sizeof text, "%s taken out of the queue", next->title[0] ? next->title : "The game");
		lm_gameshare_unqueue(app->gameshare, next->id);
		lm_app_notify(app, text);
		app->download_poll_ms = 0;
		return 1;
	}
	default:
		return 0;
	}
}
