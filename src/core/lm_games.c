#include "lm_games.h"

#include <stdio.h>
#include <string.h>

#include "lm_app.h"
#include "lm_db.h"
#include "lm_disc.h"
#include "lm_lua.h"
#include "lm_netgames.h"
#include "lm_platform.h"
#include "lm_settings.h"
#include "lm_system.h"

/* The main screen */

/* text, with " · " before it when out has something already. */
static void append_part(char *out, size_t out_bytes, const char *text)
{
	const size_t used = strlen(out);
	snprintf(out + used, out_bytes - used, "%s%s", used ? " \xC2\xB7 " : "", text);
}

/* What a category is called: a game kind's label, "Folder games" for those in folders, nothing for every kind. */
const char *lm_games_category_name(int category)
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
void lm_games_fill(lm_app *app, lm_page *page)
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
		lm_netgames_fill(app, page);
		return;
	}
	lm_page_clear(page);
	snprintf(page->title, sizeof page->title, "%s%s%s", app->show_all ? "All games" : "Favorites",
		app->category < 0 ? "" : " \xC2\xB7 ", lm_games_category_name(app->category));
	size_t select = 0;
	for (size_t i = 0; i < app->library.count; i++) {
		const lm_game *game = &app->library.games[i];
		if (!shown(app, game))
			continue;
		if (!download_added && game->kind != LM_GAME_DISC) {
			if (was_download)
				select = page->count;
			lm_netgames_add_download(app, page);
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
		/* The game selected before; on a page filled for the first time, the game launched last. */
		if ((int)i == was || (was < 0 && !was_download && strcmp(game->path, app->last_launched) == 0))
			select = page->count;
		lm_page_add(page, game->name, detail, LM_ACT_LAUNCH, (int)i);
	}
	if (!download_added) {
		if (was_download)
			select = page->count;
		lm_netgames_add_download(app, page);
	}
	page->selected = select;
	if (app->show_all)
		snprintf(page->empty, sizeof page->empty, "No games found. Start, then Game folders, says where Lumen looks.");
	else
		snprintf(page->empty, sizeof page->empty, "No favorites yet: X on a game adds it. Y shows all games.");
	lm_page_clamp(page);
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
	lm_games_fill(app, page);
}

void lm_games_start(lm_app *app, int refill)
{
	static const int CATEGORIES[] = { -1, -1, LM_GAME_GOD, LM_GAME_ARCADE, LM_GAME_XBOX, LM_GAME_XEX };
	const int choice = app->settings[LM_SET_MAIN_SCREEN];
	app->category = CATEGORIES[choice];
	app->show_all = 1;
	if (choice == 0)
		for (size_t i = 0; i < app->library.count; i++)
			if (app->library.games[i].favorite)
				app->show_all = 0;
	for (size_t i = 0; refill && i < app->depth; i++) {
		if (app->stack[i]->kind == LM_PAGE_GAMES) {
			app->stack[i]->selected = 0;
			lm_games_fill(app, app->stack[i]);
		}
	}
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
	lm_log("games: %s", app->category < 0 ? "every kind" : lm_games_category_name(app->category));
	lm_games_fill(app, page);
}

int lm_games_press(lm_app *app, lm_page *page, unsigned pressed)
{
	if (page->kind != LM_PAGE_GAMES)
		return 0;
	unsigned used = 0;
	/* LB and RB go through the categories. */
	if (pressed & LM_IN_LB)
		change_category(app, page, -1), used |= LM_IN_LB;
	if (pressed & LM_IN_RB)
		change_category(app, page, 1), used |= LM_IN_RB;
	/* Y shows every game or the favorites, X makes one a favorite or not; after A or B, as they're first. */
	if (!(pressed & (LM_IN_A | LM_IN_B))) {
		if (pressed & LM_IN_Y) {
			app->show_all = !app->show_all;
			page->selected = 0;
			lm_log("games: %s", app->show_all ? "all" : "favorites");
			lm_games_fill(app, page);
			used |= LM_IN_Y;
		} else if (pressed & LM_IN_X) {
			toggle_favorite(app, page);
			used |= LM_IN_X;
		}
	}
	return (int)used;
}

/* The library */

/* The library changed: the games filled again, and the Settings page's counts. */
void lm_games_changed(lm_app *app)
{
	lm_gameshare_set_names(app->gameshare, &app->library);
	for (size_t i = 0; i < app->depth; i++)
		if (app->stack[i]->kind == LM_PAGE_GAMES)
			lm_games_fill(app, app->stack[i]);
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

/* The games scanned again now, any background scan thrown away, as this one's newer; saved, shown, and the plugins
 * told. */
void lm_games_scan(lm_app *app, int notify)
{
	lm_library_scan_cancel(app->scan_job);
	app->scan_job = NULL;
	scan(app);
	if (notify) {
		char text[64];
		snprintf(text, sizeof text, "%u game%s found", (unsigned)app->library.count, app->library.count == 1 ? "" : "s");
		lm_app_notify(app, text);
		/* Covers looked for again too, for any put in place since. */
		app->art_version++;
	}
	lm_games_changed(app);
	lm_system_refresh(app);
	if (app->lua)
		lm_lua_event(app->lua, "library");
}

void lm_app_rescan(lm_app *app)
{
	lm_games_scan(app, 1);
}

int lm_app_set_title(lm_app *app, uint32_t title_id, const char *name)
{
	if (app->db == NULL || lm_db_set_title(app->db, title_id, name, LM_TITLE_PLUGIN, NULL, 0) != 0)
		return -1;
	lm_library_resolve(&app->library);
	lm_games_changed(app);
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
	lm_games_changed(app);
	lm_system_refresh(app);
	if (app->lua)
		lm_lua_event(app->lua, "library");
}

void lm_games_load(lm_app *app)
{
	open_db(app);
	if (app->db)
		lm_db_last_launched(app->db, app->last_launched, sizeof app->last_launched);
	load_library(app);
}

void lm_games_poll(lm_app *app)
{
	if (app->scan_job && lm_library_scan_done(app->scan_job))
		finish_scan(app);
}

/* The disc drive */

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
	lm_games_changed(app);
	lm_music_disc_changed(app);
	app->art_version++;
}

/* What's in the disc drive changed: its game put in the library, or taken out, and a notification. */
void lm_games_disc_changed(lm_app *app, const lm_disc_info *info)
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
	lm_games_changed(app);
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
