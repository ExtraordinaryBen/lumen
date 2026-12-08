#include "lm_app.h"

#include <ctype.h>
#include <stdio.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "lm_db.h"
#include "lm_dev.h"
#include "lm_disc.h"
#include "lm_editor.h"
#include "lm_files.h"
#include "lm_folders.h"
#include "lm_lua.h"
#include "lm_settings.h"
#include "lm_platform.h"
#include "lm_stfs.h"

enum {
	REPEAT_DELAY_MS = 400,
	REPEAT_EVERY_MS = 90,
	/* How long a game asked for during a download waits to be asked for again. */
	CONFIRM_LAUNCH_MS = 5000,
	/* How often Game Share's download is looked at for what the screen shows. */
	DOWNLOAD_POLL_MS = 250,
	/* A frame of the core's this long or longer is logged, with where its time went. */
	SLOW_FRAME_MS = 100,
	/* How long a game on the network shows, greyed, after its console stops sharing it. */
	NET_GONE_MS = 60000,
};

static void size_text(uint64_t bytes, char *out, size_t out_bytes);

static const char DOWNLOAD_TITLE[] = "Download";

static const uint32_t REPEATING = LM_IN_UP | LM_IN_DOWN | LM_IN_LB | LM_IN_RB | LM_IN_LEFT | LM_IN_RIGHT;

/* Pages */

lm_item *lm_page_add(lm_page *page, const char *label, const char *detail, lm_action action, int arg)
{
	if (page->count == page->capacity) {
		const size_t capacity = page->capacity ? page->capacity * 2 : 16;
		lm_item *items = realloc(page->items, capacity * sizeof *items);
		if (items == NULL)
			return NULL;
		page->items = items;
		page->capacity = capacity;
	}
	lm_item *item = &page->items[page->count++];
	snprintf(item->label, sizeof item->label, "%s", label ? label : "");
	snprintf(item->detail, sizeof item->detail, "%s", detail ? detail : "");
	item->action = action;
	item->arg = arg;
	item->swatch = 0;
	item->has_swatch = 0;
	page->version++;
	return item;
}

void lm_page_clear(lm_page *page)
{
	page->count = 0;
	page->version++;
}

void lm_page_changed(lm_page *page)
{
	page->version++;
}

static void clamp_selection(lm_page *page)
{
	if (page->selected >= page->count)
		page->selected = page->count ? page->count - 1 : 0;
}

lm_page *lm_app_push_page(lm_app *app, const char *title, int lua)
{
	if (app->depth >= LM_MAX_PAGES) {
		lm_app_notify(app, "Too many pages open");
		return NULL;
	}
	lm_page *page = calloc(1, sizeof *page);
	if (page == NULL)
		return NULL;
	page->id = ++app->next_page_id;
	page->lua = lua;
	snprintf(page->title, sizeof page->title, "%s", title ? title : "");
	snprintf(page->empty, sizeof page->empty, "Nothing here");
	app->stack[app->depth++] = page;
	return page;
}

lm_page *lm_app_find_page(lm_app *app, int id)
{
	for (size_t i = 0; i < app->depth; i++)
		if (app->stack[i]->id == id)
			return app->stack[i];
	return NULL;
}

lm_page *lm_app_top(lm_app *app)
{
	return app->depth ? app->stack[app->depth - 1] : NULL;
}

static void free_page(lm_page *page)
{
	free(page->items);
	free(page);
}

void lm_app_close_page(lm_app *app, int id)
{
	for (size_t i = 1; i < app->depth; i++) {
		lm_page *page = app->stack[i];
		if (page->id != id)
			continue;
		memmove(&app->stack[i], &app->stack[i + 1], (app->depth - i - 1) * sizeof app->stack[0]);
		app->depth--;
		if (page->lua && app->lua)
			lm_lua_closed(app->lua, id);
		free_page(page);
		return;
	}
}

void lm_app_notify(lm_app *app, const char *text)
{
	lm_log("notify: %s", text);
	/* The oldest goes when all are showing. */
	size_t slot = 0;
	for (size_t i = 0; i < LM_MAX_TOASTS; i++) {
		if (app->toasts[i].until_ms <= app->now_ms) {
			slot = i;
			break;
		}
		if (app->toasts[i].until_ms < app->toasts[slot].until_ms)
			slot = i;
	}
	snprintf(app->toasts[slot].text, sizeof app->toasts[slot].text, "%s", text);
	app->toasts[slot].until_ms = app->now_ms + LM_TOAST_MS;
}

/* The built-in pages */

/* text, with " · " before it when out has something already. */
static void append_part(char *out, size_t out_bytes, const char *text)
{
	const size_t used = strlen(out);
	snprintf(out + used, out_bytes - used, "%s%s", used ? " \xC2\xB7 " : "", text);
}

/* What a category is called: a game kind's label, "Folder games" for those in folders, nothing for every kind. */
static const char *category_name(int category)
{
	return category < 0                     ? "" :
		category == LM_CATEGORY_NETWORK     ? "On the network" :
		category == LM_GAME_XEX             ? "Folder games" :
											  lm_game_kind_label((lm_game_kind)category);
}

/* The categories there are, for LB and RB: every kind (-1) first, then each kind of game the library has, then the
 * games on the network while Game Share runs, with games on it or not. */
static size_t categories(const lm_app *app, int out[6])
{
	static const lm_game_kind order[] = { LM_GAME_GOD, LM_GAME_ARCADE, LM_GAME_XBOX, LM_GAME_XEX };
	size_t count = 0;
	out[count++] = -1;
	for (size_t k = 0; k < sizeof order / sizeof order[0]; k++) {
		for (size_t i = 0; i < app->library.count; i++) {
			if (app->library.games[i].kind == order[k]) {
				out[count++] = (int)order[k];
				break;
			}
		}
	}
	if (app->gameshare)
		out[count++] = LM_CATEGORY_NETWORK;
	return count;
}

static int shown(const lm_app *app, const lm_game *game)
{
	/* The disc, whenever there's one. */
	if (game->kind == LM_GAME_DISC)
		return 1;
	return (app->show_all || game->favorite) && (app->category < 0 || (int)game->kind == app->category);
}

/* The main screen: the favorites or every game, of the category chosen; the game selected stays so when it can. */
/* Game Share's download, on the games after the disc while it's active. Its progress is the shell's to show. */
static void add_download(lm_app *app, lm_page *page)
{
	lm_page_add(page, app->download.title[0] ? app->download.title : "Download", app->download_progress, LM_ACT_DOWNLOAD,
		-1);
}

/* What a game on the network is, as the games say it. */
static const char *net_kind(uint32_t content_type)
{
	return content_type == 0x00007000 ? "Games on Demand" :
		content_type == 0x000D0000    ? "Arcade" :
		content_type == 0x00005000    ? "Xbox" :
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

static void net_detail(const lm_app_netgame *net, char *out, size_t out_bytes)
{
	char size[32];
	size_text(net->game.size, size, sizeof size);
	if (net->gone_ms)
		snprintf(out, out_bytes, "%s \xC2\xB7 its console has gone", size);
	else
		snprintf(out, out_bytes, "%s \xC2\xB7 %s \xC2\xB7 %u console%s", size, net_kind(net->game.content_type),
			(unsigned)net->game.seeders, net->game.seeders == 1 ? "" : "s");
}

/* The games page as the games on the network: what other consoles share that this one hasn't got, by title, the
 * download first while one runs; the game selected stays so when it can. */
static void fill_network(lm_app *app, lm_page *page)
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
	snprintf(page->title, sizeof page->title, "%s", category_name(LM_CATEGORY_NETWORK));
	size_t select = 0;
	if (app->download.active)
		add_download(app, page);
	for (size_t i = 0; i < app->net_count; i++) {
		const lm_app_netgame *net = &app->net[i];
		if (net_hidden(app, net))
			continue;
		if (had && memcmp(was, net->game.id, sizeof was) == 0)
			select = page->count;
		char detail[LM_LABEL_BYTES];
		net_detail(net, detail, sizeof detail);
		lm_page_add(page, net->game.title, detail, LM_ACT_NETGAME, (int)i);
	}
	if (was_download)
		select = 0;
	page->selected = select;
	snprintf(page->empty, sizeof page->empty,
		"Nothing on the network this console hasn't got. Consoles running Lumen with Game Share on, and agsd on a PC, "
		"share theirs here.");
	clamp_selection(page);
	lm_page_changed(page);
}

static void fill_games(lm_app *app, lm_page *page)
{
	const int was_download = page->count && page->selected < page->count &&
		page->items[page->selected].action == LM_ACT_DOWNLOAD;
	const int was = page->count && page->selected < page->count ? page->items[page->selected].arg : -1;
	int download_added = !app->download.active;
	int kinds[6];
	const size_t kind_count = categories(app, kinds);
	int known = 0;
	for (size_t k = 0; k < kind_count; k++)
		known |= kinds[k] == app->category;
	if (!known)
		app->category = -1;
	if (app->category == LM_CATEGORY_NETWORK) {
		fill_network(app, page);
		return;
	}
	lm_page_clear(page);
	snprintf(page->title, sizeof page->title, "%s%s%s", app->show_all ? "All games" : "Favorites",
		app->category < 0 ? "" : " \xC2\xB7 ", category_name(app->category));
	size_t select = 0;
	for (size_t i = 0; i < app->library.count; i++) {
		const lm_game *game = &app->library.games[i];
		if (!shown(app, game))
			continue;
		if (!download_added && game->kind != LM_GAME_DISC) {
			if (was_download)
				select = page->count;
			add_download(app, page);
			download_added = 1;
		}
		/* A favorite, when all show; what it's stored as, when it isn't a .xex; its disc, when it has more than one;
		 * its title ID. */
		char detail[LM_LABEL_BYTES] = "", disc[32] = "", title_id[16] = "";
		if (game->disc_count > 1)
			snprintf(disc, sizeof disc, "disc %u of %u", (unsigned)game->disc_number, (unsigned)game->disc_count);
		if (game->title_id)
			snprintf(title_id, sizeof title_id, "%08X", (unsigned)game->title_id);
		char tracks[32] = "";
		if (game->tracks)
			snprintf(tracks, sizeof tracks, "%d track%s", game->tracks, game->tracks == 1 ? "" : "s");
		const int cd = strcmp(game->path, LM_MUSIC_CD_PATH) == 0;
		const char *parts[] = { app->show_all && game->favorite ? "favorite" : "", cd ? app->cd.artist : "",
			cd ? "Music CD" : lm_game_kind_label(game->kind), tracks, disc, title_id };
		for (size_t p = 0; p < sizeof parts / sizeof parts[0]; p++)
			if (parts[p][0])
				append_part(detail, sizeof detail, parts[p]);
		if ((int)i == was)
			select = page->count;
		lm_page_add(page, game->name, detail, LM_ACT_LAUNCH, (int)i);
	}
	if (!download_added) {
		if (was_download)
			select = page->count;
		add_download(app, page);
	}
	page->selected = select;
	if (app->show_all)
		snprintf(page->empty, sizeof page->empty, "No games found. Start, then Game folders, says where Lumen looks.");
	else
		snprintf(page->empty, sizeof page->empty, "No favorites yet: X on a game adds it. Y shows all games.");
	clamp_selection(page);
	lm_page_changed(page);
}

/* X on a game: a favorite, or no longer one, kept in lumen.db. */
static void toggle_favorite(lm_app *app, lm_page *page)
{
	if (page->count == 0 || page->items[page->selected].action != LM_ACT_LAUNCH)
		return;
	const int index = page->items[page->selected].arg;
	if (index < 0 || (size_t)index >= app->library.count)
		return;
	lm_game *game = &app->library.games[index];
	if (game->kind == LM_GAME_DISC) {
		lm_app_notify(app, "A disc can't be a favorite");
		return;
	}
	game->favorite = !game->favorite;
	if (app->db && lm_db_set_favorite(app->db, game->path, game->favorite) != 0)
		lm_log("db: the favorite couldn't be saved");
	char text[LM_LABEL_BYTES + 32];
	snprintf(text, sizeof text, game->favorite ? "%s is a favorite" : "%s is no longer a favorite", game->name);
	lm_app_notify(app, text);
	fill_games(app, page);
}

/* LB or RB on the games: the category before or after this one. */
static void change_category(lm_app *app, lm_page *page, int by)
{
	int kinds[6];
	const size_t count = categories(app, kinds);
	if (count <= 1)
		return;
	size_t at = 0;
	while (at < count && kinds[at] != app->category)
		at++;
	at = (at + count + (size_t)(by < 0 ? count - 1 : 1)) % count;
	app->category = kinds[at];
	page->selected = 0;
	lm_log("games: %s", app->category < 0 ? "every kind" : category_name(app->category));
	fill_games(app, page);
}

static void open_plugins(lm_app *app)
{
	lm_page *page = lm_app_push_page(app, "Plugins", 0);
	if (page == NULL)
		return;
	for (size_t i = 0; i < app->plugin_count; i++) {
		const lm_plugin *plugin = &app->plugins[i];
		lm_page_add(page, plugin->name, plugin->ok ? "loaded" : plugin->message, LM_ACT_NONE, 0);
	}
	snprintf(page->empty, sizeof page->empty, "No plugins. Put them in plugins\\<name>\\main.lua.");
}

/* A size as people read it: "812 MB", "12.3 GB". */
static void size_text(uint64_t bytes, char *out, size_t out_bytes)
{
	const uint64_t mb = 1024 * 1024, gb = mb * 1024;
	if (bytes >= gb)
		snprintf(out, out_bytes, "%.1f GB", (double)bytes / (double)gb);
	else
		snprintf(out, out_bytes, "%u MB", (unsigned)((bytes + mb / 2) / mb));
}

/* "<free> free of <total>" for a drive, or -1 when it isn't there. */
static int drive_text(const char *path, char *out, size_t out_bytes)
{
	struct statvfs info;
	if (statvfs(path, &info) != 0 || info.f_blocks == 0)
		return -1;
	const uint64_t unit = info.f_frsize ? info.f_frsize : info.f_bsize;
	char free_text[32], total_text[32];
	size_text((uint64_t)info.f_bavail * unit, free_text, sizeof free_text);
	size_text((uint64_t)info.f_blocks * unit, total_text, sizeof total_text);
	snprintf(out, out_bytes, "%s free of %s", free_text, total_text);
	return 0;
}

static void open_system(lm_app *app)
{
	lm_page *page = lm_app_push_page(app, "System", 0);
	if (page == NULL)
		return;
	char text[LM_LABEL_BYTES];
	lm_page_add(page, "Lumen", LM_VERSION, LM_ACT_NONE, 0);
	lm_page_add(page, "Platform", lm_platform_name, LM_ACT_NONE, 0);
	lm_kernel_version(text, sizeof text);
	lm_page_add(page, "Kernel", text, LM_ACT_NONE, 0);
	uint64_t free_bytes = 0, total_bytes = 0;
	if (lm_memory(&free_bytes, &total_bytes) == 0) {
		char free_text[32], total_text[32];
		size_text(free_bytes, free_text, sizeof free_text);
		size_text(total_bytes, total_text, sizeof total_text);
		snprintf(text, sizeof text, "%s free of %s", free_text, total_text);
	} else {
		snprintf(text, sizeof text, "unknown");
	}
	lm_page_add(page, "Memory", text, LM_ACT_NONE, 0);
	float celsius[4];
	if (lm_temperatures(celsius) == 0)
		snprintf(text, sizeof text, "CPU %.0f \xC2\xB0" "C \xC2\xB7 GPU %.0f \xC2\xB0" "C \xC2\xB7 memory %.0f \xC2\xB0" "C \xC2\xB7 board %.0f \xC2\xB0" "C",
			(double)celsius[0], (double)celsius[1], (double)celsius[2], (double)celsius[3]);
	else
		snprintf(text, sizeof text, "not available");
	lm_page_add(page, "Temperatures", text, LM_ACT_NONE, 0);
	if (lm_address(text, sizeof text) != 0)
		snprintf(text, sizeof text, "no network");
	lm_page_add(page, "IP address", text, LM_ACT_NONE, 0);
	lm_disc_info disc = { 0 };
	if (app->disc)
		lm_disc_current(app->disc, &disc);
	if (app->disc == NULL)
		snprintf(text, sizeof text, "none");
	else if (disc.kind == LM_DISC_NONE)
		snprintf(text, sizeof text, "no disc");
	else if (disc.kind == LM_DISC_OTHER)
		snprintf(text, sizeof text, "a disc that isn't a game");
	else if (disc.kind == LM_DISC_AUDIO)
		snprintf(text, sizeof text, "a music CD, %d track%s", disc.track_count, disc.track_count == 1 ? "" : "s");
	else
		snprintf(text, sizeof text, "%s game, %08X", disc.kind == LM_DISC_360 ? "an Xbox 360" : "an original Xbox",
			(unsigned)disc.title_id);
	lm_page_add(page, "Disc drive", text, LM_ACT_NONE, 0);
	/* Each drive plugged in, and on a PC the one Lumen's folder is on. */
	int first = 1;
	for (size_t i = 0; i <= lm_drive_count; i++) {
		const char *drive = i < lm_drive_count ? lm_drives[i] : app->base;
		if (i == lm_drive_count && strcmp(lm_platform_name, "xbox360") == 0)
			break;
		if (drive_text(drive, text, sizeof text) != 0)
			continue;
		char label[LM_LABEL_BYTES];
		snprintf(label, sizeof label, "%s%s", first ? "Drives: " : "", drive);
		lm_page_add(page, label, text, LM_ACT_NONE, 0);
		first = 0;
	}
	lm_page_add(page, "Lumen's folder", app->base, LM_ACT_NONE, 0);
	const long titles = app->db ? lm_db_title_count(app->db) : 0;
	if (app->db)
		snprintf(text, sizeof text, "lumen.db, %ld title%s known", titles, titles == 1 ? "" : "s");
	else
		snprintf(text, sizeof text, "not open: games are scanned at each start");
	lm_page_add(page, "Database", text, LM_ACT_NONE, 0);
	snprintf(text, sizeof text, "%u folder%s", (unsigned)app->library.root_count, app->library.root_count == 1 ? "" : "s");
	lm_page_add(page, "Game folders", text, LM_ACT_FOLDERS, 0);
}

/* The count of game folders on the System and Settings pages, after they change. */
static void refresh_system(lm_app *app)
{
	for (size_t i = 0; i < app->depth; i++) {
		lm_page *page = app->stack[i];
		if (page->lua)
			continue;
		for (size_t j = 0; j < page->count; j++) {
			if (page->items[j].action != LM_ACT_FOLDERS)
				continue;
			snprintf(page->items[j].detail, sizeof page->items[j].detail, "%u folder%s",
				(unsigned)app->library.root_count, app->library.root_count == 1 ? "" : "s");
			lm_page_changed(page);
		}
	}
}

/* The library changed: the games filled again, and the Settings page's counts. */
static void library_changed(lm_app *app)
{
	lm_gameshare_set_names(app->gameshare, &app->library);
	for (size_t i = 0; i < app->depth; i++)
		if (app->stack[i]->kind == LM_PAGE_GAMES)
			fill_games(app, app->stack[i]);
	lm_settings_refresh(app);
}

static void scan(lm_app *app)
{
	const uint64_t start = lm_now_ms();
	lm_library_scan(&app->library);
	if (app->db && lm_db_save_games(app->db, &app->library) != 0)
		lm_log("library: the scan couldn't be saved to lumen.db");
	lm_log("library: %u games scanned in %u ms", (unsigned)app->library.count, (unsigned)(lm_now_ms() - start));
}

void lm_app_rescan(lm_app *app)
{
	/* A background scan running is waited for and thrown away: this one's newer. */
	lm_library_scan_cancel(app->scan_job);
	app->scan_job = NULL;
	scan(app);
	char text[64];
	snprintf(text, sizeof text, "%u game%s found", (unsigned)app->library.count, app->library.count == 1 ? "" : "s");
	lm_app_notify(app, text);
	/* Covers looked for again too, for any put in place since. */
	app->art_version++;
	library_changed(app);
	refresh_system(app);
	if (app->lua)
		lm_lua_event(app->lua, "library");
}

int lm_app_set_title(lm_app *app, uint32_t title_id, const char *name)
{
	if (app->db == NULL || lm_db_set_title(app->db, title_id, name, LM_TITLE_PLUGIN, NULL, 0) != 0)
		return -1;
	lm_library_resolve(&app->library);
	library_changed(app);
	return 0;
}

/* lumen.db, set aside as lumen.db.bad and made again if it can't be read. */
static void open_db(lm_app *app)
{
	char path[LM_PATH_BYTES], error[160];
	if (lm_path_join(path, sizeof path, app->base, "lumen.db") != 0)
		return;
	app->db = lm_db_open(path, error, sizeof error);
	if (app->db == NULL) {
		char aside[LM_PATH_BYTES + 8];
		snprintf(aside, sizeof aside, "%s.bad", path);
		lm_log("db: %s: %s; set aside as %s", path, error, aside);
		remove(aside);
		rename(path, aside);
		app->db = lm_db_open(path, error, sizeof error);
	}
	if (app->db == NULL)
		lm_log("db: %s: %s; going without", path, error);
	app->library.db = app->db;
}

/* The games: from lumen.db when it has them, shown at once; scanned again on a thread of its own when the settings
 * say to scan at each start or the folders aren't those lumen.db's games came from. Without games in lumen.db, scanned
 * before the games show, as there's nothing to show meanwhile (and saved). */
static void load_library(lm_app *app)
{
	const int roots_match = app->db && lm_db_roots_match(app->db, &app->library);
	if (app->db && lm_db_load_games(app->db, &app->library) > 0) {
		lm_library_resolve(&app->library);
		if (roots_match && app->settings[LM_SET_SCAN_AT_START] == 0) {
			lm_log("library: %u games from lumen.db; X on the games scans again", (unsigned)app->library.count);
			return;
		}
		app->scan_started_ms = lm_now_ms();
		app->scan_job = lm_library_scan_start(&app->library);
		if (app->scan_job) {
			lm_log("library: %u games from lumen.db, scanned again in the background", (unsigned)app->library.count);
			return;
		}
	}
	scan(app);
}

/* The background scan done: its games in place of lumen.db's, saved, and shown; or, when they're the games lumen.db
 * had, nothing to save or show again, as writing to the drive and remaking the games page stalls a frame. */
static void finish_scan(lm_app *app)
{
	int changed = 0;
	lm_library_scan_finish(app->scan_job, &app->library, &changed);
	app->scan_job = NULL;
	if (!changed) {
		lm_log("library: %u games scanned in %u ms, in the background; none changed", (unsigned)app->library.count,
			(unsigned)(lm_now_ms() - app->scan_started_ms));
		return;
	}
	if (app->db && lm_db_save_games(app->db, &app->library) != 0)
		lm_log("library: the scan couldn't be saved to lumen.db");
	lm_log("library: %u games scanned in %u ms, in the background", (unsigned)app->library.count,
		(unsigned)(lm_now_ms() - app->scan_started_ms));
	library_changed(app);
	refresh_system(app);
	if (app->lua)
		lm_lua_event(app->lua, "library");
}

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
		size_text(d->rate, amount, sizeof amount);
		snprintf(text, sizeof text, "%s/s", d->rate ? amount : "0 MB");
		lm_page_add(page, "Speed", text, LM_ACT_NONE, 0);
		if (d->rate && d->size > d->received) {
			const uint64_t seconds = (d->size - d->received) / d->rate;
			if (seconds >= 60)
				snprintf(text, sizeof text, "%u min", (unsigned)((seconds + 30) / 60));
			else
				snprintf(text, sizeof text, "%u s", (unsigned)seconds);
		} else {
			snprintf(text, sizeof text, "-");
		}
		lm_page_add(page, "Time left", text, LM_ACT_NONE, 0);
		snprintf(text, sizeof text, "%u", (unsigned)d->seeders);
		lm_page_add(page, "Consoles sending", text, LM_ACT_NONE, 0);
		lm_page_add(page, "Stop download", "deletes what's come", LM_ACT_DOWNLOAD_STOP, 0);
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
		lm_page_add(page, "It's no longer on the network", "", LM_ACT_NONE, 0);
		return;
	}
	size_text(net->game.size, text, sizeof text);
	lm_page_add(page, "Size", text, LM_ACT_NONE, 0);
	lm_page_add(page, "Kind", net_kind(net->game.content_type), LM_ACT_NONE, 0);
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
		size_text(free, free_text, sizeof free_text);
	if (net->gone_ms) {
		lm_page_add(page, "Its console has gone", "it can't be downloaded", LM_ACT_NONE, 0);
	} else if (app->download.active) {
		lm_page_add(page, "A download is running", app->download.title, LM_ACT_NONE, 0);
	} else if (known && free < net->game.size) {
		size_text(net->game.size, size, sizeof size);
		snprintf(text, sizeof text, "needs %s, %s free", size, free_text);
		lm_page_add(page, "Not enough space", text, LM_ACT_NONE, 0);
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
	for (size_t i = 0; i < app->depth; i++)
		if (app->stack[i]->kind == LM_PAGE_GAMES && app->category == LM_CATEGORY_NETWORK)
			fill_games(app, app->stack[i]);
	if (app->lua)
		lm_lua_event(app->lua, "network");
	lm_page *page = app->net_page_id ? lm_app_find_page(app, app->net_page_id) : NULL;
	if (page)
		fill_netgame(app, page);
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
	scan(app);
	lm_log("library: rescanned after a download");
	library_changed(app);
	refresh_system(app);
	if (app->lua)
		lm_lua_event(app->lua, "library");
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
		snprintf(text, sizeof text, "%s downloaded: add %s in System > Game folders to see it", title, folder);
	}
	lm_log("gameshare: %s, %s", text, listed ? "on the games" : "not in a game folder");
	lm_app_notify(app, text);
}

/* Game Share's download looked at again: what the screen shows of it worked out, the download's row put on the games
 * or taken off when it starts or ends, and the Download page, when it's open, filled again. */
static void poll_download(lm_app *app)
{
	if (app->now_ms < app->download_poll_ms)
		return;
	app->download_poll_ms = app->now_ms + DOWNLOAD_POLL_MS;
	lm_gameshare_download d;
	lm_gameshare_download_get(app->gameshare, &d);
	const int row_changed = d.active != app->download.active || (d.active && strcmp(d.title, app->download.title) != 0);
	const int ended = app->download.active && !d.active;
	app->download = d;
	if (ended && strcmp(d.state, "done") == 0) {
		download_finished(app, &d);
	} else if (ended && strcmp(d.state, "failed") == 0) {
		char text[LM_LABEL_BYTES + 160];
		snprintf(text, sizeof text, "%s failed: %s", d.title[0] ? d.title : "The download", d.error[0] ? d.error : "no reason given");
		lm_app_notify(app, text);
	}
	char progress[LM_LABEL_BYTES], header[LM_LABEL_BYTES], card[32];
	int percent = -1;
	const char *title = d.title[0] ? d.title : "A game";
	if (strcmp(d.state, "downloading") == 0 && d.size) {
		char got[32], total[32];
		percent = (int)(d.received * 100 / d.size);
		size_text(d.received, got, sizeof got);
		size_text(d.size, total, sizeof total);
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
				fill_games(app, app->stack[i]);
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

static void activate(lm_app *app, lm_page *page)
{
	if (page->count == 0)
		return;
	const size_t index = page->selected;
	const lm_item item = page->items[index];
	switch (item.action) {
	case LM_ACT_NONE:
		break;
	case LM_ACT_LUA:
		if (app->lua)
			lm_lua_select(app->lua, page->id, index);
		break;
	case LM_ACT_MENU:
		if (app->lua)
			lm_lua_menu_select(app->lua, (size_t)item.arg);
		break;
	case LM_ACT_SCAN:
		lm_app_rescan(app);
		break;
	case LM_ACT_LAUNCH: {
		if ((size_t)item.arg >= app->library.count)
			break;
		const lm_game *game = &app->library.games[item.arg];
		if (strcmp(game->path, LM_MUSIC_CD_PATH) == 0) {
			lm_music_open_cd(app);
			break;
		}
		char error[LM_LABEL_BYTES];
		if (lm_app_launch(app, game->path, error, sizeof error) != 0) {
			char text[LM_LABEL_BYTES + 32];
			snprintf(text, sizeof text, "Can't start %s: %s", game->name, error);
			lm_app_notify(app, text);
		}
		break;
	}
	case LM_ACT_PLUGINS:
		open_plugins(app);
		break;
	case LM_ACT_DOWNLOAD: {
		lm_page *opened = lm_app_push_page(app, DOWNLOAD_TITLE, 0);
		if (opened)
			fill_download(app, opened);
		break;
	}
	case LM_ACT_NETGAME: {
		if (item.arg < 0 || (size_t)item.arg >= app->net_count)
			break;
		const lm_app_netgame *net = &app->net[item.arg];
		memcpy(app->net_open_id, net->game.id, sizeof app->net_open_id);
		lm_page *opened = lm_app_push_page(app, net->game.title, 0);
		if (opened) {
			app->net_page_id = opened->id;
			fill_netgame(app, opened);
		}
		break;
	}
	case LM_ACT_NETGAME_GET: {
		const lm_app_netgame *net = net_find(app, app->net_open_id);
		if (net == NULL || net->gone_ms)
			break;
		char text[LM_LABEL_BYTES + 16];
		snprintf(text, sizeof text, "Downloading %s", net->game.title);
		lm_log("gameshare: downloading %s", net->game.title);
		lm_gameshare_request(app->gameshare, net->game.id);
		lm_app_notify(app, text);
		lm_app_close_page(app, page->id);
		app->net_page_id = 0;
		app->download_poll_ms = 0;
		break;
	}
	case LM_ACT_DOWNLOAD_STOP:
		lm_gameshare_cancel(app->gameshare);
		lm_app_notify(app, "Download stopped");
		lm_app_close_page(app, page->id);
		break;
	case LM_ACT_SYSTEM:
		open_system(app);
		break;
	case LM_ACT_EXIT:
		lm_app_exit(app);
		break;
	default:
		if (!lm_settings_activate(app, page, &item) && !lm_files_activate(app, page, &item) &&
			!lm_editor_activate(app, page, &item) && !lm_music_activate(app, page, &item) &&
			!lm_theme_activate(app, page, &item))
			lm_folders_activate(app, page, &item);
		break;
	}
}

static void go_back(lm_app *app)
{
	lm_page *page = lm_app_top(app);
	if (page == NULL || app->depth <= 1)
		return;
	if (page->lua && app->lua && lm_lua_back(app->lua, page->id))
		return;
	/* The plugin's handler may have closed it already. */
	if (lm_app_find_page(app, page->id))
		lm_app_close_page(app, page->id);
}

static void move(lm_page *page, long by)
{
	if (page->count == 0)
		return;
	const long count = (long)page->count;
	long selected = (long)page->selected + by;
	if (by == 1 || by == -1)
		selected = (selected + count) % count;
	else if (selected < 0)
		selected = 0;
	else if (selected >= count)
		selected = count - 1;
	page->selected = (size_t)selected;
}

static void handle(lm_app *app, uint32_t pressed)
{
	lm_page *page = lm_app_top(app);
	if (page == NULL)
		return;
	if (lm_music_press(app, page, pressed) || lm_theme_press(app, page, pressed))
		return;
	const int games = page->kind == LM_PAGE_GAMES;
	/* As covers, the games are a row: left and right move one, up and down do nothing. */
	const int row = games && app->covers;
	if ((pressed & LM_IN_UP) && !row)
		move(page, -1);
	if ((pressed & LM_IN_DOWN) && !row)
		move(page, 1);
	if (pressed & LM_IN_LEFT)
		move(page, row ? -1 : -LM_PAGE_STEP);
	if (pressed & LM_IN_RIGHT)
		move(page, row ? 1 : LM_PAGE_STEP);
	/* On the games, LB and RB go through the categories. */
	if (pressed & LM_IN_LB) {
		if (games)
			change_category(app, page, -1);
		else
			move(page, -LM_PAGE_STEP);
	}
	if (pressed & LM_IN_RB) {
		if (games)
			change_category(app, page, 1);
		else
			move(page, LM_PAGE_STEP);
	}
	if (pressed & LM_IN_A)
		activate(app, page);
	else if (pressed & LM_IN_B) {
		if (!lm_folders_back(app, page) && !lm_files_back(app, page) && !lm_editor_back(app, page) &&
			!lm_theme_back(app, page))
			go_back(app);
	}
	else if ((pressed & LM_IN_Y) && games) {
		app->show_all = !app->show_all;
		page->selected = 0;
		lm_log("games: %s", app->show_all ? "all" : "favorites");
		fill_games(app, page);
	} else if ((pressed & LM_IN_X) && games)
		toggle_favorite(app, page);
	else if ((pressed & LM_IN_START) && app->depth == 1)
		lm_settings_open(app);
	else if ((pressed & LM_IN_BACK) && app->depth == 1)
		lm_music_open(app);
	else if ((pressed & LM_IN_X) && page->kind == LM_PAGE_BROWSE)
		lm_folders_mark(app, page);
	else if (pressed & LM_IN_X) {
		if (!lm_files_mark(app, page))
			lm_editor_save_key(app, page);
	} else if (pressed & LM_IN_Y) {
		if (!lm_files_actions(app, page))
			lm_editor_line_actions(app, page);
	}
}

void lm_app_press(lm_app *app, uint32_t buttons)
{
	handle(app, buttons);
}

/* Set-up */

static char *trim(char *text)
{
	while (isspace((unsigned char)*text))
		text++;
	char *end = text + strlen(text);
	while (end > text && isspace((unsigned char)end[-1]))
		*--end = '\0';
	return text;
}

/* lumen.ini: "scan = <folder>" lines, one per game folder, "scan =" alone for none; '#' or ';' starts a comment.
 * System > Game folders writes the scan lines (lm_folders.c). */
static void read_config(lm_app *app)
{
	char path[LM_PATH_BYTES];
	if (lm_path_join(path, sizeof path, app->base, "lumen.ini") != 0)
		return;
	FILE *file = fopen(path, "r");
	if (file == NULL) {
		lm_log("config: no %s, using the defaults", path);
		return;
	}
	char line[LM_PATH_BYTES + 32];
	while (fgets(line, sizeof line, file)) {
		char *text = trim(line);
		if (*text == '#' || *text == ';' || *text == '\0')
			continue;
		char *equals = strchr(text, '=');
		if (equals == NULL)
			continue;
		*equals = '\0';
		const char *key = trim(text);
		const char *value = trim(equals + 1);
		if (strcmp(key, "music") == 0) {
			lm_music_add_root(app, value);
		} else if (strcmp(key, "scan") == 0) {
			app->scan_set = 1;
			if (*value && lm_library_add_root(&app->library, value) != 0)
				lm_log("config: too many scan folders, %s left out", value);
		} else if (!lm_gameshare_read(&app->gameshare_config, key, value) &&
			!lm_settings_read(app->settings, key, value) && !lm_theme_read(&app->theme, key, value)) {
			lm_log("config: unknown setting %s", key);
		}
	}
	fclose(file);
}

static void default_roots(lm_app *app)
{
	if (strcmp(lm_platform_name, "xbox360") == 0) {
		/* Content\0000000000000000 is where the console keeps the arcade and Games on Demand titles it downloads. */
		static const char *const roots[] = { "hdd:\\Games", "hdd:\\Apps", "hdd:\\Content\\0000000000000000", "usb0:\\Games",
			"usb1:\\Games" };
		for (size_t i = 0; i < sizeof roots / sizeof roots[0]; i++)
			lm_library_add_root(&app->library, roots[i]);
	} else {
		char games[LM_PATH_BYTES];
		if (lm_path_join(games, sizeof games, app->base, "games") == 0)
			lm_library_add_root(&app->library, games);
	}
}

int lm_app_init(lm_app *app, const char *base)
{
	memset(app, 0, sizeof *app);
	snprintf(app->base, sizeof app->base, "%s", base);
	app->now_ms = lm_now_ms();
	lm_log("lumen %s on %s, from %s", LM_VERSION, lm_platform_name, app->base);
	lm_settings_init(app->settings);
	lm_theme_init(&app->theme);
	lm_gameshare_config_init(&app->gameshare_config);
	read_config(app);
	app->dev = lm_dev_start(app->base);
	app->covers = app->settings[LM_SET_GAMES_VIEW] == 1;
	if (!app->scan_set)
		default_roots(app);
	if (!app->music_set)
		lm_music_default_roots(app);
	open_db(app);
	load_library(app);
	/* The main screen: the favorites, or every game when there are none yet. */
	lm_page *games = lm_app_push_page(app, "Favorites", 0);
	if (games == NULL)
		return -1;
	games->kind = LM_PAGE_GAMES;
	app->category = -1;
	app->show_all = 1;
	for (size_t i = 0; i < app->library.count; i++)
		if (app->library.games[i].favorite)
			app->show_all = 0;
	app->disc = lm_disc_open(lm_disc_root());
	lm_app_gameshare_apply(app);
	app->lua = lm_lua_open(app);
	if (app->lua) {
		lm_lua_load_plugins(app->lua);
		lm_lua_read_menu(app->lua);
	} else {
		lm_app_notify(app, "Lua didn't start: plugins are off");
	}
	fill_games(app, games);
	return 0;
}

int lm_app_launch(lm_app *app, const char *path, char *error, size_t error_bytes)
{
	if (strcmp(path, LM_MUSIC_CD_PATH) == 0) {
		snprintf(error, error_bytes, "a music CD plays in Music, not as a game");
		return -1;
	}
	if (app->system_ui) {
		snprintf(app->pending_launch, sizeof app->pending_launch, "%s", path);
		lm_log("launch: %s, once the Guide closes", path);
		return 0;
	}
	if (lm_gameshare_busy(app->gameshare) &&
		(strcmp(app->confirm_launch, path) != 0 || app->now_ms >= app->confirm_until_ms)) {
		snprintf(app->confirm_launch, sizeof app->confirm_launch, "%s", path);
		app->confirm_until_ms = app->now_ms + CONFIRM_LAUNCH_MS;
		snprintf(error, error_bytes, "a download is running. Start it again to stop the download");
		lm_log("launch: %s waits, as a download is running", path);
		return -1;
	}
	app->confirm_launch[0] = '\0';
	lm_log("launch: %s", path);
	lm_music_stop(app);
	/* Nothing is shared while a game runs. */
	lm_gameshare_stop(app->gameshare);
	app->gameshare = NULL;
	/* A package isn't a .xex: what it holds is started from inside it. */
	lm_stfs_info package;
	char why[LM_LABEL_BYTES];
	const int is_package = lm_stfs_read(path, &package, why, sizeof why) == 0;
	const uint32_t content_type = package.content_type;
	lm_stfs_info_free(&package);
	const int result = is_package ?
		lm_launch_package(path, content_type == LM_CONTENT_XBOX ? "default.xbe" : "default.xex", error, error_bytes) :
		lm_launch(path, error, error_bytes);
	lm_app_gameshare_apply(app);
	return result;
}

void lm_app_exit(lm_app *app)
{
	if (app->system_ui) {
		app->pending_exit = 1;
		lm_log("exit: once the Guide closes");
		return;
	}
	lm_log("exit: to the Xbox dashboard");
	lm_gameshare_stop(app->gameshare);
	app->gameshare = NULL;
	lm_exit();
}

void lm_app_gameshare_apply(lm_app *app)
{
	const int on = app->settings[LM_SET_GAMESHARE] == 1;
	if (on && app->gameshare == NULL) {
		app->gameshare = lm_gameshare_start(&app->gameshare_config, &app->library, app->base);
	} else if (!on && app->gameshare) {
		lm_gameshare_stop(app->gameshare);
		app->gameshare = NULL;
	}
}

void lm_app_gameshare_restart(lm_app *app)
{
	if (app->gameshare == NULL)
		return;
	if (lm_gameshare_busy(app->gameshare)) {
		lm_log("gameshare: the game folders changed during a download; shared as they were until Lumen starts again");
		return;
	}
	lm_gameshare_stop(app->gameshare);
	app->gameshare = NULL;
	lm_app_gameshare_apply(app);
}

/* The music CD in the library, named as its details have it. */
static void set_cd_game(lm_app *app, int tracks)
{
	lm_game game;
	memset(&game, 0, sizeof game);
	snprintf(game.path, sizeof game.path, "%s", LM_MUSIC_CD_PATH);
	snprintf(game.dir, sizeof game.dir, "%s", lm_disc_root());
	snprintf(game.folder, sizeof game.folder, "Music CD");
	snprintf(game.given_name, sizeof game.given_name, "%s", app->cd.album[0] ? app->cd.album : "Music CD");
	game.tracks = tracks;
	lm_library_set_disc(&app->library, &game);
}

void lm_app_set_cd_info(lm_app *app, const lm_cd_info *info)
{
	if (app->db && lm_db_set_cd(app->db, info) != 0)
		lm_log("db: the CD's details couldn't be saved");
	if (strcmp(info->disc_id, app->cd.disc_id) != 0)
		return;
	app->cd = *info;
	lm_log("disc: %s is %s by %s", info->disc_id, info->album, info->artist);
	int tracks = 0;
	for (size_t i = 0; i < app->library.count; i++)
		if (strcmp(app->library.games[i].path, LM_MUSIC_CD_PATH) == 0)
			tracks = app->library.games[i].tracks;
	set_cd_game(app, tracks);
	library_changed(app);
	lm_music_disc_changed(app);
	app->art_version++;
}

/* What's in the disc drive changed: its game put in the library, or taken out, and a notification. */
static void disc_changed(lm_app *app, const lm_disc_info *info)
{
	const int had = app->disc_kind != LM_DISC_NONE;
	app->disc_kind = info->kind;
	memset(&app->cd, 0, sizeof app->cd);
	if (info->kind == LM_DISC_AUDIO) {
		snprintf(app->cd.disc_id, sizeof app->cd.disc_id, "%s", info->disc_id);
		lm_log("disc: music CD %s, toc %s", info->disc_id, info->toc_text);
		if (app->db && info->disc_id[0] && lm_db_cd(app->db, info->disc_id, &app->cd) == 0)
			lm_log("disc: %s is %s by %s", info->disc_id, app->cd.album, app->cd.artist);
		set_cd_game(app, info->track_count);
	} else if (info->kind == LM_DISC_360 || info->kind == LM_DISC_XBOX) {
		lm_game game;
		memset(&game, 0, sizeof game);
		snprintf(game.path, sizeof game.path, "%s", info->path);
		snprintf(game.dir, sizeof game.dir, "%s", lm_disc_root());
		snprintf(game.folder, sizeof game.folder, "%s", info->kind == LM_DISC_360 ? "Xbox 360 disc" : "Xbox disc");
		snprintf(game.given_name, sizeof game.given_name, "%s", info->name);
		game.title_id = info->title_id;
		game.media_id = info->media_id;
		game.version = info->version;
		game.disc_number = info->disc_number;
		game.disc_count = info->disc_count;
		lm_library_set_disc(&app->library, &game);
	} else {
		lm_library_set_disc(&app->library, NULL);
	}
	library_changed(app);
	lm_music_disc_changed(app);
	if (app->lua)
		lm_lua_event(app->lua, "disc");
	char text[LM_LABEL_BYTES + 16];
	if (info->kind == LM_DISC_360 || info->kind == LM_DISC_XBOX)
		snprintf(text, sizeof text, "Disc: %s", app->library.games[0].name);
	else if (info->kind == LM_DISC_OTHER)
		snprintf(text, sizeof text, "The disc in the drive isn't a game");
	else if (info->kind == LM_DISC_AUDIO)
		snprintf(text, sizeof text, "Music CD: %d track%s, in Music", info->track_count,
			info->track_count == 1 ? "" : "s");
	else if (had)
		snprintf(text, sizeof text, "The disc is out");
	else
		return;
	lm_log("disc: %s", text);
	lm_app_notify(app, text);
}

/* A launch or an exit asked for while the Guide showed, done once it's closed. */
static void after_guide(lm_app *app)
{
	if (app->system_ui)
		return;
	if (app->pending_launch[0]) {
		char path[LM_PATH_BYTES], error[LM_LABEL_BYTES];
		snprintf(path, sizeof path, "%s", app->pending_launch);
		app->pending_launch[0] = '\0';
		if (lm_app_launch(app, path, error, sizeof error) != 0)
			lm_app_notify(app, error);
	} else if (app->pending_exit) {
		app->pending_exit = 0;
		lm_app_exit(app);
	}
}

void lm_app_ask_text(lm_app *app, const char *title, const char *initial, size_t max_bytes, lm_text_done done, int arg,
	const char *path)
{
	if (app->ask.active || lm_text_ask(title, initial, max_bytes) != 0) {
		lm_app_notify(app, "Can't ask for text now");
		done(app, NULL, arg, path);
		return;
	}
	app->ask.active = 1;
	app->ask.done = done;
	app->ask.arg = arg;
	snprintf(app->ask.path, sizeof app->ask.path, "%s", path ? path : "");
}

/* The text asked for, once given; 1 while it's still being typed. */
static int poll_ask(lm_app *app)
{
	if (!app->ask.active)
		return 0;
	char text[1024];
	const int answer = lm_text_answer(text, sizeof text);
	if (answer == 0)
		return 1;
	app->ask.active = 0;
	char path[LM_PATH_BYTES];
	snprintf(path, sizeof path, "%s", app->ask.path);
	app->ask.done(app, answer == 1 ? text : NULL, app->ask.arg, path);
	return 0;
}

/* A restart the development server was asked for: lumen-update.xex when a new build came, which puts itself in place
 * of lumen.xex and starts that (src/xbox/main.cpp), else lumen.xex again. */
static void dev_restart(lm_app *app)
{
	char path[LM_PATH_BYTES], error[LM_LABEL_BYTES];
	struct stat info;
	if (lm_path_join(path, sizeof path, app->base, "lumen-update.xex") != 0 || stat(path, &info) != 0)
		lm_path_join(path, sizeof path, app->base, "lumen.xex");
	lm_log("dev: restarting as %s", path);
	if (lm_app_launch(app, path, error, sizeof error) != 0) {
		char text[LM_LABEL_BYTES * 2];
		snprintf(text, sizeof text, "Can't restart: %s", error);
		lm_app_notify(app, text);
	}
}

void lm_app_frame(lm_app *app, uint64_t now_ms, uint32_t buttons)
{
	app->now_ms = now_ms;
	app->system_ui = lm_system_ui_open();
	after_guide(app);
	lm_disc_info disc;
	if (app->disc && lm_disc_poll(app->disc, &disc))
		disc_changed(app, &disc);
	/* While text is asked for, the platform's keyboard has the controller; buttons held then don't press after. */
	if (poll_ask(app)) {
		app->held = buttons;
		if (app->lua)
			lm_lua_tick(app->lua);
		return;
	}
	uint32_t pressed = buttons & ~app->held;
	const uint32_t repeating = buttons & REPEATING;
	if (pressed & REPEATING)
		app->repeat_at_ms = now_ms + REPEAT_DELAY_MS;
	else if (repeating && repeating == (app->held & REPEATING) && now_ms >= app->repeat_at_ms) {
		pressed |= repeating;
		app->repeat_at_ms = now_ms + REPEAT_EVERY_MS;
	}
	app->held = buttons;
	/* Each part's time, for a frame slow enough to log. */
	uint64_t mark = lm_now_ms(), took[6];
	handle(app, pressed);
	took[0] = lm_now_ms() - mark, mark += took[0];
	if (app->scan_job && lm_library_scan_done(app->scan_job))
		finish_scan(app);
	took[1] = lm_now_ms() - mark, mark += took[1];
	poll_download(app);
	if (lm_dev_restart_wanted(app->dev))
		dev_restart(app);
	took[2] = lm_now_ms() - mark, mark += took[2];
	lm_files_frame(app);
	lm_music_frame(app);
	took[3] = lm_now_ms() - mark, mark += took[3];
	if (app->lua)
		lm_lua_tick(app->lua);
	took[4] = lm_now_ms() - mark, mark += took[4];
	if (app->menu_dirty) {
		app->menu_dirty = 0;
		if (app->lua)
			lm_lua_read_menu(app->lua);
		lm_settings_refresh(app);
	}
	took[5] = lm_now_ms() - mark;
	const uint64_t total = took[0] + took[1] + took[2] + took[3] + took[4] + took[5];
	if (total >= SLOW_FRAME_MS)
		lm_log("slow frame: the core took %u ms: buttons %u, scan %u, game share %u, files and music %u, plugins %u, "
			   "menu %u", (unsigned)total, (unsigned)took[0], (unsigned)took[1], (unsigned)took[2], (unsigned)took[3],
			(unsigned)took[4], (unsigned)took[5]);
}

void lm_app_free(lm_app *app)
{
	lm_gameshare_stop(app->gameshare);
	app->gameshare = NULL;
	lm_dev_stop(app->dev);
	app->dev = NULL;
	lm_library_scan_cancel(app->scan_job);
	app->scan_job = NULL;
	free(app->net);
	app->net = NULL;
	app->net_count = 0;
	lm_music_free(app);
	if (app->lua)
		lm_lua_close(app->lua);
	app->lua = NULL;
	while (app->depth)
		free_page(app->stack[--app->depth]);
	free(app->menu);
	lm_folders_free(app);
	lm_files_free(app);
	lm_editor_free(app);
	lm_library_free(&app->library);
	lm_disc_close(app->disc);
	app->disc = NULL;
	lm_db_close(app->db);
	app->db = NULL;
}
