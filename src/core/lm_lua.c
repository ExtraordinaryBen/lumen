#include "lm_lua.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "lauxlib.h"
#include "lua.h"
#include "lualib.h"

#include "lm_app.h"
#include "lm_clock.h"
#include "lm_disc.h"
#include "lm_db.h"
#include "lm_http.h"
#include "lm_native.h"
#include "lm_package.h"
#include "lm_platform.h"
#include "lm_resolve.h"
#include "lm_exif.h"
#include "lm_tags.h"
#include "lm_xex.h"

#ifndef LUMEN_NO_LUASOCKET
int luaopen_socket_core(lua_State *L);
int luaopen_mime_core(lua_State *L);
#endif

enum {
	/* The instruction hook's period, and how many periods one call into Lua may take: about 200 million
	 * instructions, a few seconds on the console. */
	HOOK_EVERY = 1000000,
	BUDGET_PERIODS = 200,
};

static const char prelude[] = {
#embed "prelude.lua"
	, '\0'
};

struct lm_lua {
	lua_State *L;
	lm_app *app;
	/* The lumen table, in the registry. */
	int lumen;
	unsigned periods;
	/* For lumen.http; NULL when curl couldn't start. */
	lm_http *http;
	/* For lumen.resolve. */
	lm_resolver *resolver;
	/* For lumen.native. */
	lm_natives *natives;
	/* lumen.ask's question: asking while one is out, then answered, with the text, or cancelled (text NULL). The id
	 * goes up with each, so an answer for a state reloaded since isn't taken for this one's. */
	int asking, answered;
	unsigned ask_id;
	char *answer;
};

/* Each Lua state's ask id starts apart from the last's, so a reload's new state can't take an old answer. */
static unsigned next_ask_id = 1;

static struct lm_lua *lua_of(lua_State *L)
{
	return *(struct lm_lua **)lua_getextraspace(L);
}

/* Each HOOK_EVERY instructions; past the budget, the running code fails. The count starts over, so each runaway
 * plugin gets one budget, and the next task isn't failed for the one before it. */
static void budget_hook(lua_State *L, lua_Debug *debug)
{
	(void)debug;
	struct lm_lua *lua = lua_of(L);
	if (++lua->periods < BUDGET_PERIODS)
		return;
	lua->periods = 0;
	luaL_error(L, "ran too long without returning to the dashboard (over %d million instructions)",
		BUDGET_PERIODS * HOOK_EVERY / 1000000);
}

/* The C primitives prelude.lua builds on */

static int c_log(lua_State *L)
{
	lm_log("lua: %s", luaL_checkstring(L, 1));
	return 0;
}

static int c_notify(lua_State *L)
{
	lm_app_notify(lua_of(L)->app, luaL_checkstring(L, 1));
	return 0;
}

static int c_now(lua_State *L)
{
	lua_pushinteger(L, (lua_Integer)lm_now_ms());
	return 1;
}

static int c_launch(lua_State *L)
{
	const char *path = luaL_checkstring(L, 1);
	char error[LM_LABEL_BYTES];
	lm_log("launch: for a plugin");
	if (lm_app_launch(lua_of(L)->app, path, error, sizeof error) == 0) {
		lua_pushboolean(L, 1);
		return 1;
	}
	lua_pushnil(L);
	lua_pushstring(L, error);
	return 2;
}

static int c_address(lua_State *L)
{
	char text[64];
	if (lm_address(text, sizeof text) != 0)
		lua_pushnil(L);
	else
		lua_pushstring(L, text);
	return 1;
}

/* A game as plugins see it, as lumen.games() lists them and lumen.game_action's functions are given it. */
static void push_game(lua_State *L, const lm_game *game)
{
	lua_createtable(L, 0, 12);
	lua_pushstring(L, game->name);
	lua_setfield(L, -2, "name");
	lua_pushstring(L, game->folder);
	lua_setfield(L, -2, "folder");
	lua_pushstring(L, game->dir);
	lua_setfield(L, -2, "dir");
	lua_pushstring(L, lm_game_kind_name(game->kind));
	lua_setfield(L, -2, "kind");
	lua_pushstring(L, game->path);
	lua_setfield(L, -2, "path");
	if (game->kind == LM_GAME_XEX) {
		lua_pushstring(L, game->path);
		lua_setfield(L, -2, "xex");
	}
	if (game->title_id) {
		char text[32];
		snprintf(text, sizeof text, "%08X", (unsigned)game->title_id);
		lua_pushstring(L, text);
		lua_setfield(L, -2, "title_id");
		lm_xex_version_text(game->version, text, sizeof text);
		lua_pushstring(L, text);
		lua_setfield(L, -2, "version");
		lua_pushinteger(L, game->disc_number);
		lua_setfield(L, -2, "disc");
		lua_pushinteger(L, game->disc_count);
		lua_setfield(L, -2, "discs");
	}
	lua_pushboolean(L, game->favorite);
	lua_setfield(L, -2, "favorite");
}

/* tags(path): a music file's tags, { title, artist, album, album_artist, track, disc, picture }, each there when the file
 * says it (picture true when it holds one); nil when it has none. */
static int c_tags(lua_State *L)
{
	lm_tags tags;
	if (lm_tags_read(luaL_checkstring(L, 1), &tags) != 0)
		return 0;
	lua_createtable(L, 0, 7);
	const struct {
		const char *key;
		const char *value;
	} texts[] = { { "title", tags.title }, { "artist", tags.artist }, { "album", tags.album },
		{ "album_artist", tags.album_artist } };
	for (size_t i = 0; i < sizeof texts / sizeof texts[0]; i++) {
		if (texts[i].value[0]) {
			lua_pushstring(L, texts[i].value);
			lua_setfield(L, -2, texts[i].key);
		}
	}
	if (tags.track) {
		lua_pushinteger(L, tags.track);
		lua_setfield(L, -2, "track");
	}
	if (tags.disc) {
		lua_pushinteger(L, tags.disc);
		lua_setfield(L, -2, "disc");
	}
	lua_pushboolean(L, tags.picture_bytes > 0);
	lua_setfield(L, -2, "picture");
	return 1;
}

/* exif(path): a JPEG's EXIF, { orientation, taken, make, model, width, height }, each there when the file says it; nil
 * when it has none. */
static int c_exif(lua_State *L)
{
	lm_exif exif;
	if (lm_exif_read(luaL_checkstring(L, 1), &exif) != 0)
		return 0;
	lua_createtable(L, 0, 6);
	lua_pushinteger(L, exif.orientation);
	lua_setfield(L, -2, "orientation");
	const struct {
		const char *key;
		const char *value;
	} texts[] = { { "taken", exif.taken }, { "make", exif.make }, { "model", exif.model } };
	for (size_t i = 0; i < sizeof texts / sizeof texts[0]; i++) {
		if (texts[i].value[0]) {
			lua_pushstring(L, texts[i].value);
			lua_setfield(L, -2, texts[i].key);
		}
	}
	if (exif.width) {
		lua_pushinteger(L, exif.width);
		lua_setfield(L, -2, "width");
	}
	if (exif.height) {
		lua_pushinteger(L, exif.height);
		lua_setfield(L, -2, "height");
	}
	return 1;
}

static int c_games(lua_State *L)
{
	const lm_library *library = &lua_of(L)->app->library;
	lua_createtable(L, (int)library->count, 0);
	for (size_t i = 0; i < library->count; i++) {
		push_game(L, &library->games[i]);
		lua_rawseti(L, -2, (lua_Integer)i + 1);
	}
	return 1;
}

/* lumen.network(): the games on the network Game Share sees, those whose console has gone in the last minute with
 * gone = true. */
static int c_network(lua_State *L)
{
	const lm_app *app = lua_of(L)->app;
	static const char *const KINDS[] = { "folder", "god", "arcade", "xbox", "xbe" };
	lua_createtable(L, (int)app->net_count, 0);
	for (size_t i = 0; i < app->net_count; i++) {
		const lm_netgame *game = &app->net[i].game;
		lua_createtable(L, 0, 7);
		lua_pushstring(L, game->title);
		lua_setfield(L, -2, "name");
		lua_pushstring(L, KINDS[game->content_type == 0x00007000 ? 1 : game->content_type == 0x000D0000 ? 2 :
			game->content_type == 0x00005000 ? 3 : game->xbe ? 4 : 0]);
		lua_setfield(L, -2, "kind");
		lua_pushinteger(L, (lua_Integer)game->size);
		lua_setfield(L, -2, "size");
		lua_pushinteger(L, (lua_Integer)game->seeders);
		lua_setfield(L, -2, "consoles");
		lua_pushboolean(L, app->net[i].gone_ms != 0);
		lua_setfield(L, -2, "gone");
		lua_pushboolean(L, game->local);
		lua_setfield(L, -2, "here");
		if (game->title_id) {
			char text[16];
			snprintf(text, sizeof text, "%08X", (unsigned)game->title_id);
			lua_pushstring(L, text);
			lua_setfield(L, -2, "title_id");
		}
		lua_rawseti(L, -2, (lua_Integer)i + 1);
	}
	return 1;
}

/* A title ID as plugins give it: eight hex digits ("4D5307E6"), or a number. */
static uint32_t check_title_id(lua_State *L, int index)
{
	if (lua_type(L, index) == LUA_TNUMBER) {
		const lua_Integer id = luaL_checkinteger(L, index);
		luaL_argcheck(L, id > 0 && id <= 0xFFFFFFFF, index, "not a title ID");
		return (uint32_t)id;
	}
	const char *text = luaL_checkstring(L, index);
	char *end = NULL;
	const unsigned long id = strtoul(text, &end, 16);
	luaL_argcheck(L, strlen(text) == 8 && *end == '\0' && id != 0, index, "not a title ID (eight hex digits)");
	return (uint32_t)id;
}

/* title(id): the title's name from the database, or nil. */
static int c_title(lua_State *L)
{
	const uint32_t id = check_title_id(L, 1);
	lm_app *app = lua_of(L)->app;
	char name[LM_NAME_BYTES];
	if (app->db == NULL || lm_db_title_name(app->db, id, name, sizeof name) != 0)
		return 0;
	lua_pushstring(L, name);
	return 1;
}

/* set_title(id, name): names a title; true, or nil and why. */
static int c_set_title(lua_State *L)
{
	const uint32_t id = check_title_id(L, 1);
	const char *name = luaL_checkstring(L, 2);
	luaL_argcheck(L, name[0] != '\0', 2, "an empty name");
	if (lm_app_set_title(lua_of(L)->app, id, name) != 0) {
		lua_pushnil(L);
		lua_pushstring(L, "the database isn't open");
		return 2;
	}
	lua_pushboolean(L, 1);
	return 1;
}

/* list(path): { { name = , dir = true|false, size = } ... }, or nil and why. */
static int c_list(lua_State *L)
{
	const char *path = luaL_checkstring(L, 1);
	DIR *dir = opendir(path);
	if (dir == NULL) {
		lua_pushnil(L);
		lua_pushfstring(L, "%s: can't open the folder", path);
		return 2;
	}
	lua_newtable(L);
	lua_Integer n = 0;
	struct dirent *entry;
	while ((entry = readdir(dir)) != NULL) {
		if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0)
			continue;
		char full[LM_PATH_BYTES];
		struct stat info;
		if (lm_path_join(full, sizeof full, path, entry->d_name) != 0 || stat(full, &info) != 0)
			continue;
		lua_createtable(L, 0, 3);
		lua_pushstring(L, entry->d_name);
		lua_setfield(L, -2, "name");
		lua_pushboolean(L, S_ISDIR(info.st_mode));
		lua_setfield(L, -2, "dir");
		lua_pushinteger(L, (lua_Integer)info.st_size);
		lua_setfield(L, -2, "size");
		lua_rawseti(L, -2, ++n);
	}
	closedir(dir);
	return 1;
}

static int c_error(lua_State *L)
{
	struct lm_lua *lua = lua_of(L);
	const char *plugin = luaL_checkstring(L, 1);
	const char *message = luaL_checkstring(L, 2);
	lm_log("plugin %s: error: %s", plugin, message);
	/* The toast and the plugins page get the first line, without the traceback. */
	char first[LM_LABEL_BYTES];
	snprintf(first, sizeof first, "%.*s", (int)strcspn(message, "\n"), message);
	for (size_t i = 0; i < lua->app->plugin_count; i++)
		if (strcmp(lua->app->plugins[i].name, plugin) == 0)
			snprintf(lua->app->plugins[i].message, sizeof lua->app->plugins[i].message, "error: %s", first);
	char text[LM_LABEL_BYTES + 64];
	snprintf(text, sizeof text, "%s: %s", plugin, first);
	lm_app_notify(lua->app, text);
	return 0;
}

/* rows: { { label, detail, actionable, image } ... } into page's items; image a file's full path, or nil. */
static void set_rows(lua_State *L, int index, lm_page *page)
{
	lm_page_clear(page);
	const lua_Integer count = luaL_len(L, index);
	for (lua_Integer i = 1; i <= count; i++) {
		lua_rawgeti(L, index, i);
		lua_rawgeti(L, -1, 1);
		lua_rawgeti(L, -2, 2);
		lua_rawgeti(L, -3, 3);
		lua_rawgeti(L, -4, 4);
		const char *label = lua_tostring(L, -4);
		const char *detail = lua_tostring(L, -3);
		const int actionable = lua_toboolean(L, -2);
		const char *image = lua_tostring(L, -1);
		lm_item *item = lm_page_add(page, label, detail, actionable ? LM_ACT_LUA : LM_ACT_NONE, 0);
		if (item && image && image[0])
			item->image = lm_page_add_image(page, image);
		lua_pop(L, 5);
	}
}

static int c_page_push(lua_State *L)
{
	struct lm_lua *lua = lua_of(L);
	const char *title = luaL_checkstring(L, 1);
	luaL_checktype(L, 2, LUA_TTABLE);
	lm_page *page = lm_app_push_page(lua->app, title, 1);
	if (page == NULL)
		return luaL_error(L, "too many pages open");
	set_rows(L, 2, page);
	if (lua_isstring(L, 3))
		snprintf(page->empty, sizeof page->empty, "%s", lua_tostring(L, 3));
	if (lua_isstring(L, 4))
		snprintf(page->picture, sizeof page->picture, "%s", lua_tostring(L, 4));
	lm_page_changed(page);
	lua_pushinteger(L, page->id);
	return 1;
}

/* page_picture(id, path): the picture beside the page's list, a file's full path, or nil for none. */
static int c_page_picture(lua_State *L)
{
	lm_page *page = lm_app_find_page(lua_of(L)->app, (int)luaL_checkinteger(L, 1));
	if (page == NULL || !page->lua)
		return 0;
	snprintf(page->picture, sizeof page->picture, "%s", lua_isstring(L, 2) ? lua_tostring(L, 2) : "");
	lm_page_changed(page);
	return 0;
}

static int c_page_set(lua_State *L)
{
	lm_page *page = lm_app_find_page(lua_of(L)->app, (int)luaL_checkinteger(L, 1));
	if (page == NULL || !page->lua)
		return 0;
	if (lua_isstring(L, 2))
		snprintf(page->title, sizeof page->title, "%s", lua_tostring(L, 2));
	if (lua_isstring(L, 4))
		snprintf(page->empty, sizeof page->empty, "%s", lua_tostring(L, 4));
	lm_page_changed(page);
	if (lua_istable(L, 3)) {
		set_rows(L, 3, page);
		/* Fewer rows than before: the last selected rather than none. */
		lm_page_clamp(page);
	}
	return 0;
}

static int c_page_selected(lua_State *L)
{
	lm_page *page = lm_app_find_page(lua_of(L)->app, (int)luaL_checkinteger(L, 1));
	if (page == NULL || page->count == 0)
		return 0;
	lua_pushinteger(L, (lua_Integer)page->selected + 1);
	return 1;
}

static int c_page_close(lua_State *L)
{
	struct lm_lua *lua = lua_of(L);
	const int id = (int)luaL_checkinteger(L, 1);
	lm_page *page = lm_app_find_page(lua->app, id);
	if (page && page->lua)
		lm_app_close_page(lua->app, id);
	return 0;
}

static int c_menu_changed(lua_State *L)
{
	lua_of(L)->app->menu_dirty = 1;
	return 0;
}

/* mkdir(path): makes a folder; true when it's there, as made or as it was, or nil and why. */
static int c_mkdir(lua_State *L)
{
	const char *path = luaL_checkstring(L, 1);
	struct stat info;
	if (mkdir(path, 0755) != 0 && (stat(path, &info) != 0 || !S_ISDIR(info.st_mode))) {
		lua_pushnil(L);
		lua_pushfstring(L, "%s: can't make the folder", path);
		return 2;
	}
	lua_pushboolean(L, 1);
	return 1;
}

/* rescan(): scans the game folders again, as X on the games does. */
static int c_rescan(lua_State *L)
{
	lm_log("library: rescanned for a plugin");
	lm_app_rescan(lua_of(L)->app);
	lua_pushinteger(L, (lua_Integer)lua_of(L)->app->library.count);
	return 1;
}

/* setting(key): a setting's value as lumen.ini has it, or nil. */
static int c_setting(lua_State *L)
{
	const char *value = lm_settings_value(lua_of(L)->app->settings, luaL_checkstring(L, 1));
	if (value)
		lua_pushstring(L, value);
	else
		lua_pushnil(L);
	return 1;
}

/* disc(): what's in the disc drive, { kind, ... }, or nil for nothing (or no drive). */
static int c_disc(lua_State *L)
{
	lm_app *app = lua_of(L)->app;
	if (app->disc == NULL)
		return 0;
	lm_disc_info *info = malloc(sizeof *info);
	if (info == NULL)
		return 0;
	lm_disc_current(app->disc, info);
	static const char *const kinds[] = { NULL, "xbox360", "xbox", "other", "audio" };
	if (info->kind == LM_DISC_NONE || (size_t)info->kind >= sizeof kinds / sizeof kinds[0]) {
		free(info);
		return 0;
	}
	lua_createtable(L, 0, 8);
	lua_pushstring(L, kinds[info->kind]);
	lua_setfield(L, -2, "kind");
	if (info->kind == LM_DISC_AUDIO) {
		lua_pushstring(L, info->disc_id);
		lua_setfield(L, -2, "disc_id");
		lua_pushstring(L, info->toc_text);
		lua_setfield(L, -2, "toc");
		lua_pushinteger(L, info->track_count);
		lua_setfield(L, -2, "tracks");
		if (strcmp(app->cd.disc_id, info->disc_id) == 0 && app->cd.album[0]) {
			lua_pushstring(L, app->cd.album);
			lua_setfield(L, -2, "album");
			lua_pushstring(L, app->cd.artist);
			lua_setfield(L, -2, "artist");
		}
	} else if (info->kind != LM_DISC_OTHER) {
		lua_pushstring(L, info->path);
		lua_setfield(L, -2, "path");
		if (info->title_id) {
			char text[16];
			snprintf(text, sizeof text, "%08X", (unsigned)info->title_id);
			lua_pushstring(L, text);
			lua_setfield(L, -2, "title_id");
		}
	}
	free(info);
	return 1;
}

/* The string on top of the stack into out, popped; "" for anything else. A line each in lumen.db: no line breaks. */
static void pop_text(lua_State *L, char *out, size_t bytes)
{
	snprintf(out, bytes, "%s", lua_type(L, -1) == LUA_TSTRING ? lua_tostring(L, -1) : "");
	for (char *c = out; *c; c++)
		if (*c == '\n' || *c == '\r')
			*c = ' ';
	lua_pop(L, 1);
}

static void field_text(lua_State *L, int table, const char *name, char *out, size_t bytes)
{
	lua_getfield(L, table, name);
	pop_text(L, out, bytes);
}

/* set_disc_info(disc_id, { album, artist, year, release, tracks = { titles } }): a music CD's details. */
static int c_set_disc_info(lua_State *L)
{
	const char *disc_id = luaL_checkstring(L, 1);
	luaL_checktype(L, 2, LUA_TTABLE);
	lm_cd_info *info = calloc(1, sizeof *info);
	if (info == NULL)
		return luaL_error(L, "out of memory");
	snprintf(info->disc_id, sizeof info->disc_id, "%s", disc_id);
	field_text(L, 2, "album", info->album, sizeof info->album);
	field_text(L, 2, "artist", info->artist, sizeof info->artist);
	field_text(L, 2, "year", info->year, sizeof info->year);
	field_text(L, 2, "release", info->release, sizeof info->release);
	lua_getfield(L, 2, "tracks");
	if (lua_istable(L, -1)) {
		const int tracks = lua_gettop(L);
		for (int i = 1; i <= LM_CD_MAX_TRACKS && lua_rawgeti(L, tracks, i) != LUA_TNIL; i++) {
			pop_text(L, info->titles[i - 1], LM_CD_NAME_BYTES);
			info->title_count = i;
		}
		/* The nil that ended it, or nothing past the last. */
		if (info->title_count < LM_CD_MAX_TRACKS)
			lua_pop(L, 1);
	}
	lua_pop(L, 1);
	lm_app_set_cd_info(lua_of(L)->app, info);
	free(info);
	lua_pushboolean(L, 1);
	return 1;
}

/* art_changed(): covers may have changed, so the UI looks for them again. */
static int c_art_changed(lua_State *L)
{
	lua_of(L)->app->art_version++;
	return 0;
}

/* store_get(plugin, key): the JSON text the plugin saved under key, or nil. */
static int c_store_get(lua_State *L)
{
	lm_app *app = lua_of(L)->app;
	char *value = app->db ? lm_db_plugin_value(app->db, luaL_checkstring(L, 1), luaL_checkstring(L, 2)) : NULL;
	if (value == NULL)
		return 0;
	lua_pushstring(L, value);
	free(value);
	return 1;
}

/* store_set(plugin, key, json or nil): saved, or removed; true, or nil and why. */
static int c_store_set(lua_State *L)
{
	lm_app *app = lua_of(L)->app;
	const char *plugin = luaL_checkstring(L, 1), *key = luaL_checkstring(L, 2);
	const char *value = luaL_optstring(L, 3, NULL);
	if (app->db == NULL || lm_db_set_plugin_value(app->db, plugin, key, value) != 0) {
		lua_pushnil(L);
		lua_pushstring(L, app->db ? "lumen.db couldn't be written" : "there's no lumen.db");
		return 2;
	}
	lua_pushboolean(L, 1);
	return 1;
}

/* store_keys(plugin): the keys it has saved, sorted. */
static int c_store_keys(lua_State *L)
{
	lm_app *app = lua_of(L)->app;
	char **keys = NULL;
	const long count = app->db ? lm_db_plugin_keys(app->db, luaL_checkstring(L, 1), &keys) : 0;
	lua_createtable(L, count > 0 ? (int)count : 0, 0);
	for (long i = 0; i < count; i++) {
		lua_pushstring(L, keys[i]);
		lua_rawseti(L, -2, i + 1);
		free(keys[i]);
	}
	free(keys);
	return 1;
}

/* The text a plugin asked for, or NULL: kept for lumen.ask to collect, if it's this state's question. */
static void ask_done(lm_app *app, const char *text, int arg, const char *path)
{
	(void)path;
	struct lm_lua *lua = app->lua;
	if (lua == NULL || !lua->asking || (unsigned)arg != lua->ask_id)
		return;
	lua->asking = 0;
	lua->answered = 1;
	free(lua->answer);
	lua->answer = text ? strdup(text) : NULL;
}

/* ask_start(title, initial, max_bytes): the on-screen keyboard; true, or nil and why (another question is out). */
static int c_ask_start(lua_State *L)
{
	struct lm_lua *lua = lua_of(L);
	const char *title = luaL_checkstring(L, 1), *initial = luaL_optstring(L, 2, "");
	const lua_Integer max_bytes = luaL_optinteger(L, 3, 256);
	if (lua->asking || lua->app->ask.active) {
		lua_pushnil(L);
		lua_pushstring(L, "another question is being answered");
		return 2;
	}
	lua->ask_id = next_ask_id++;
	lua->asking = 1;
	lua->answered = 0;
	/* max_bytes is what may be typed; the keyboard's limit counts the terminating zero too. */
	lm_app_ask_text(lua->app, title, initial, max_bytes > 0 && max_bytes < 1023 ? (size_t)max_bytes + 1 : 257, ask_done,
		(int)lua->ask_id, NULL);
	/* Refused at once (done called with NULL): answered, and cancelled. */
	lua_pushboolean(L, 1);
	return 1;
}

/* ask_result(): false while it's being typed; then true and the text, or true and nil when cancelled. */
static int c_ask_result(lua_State *L)
{
	struct lm_lua *lua = lua_of(L);
	if (!lua->answered) {
		lua_pushboolean(L, 0);
		return 1;
	}
	lua->answered = 0;
	lua_pushboolean(L, 1);
	if (lua->answer)
		lua_pushstring(L, lua->answer);
	else
		lua_pushnil(L);
	free(lua->answer);
	lua->answer = NULL;
	return 2;
}

/* about(plugin, description, version, author): what the Plugins page says of it. */
static int c_about(lua_State *L)
{
	lm_app *app = lua_of(L)->app;
	const char *name = luaL_checkstring(L, 1);
	for (size_t i = 0; i < app->plugin_count; i++) {
		lm_plugin *plugin = &app->plugins[i];
		if (strcmp(plugin->name, name) != 0)
			continue;
		snprintf(plugin->description, sizeof plugin->description, "%s", luaL_optstring(L, 2, ""));
		snprintf(plugin->version, sizeof plugin->version, "%s", luaL_optstring(L, 3, ""));
		snprintf(plugin->author, sizeof plugin->author, "%s", luaL_optstring(L, 4, ""));
	}
	return 0;
}

/* gameshare(): Game Share's node, { running, state, name, folder, api }, or nil and why when it's off. */
static int c_gameshare(lua_State *L)
{
	lm_app *app = lua_of(L)->app;
	if (app->gameshare == NULL) {
		lua_pushnil(L);
		lua_pushstring(L, "Game Share is off: turn it on in Settings");
		return 2;
	}
	lm_gameshare_status status;
	lm_gameshare_status_get(app->gameshare, &status);
	lua_createtable(L, 0, 5);
	lua_pushboolean(L, status.running);
	lua_setfield(L, -2, "running");
	lua_pushstring(L, status.state);
	lua_setfield(L, -2, "state");
	lua_pushstring(L, status.name);
	lua_setfield(L, -2, "name");
	lua_pushstring(L, status.folder);
	lua_setfield(L, -2, "folder");
	lua_pushstring(L, status.api);
	lua_setfield(L, -2, "api");
	return 1;
}

/* native_load(path): a native plugin's table of functions, or nil and why. */
static int c_native_load(lua_State *L)
{
	lm_natives *natives = lua_of(L)->natives;
	if (natives == NULL) {
		lua_pushnil(L);
		lua_pushstring(L, "native plugins aren't available");
		return 2;
	}
	return lm_natives_load(L, natives);
}

/* resolve_start(name): a lookup's id, or nil and why. */
static int c_resolve_start(lua_State *L)
{
	const char *name = luaL_checkstring(L, 1);
	lm_resolver *resolver = lua_of(L)->resolver;
	char error[96];
	const int id = resolver ? lm_resolve_start(resolver, name, error, sizeof error) : -1;
	if (id < 0) {
		lua_pushnil(L);
		lua_pushstring(L, resolver ? error : "lookups aren't available");
		return 2;
	}
	lua_pushinteger(L, id);
	return 1;
}

/* resolve_result(id): false while the lookup runs; true and the address, or true, nil and why, once it's done, when
 * it's forgotten. */
static int c_resolve_result(lua_State *L)
{
	const int id = (int)luaL_checkinteger(L, 1);
	lm_resolver *resolver = lua_of(L)->resolver;
	char address[LM_RESOLVE_ADDRESS_BYTES], error[128];
	const int state = resolver ? lm_resolve_poll(resolver, id, address, sizeof address, error, sizeof error) : -1;
	if (state == 0) {
		lua_pushboolean(L, 0);
		return 1;
	}
	lua_pushboolean(L, 1);
	if (state < 0) {
		lua_pushnil(L);
		lua_pushstring(L, "no such lookup");
		return 3;
	}
	lm_resolve_forget(resolver, id);
	if (address[0] == '\0') {
		lua_pushnil(L);
		lua_pushstring(L, error);
		return 3;
	}
	lua_pushstring(L, address);
	return 2;
}

/* resolve_cancel(id): gives up on a lookup. */
static int c_resolve_cancel(lua_State *L)
{
	lm_resolver *resolver = lua_of(L)->resolver;
	if (resolver)
		lm_resolve_forget(resolver, (int)luaL_checkinteger(L, 1));
	return 0;
}

/* http_start(url, options): a request's id, or nil and why. options: method, body, headers ({ name = value }),
 * to, timeout_ms, max_bytes, follow (true unless false). */
static int c_http_start(lua_State *L)
{
	const char *url = luaL_checkstring(L, 1);
	luaL_checktype(L, 2, LUA_TTABLE);
	lm_http *http = lua_of(L)->http;
	if (http == NULL) {
		lua_pushnil(L);
		lua_pushstring(L, "HTTP isn't available");
		return 2;
	}
	lm_http_options options = { 0 };
	lua_getfield(L, 2, "method");
	options.method = luaL_optstring(L, -1, NULL);
	lua_getfield(L, 2, "body");
	options.body = luaL_optlstring(L, -1, NULL, &options.body_bytes);
	lua_getfield(L, 2, "to");
	options.to = luaL_optstring(L, -1, NULL);
	lua_getfield(L, 2, "timeout_ms");
	options.timeout_ms = (long)luaL_optinteger(L, -1, 0);
	lua_getfield(L, 2, "max_bytes");
	const lua_Integer max_bytes = luaL_optinteger(L, -1, 0);
	luaL_argcheck(L, max_bytes >= 0, 2, "max_bytes below 0");
	options.max_bytes = (size_t)max_bytes;
	lua_getfield(L, 2, "follow");
	options.follow = lua_isnil(L, -1) || lua_toboolean(L, -1);
	/* The headers as "Name: value" strings, kept on the stack until the request has copied them. */
	const char *lines[32];
	lua_getfield(L, 2, "headers");
	if (!lua_isnil(L, -1)) {
		luaL_checktype(L, -1, LUA_TTABLE);
		const int headers = lua_gettop(L);
		luaL_checkstack(L, (int)(sizeof lines / sizeof lines[0]) + 8, "headers");
		lua_pushnil(L);
		while (lua_next(L, headers) != 0) {
			luaL_argcheck(L, options.header_count < sizeof lines / sizeof lines[0], 2, "more than 32 headers");
			luaL_argcheck(L, lua_type(L, -2) == LUA_TSTRING, 2, "a header's name isn't a string");
			/* key, value -> key, line: the line stays on the stack, under the key lua_next takes. */
			luaL_tolstring(L, -1, NULL);
			lua_pushfstring(L, "%s: %s", lua_tostring(L, -3), lua_tostring(L, -1));
			lua_replace(L, -3);
			lua_pop(L, 1);
			lines[options.header_count++] = lua_tostring(L, -1);
			lua_insert(L, -2);
		}
	}
	options.headers = lines;
	char error[160];
	const int id = lm_http_start(http, url, &options, error, sizeof error);
	if (id < 0) {
		lua_pushnil(L);
		lua_pushstring(L, error);
		return 2;
	}
	lua_pushinteger(L, id);
	return 1;
}

/* http_result(id): false while the request runs; true and its response, or true, nil and why, once it's done, when
 * it's forgotten. */
static int c_http_result(lua_State *L)
{
	const int id = (int)luaL_checkinteger(L, 1);
	lm_http *http = lua_of(L)->http;
	lm_http_result result;
	const int state = http ? lm_http_poll(http, id, &result) : -1;
	if (state == 0) {
		lua_pushboolean(L, 0);
		return 1;
	}
	lua_pushboolean(L, 1);
	if (state < 0) {
		lua_pushnil(L);
		lua_pushstring(L, "no such request");
		return 3;
	}
	if (result.error) {
		lua_pushnil(L);
		lua_pushstring(L, result.error);
		lm_http_forget(http, id);
		return 3;
	}
	lua_createtable(L, 0, 4);
	lua_pushinteger(L, result.status);
	lua_setfield(L, -2, "status");
	if (result.body) {
		lua_pushlstring(L, result.body, result.body_bytes);
		lua_setfield(L, -2, "body");
	}
	lua_pushstring(L, result.url);
	lua_setfield(L, -2, "url");
	/* The headers, names in lower case; a name given more than once keeps the last. */
	lua_newtable(L);
	for (const char *line = result.headers; *line;) {
		const char *end = strpbrk(line, "\r\n");
		const size_t length = end ? (size_t)(end - line) : strlen(line);
		const char *colon = memchr(line, ':', length);
		if (colon && colon > line) {
			luaL_Buffer name;
			luaL_buffinit(L, &name);
			for (const char *c = line; c < colon; c++)
				luaL_addchar(&name, (char)(*c >= 'A' && *c <= 'Z' ? *c - 'A' + 'a' : *c));
			luaL_pushresult(&name);
			const char *value = colon + 1;
			const char *value_end = line + length;
			while (value < value_end && (*value == ' ' || *value == '\t'))
				value++;
			while (value_end > value && (value_end[-1] == ' ' || value_end[-1] == '\t'))
				value_end--;
			lua_pushlstring(L, value, (size_t)(value_end - value));
			lua_settable(L, -3);
		}
		line += length;
		while (*line == '\r' || *line == '\n')
			line++;
	}
	lua_setfield(L, -2, "headers");
	lm_http_forget(http, id);
	return 2;
}

/* http_progress(id): the bytes of the body come so far, and all of them, 0 while not known. */
static int c_http_progress(lua_State *L)
{
	lm_http *http = lua_of(L)->http;
	uint64_t got = 0, total = 0;
	if (http)
		lm_http_progress(http, (int)luaL_checkinteger(L, 1), &got, &total);
	lua_pushinteger(L, (lua_Integer)got);
	lua_pushinteger(L, (lua_Integer)total);
	return 2;
}

/* http_cancel(id): ends a request nobody is waiting for. */
static int c_http_cancel(lua_State *L)
{
	lm_http *http = lua_of(L)->http;
	if (http)
		lm_http_forget(http, (int)luaL_checkinteger(L, 1));
	return 0;
}

/* Package jobs (lm_package.h), each a userdata that stops and frees its job when it's collected. */

#define JOB_TYPE "lumen.job"

static int push_job(lua_State *L, lm_package_job **slot, const char *error)
{
	if (*slot == NULL) {
		lua_pushnil(L);
		lua_pushstring(L, error);
		return 2;
	}
	return 1;
}

/* The userdata made before its job, so a job never outlives a failed allocation. */
static lm_package_job **new_job(lua_State *L)
{
	lm_package_job **slot = lua_newuserdatauv(L, sizeof *slot, 0);
	*slot = NULL;
	luaL_setmetatable(L, JOB_TYPE);
	return slot;
}

static lm_package_job *check_job(lua_State *L)
{
	lm_package_job **slot = luaL_checkudata(L, 1, JOB_TYPE);
	luaL_argcheck(L, *slot != NULL, 1, "the job is over");
	return *slot;
}

static int c_job_free(lua_State *L)
{
	lm_package_job **slot = luaL_checkudata(L, 1, JOB_TYPE);
	lm_package_free(*slot);
	*slot = NULL;
	return 0;
}

/* job_verify(data, signature, key): a job, or nil and why; so with the others. */
static int c_job_verify(lua_State *L)
{
	size_t bytes, signature_bytes;
	const char *data = luaL_checklstring(L, 1, &bytes);
	const char *signature = luaL_checklstring(L, 2, &signature_bytes);
	const char *key = luaL_checkstring(L, 3);
	char error[256] = "";
	lm_package_job **slot = new_job(L);
	*slot = lm_package_verify(data, bytes, signature, signature_bytes, key, error, sizeof error);
	return push_job(L, slot, error);
}

static int c_job_sha256(lua_State *L)
{
	const char *path = luaL_checkstring(L, 1);
	char error[256] = "";
	lm_package_job **slot = new_job(L);
	*slot = lm_package_sha256(path, error, sizeof error);
	return push_job(L, slot, error);
}

/* job_unzip(zip, folder, { { path =, size =, sha256 =, from = its name in the zip or 7z, if another }, ... }) */
static int c_job_unzip(lua_State *L)
{
	const char *zip = luaL_checkstring(L, 1), *folder = luaL_checkstring(L, 2);
	luaL_checktype(L, 3, LUA_TTABLE);
	const lua_Integer count = luaL_len(L, 3);
	luaL_argcheck(L, count > 0 && count <= 65536, 3, "no files, or too many");
	/* Lua's memory, so an error raised below leaves nothing behind; the strings are the table's. */
	lm_package_file *files = lua_newuserdatauv(L, (size_t)count * sizeof *files, 0);
	for (lua_Integer i = 0; i < count; i++) {
		lua_rawgeti(L, 3, i + 1);
		luaL_argcheck(L, lua_istable(L, -1), 3, "a file isn't { path =, size =, sha256 = }");
		lua_getfield(L, -1, "path");
		lua_getfield(L, -2, "size");
		lua_getfield(L, -3, "sha256");
		lua_getfield(L, -4, "from");
		int whole = 0;
		const lua_Integer size = lua_tointegerx(L, -3, &whole);
		luaL_argcheck(L, lua_type(L, -4) == LUA_TSTRING && lua_type(L, -2) == LUA_TSTRING && whole && size >= 0 &&
			(lua_isnil(L, -1) || lua_type(L, -1) == LUA_TSTRING), 3, "a file isn't { path =, size =, sha256 = }");
		files[i] = (lm_package_file){ .path = lua_tostring(L, -4), .from = lua_tostring(L, -1), .size = (uint64_t)size,
			.sha256 = lua_tostring(L, -2) };
		lua_pop(L, 5);
	}
	char error[256] = "";
	lm_package_job **slot = new_job(L);
	*slot = lm_package_unzip(zip, folder, files, (size_t)count, error, sizeof error);
	return push_job(L, slot, error);
}

/* job_result(job): false while it runs; then true and what it made (a checksum, or true), or true, nil and why. */
static int c_job_result(lua_State *L)
{
	lm_package_job *job = check_job(L);
	const char *error;
	const int state = lm_package_poll(job, &error);
	lua_pushboolean(L, state != 0);
	if (state == 0)
		return 1;
	if (state < 0) {
		lua_pushnil(L);
		lua_pushstring(L, error);
		return 3;
	}
	if (lm_package_digest(job)[0])
		lua_pushstring(L, lm_package_digest(job));
	else
		lua_pushboolean(L, 1);
	return 2;
}

static int c_job_progress(lua_State *L)
{
	uint64_t done, total;
	lm_package_progress(check_job(L), &done, &total);
	lua_pushinteger(L, (lua_Integer)done);
	lua_pushinteger(L, (lua_Integer)total);
	return 2;
}

static int c_job_cancel(lua_State *L)
{
	lm_package_cancel(check_job(L));
	return 0;
}

/* The dialog (lm_dialog.h). */

/* dialog_open(): its id, or nil when one is open. */
static int c_dialog_open(lua_State *L)
{
	const int id = lm_dialog_open(lua_of(L)->app);
	if (id == 0)
		return 0;
	lua_pushinteger(L, id);
	return 1;
}

/* dialog_set(id, { title =, text =, image =, progress =, status =, buttons =, selected = }): what's given is changed;
 * image and progress go with false. */
static int c_dialog_set(lua_State *L)
{
	lm_dialog *dialog = lm_dialog_find(lua_of(L)->app, (int)luaL_checkinteger(L, 1));
	luaL_checktype(L, 2, LUA_TTABLE);
	if (dialog == NULL)
		return 0;
	lua_settop(L, 2);
	const struct {
		const char *key;
		char *to;
		size_t bytes;
	} texts[] = {
		{ "title", dialog->title, sizeof dialog->title },
		{ "text", dialog->text, sizeof dialog->text },
		{ "image", dialog->picture, sizeof dialog->picture },
		{ "status", dialog->status, sizeof dialog->status },
	};
	for (size_t i = 0; i < sizeof texts / sizeof texts[0]; i++) {
		if (lua_getfield(L, 2, texts[i].key) != LUA_TNIL)
			snprintf(texts[i].to, texts[i].bytes, "%s", lua_isstring(L, -1) ? lua_tostring(L, -1) : "");
		lua_pop(L, 1);
	}
	if (lua_getfield(L, 2, "progress") != LUA_TNIL) {
		const lua_Number part = lua_tonumber(L, -1);
		dialog->progress = !lua_isnumber(L, -1) ? -1 : part >= 1 ? LM_DIALOG_FULL : part > 0 ? (int)(part * LM_DIALOG_FULL) : 0;
	}
	lua_pop(L, 1);
	if (lua_getfield(L, 2, "buttons") == LUA_TTABLE) {
		int count = 0;
		while (count < LM_DIALOG_BUTTONS && lua_rawgeti(L, 3, count + 1) == LUA_TSTRING) {
			snprintf(dialog->buttons[count++], sizeof dialog->buttons[0], "%s", lua_tostring(L, -1));
			lua_pop(L, 1);
		}
		lua_settop(L, 3);
		/* Never none, or nothing could answer it but B. */
		if (count > 0)
			dialog->button_count = count;
	}
	lua_pop(L, 1);
	if (lua_getfield(L, 2, "selected") != LUA_TNIL)
		dialog->selected = (int)lua_tointeger(L, -1) - 1;
	if (dialog->selected >= dialog->button_count)
		dialog->selected = dialog->button_count - 1;
	if (dialog->selected < 0)
		dialog->selected = 0;
	dialog->version++;
	return 0;
}

static int c_dialog_close(lua_State *L)
{
	lm_dialog_close(lua_of(L)->app, (int)luaL_checkinteger(L, 1));
	return 0;
}

/* The console: its clock, and what else its kernel says and does (lm_platform.h). */

static void push_rule(lua_State *L, const lm_zone_rule *rule, const char *field)
{
	const int numbers[4] = { rule->month, rule->week, rule->day, rule->hour };
	lua_createtable(L, 4, 0);
	for (int i = 0; i < 4; i++) {
		lua_pushinteger(L, numbers[i]);
		lua_rawseti(L, -2, i + 1);
	}
	lua_setfield(L, -2, field);
}

/* clock(): { time, offset, can_set, can_set_zone, zone = { offset, name, summer_name, summer_shift, summer_starts, summer_ends,
 * summer_on } }, the summer fields there when the zone has summer time. */
static int c_clock(lua_State *L)
{
	lm_time_zone zone;
	lua_createtable(L, 0, 4);
	lua_pushnumber(L, (lua_Number)lm_time_ms() / 1000);
	lua_setfield(L, -2, "time");
	lua_pushboolean(L, lm_clock_can_set());
	lua_setfield(L, -2, "can_set");
	lua_pushboolean(L, lm_time_zone_can_set());
	lua_setfield(L, -2, "can_set_zone");
	if (lm_time_zone_get(&zone) != 0) {
		lua_pushinteger(L, 0);
		lua_setfield(L, -2, "offset");
		return 1;
	}
	lua_pushinteger(L, zone.now);
	lua_setfield(L, -2, "offset");
	lua_createtable(L, 0, 7);
	lua_pushinteger(L, zone.offset);
	lua_setfield(L, -2, "offset");
	lua_pushstring(L, zone.name);
	lua_setfield(L, -2, "name");
	if (zone.summer_starts.month != 0) {
		lua_pushstring(L, zone.summer_name);
		lua_setfield(L, -2, "summer_name");
		lua_pushinteger(L, zone.summer_shift);
		lua_setfield(L, -2, "summer_shift");
		push_rule(L, &zone.summer_starts, "summer_starts");
		push_rule(L, &zone.summer_ends, "summer_ends");
		lua_pushboolean(L, zone.summer_on);
		lua_setfield(L, -2, "summer_on");
	}
	lua_setfield(L, -2, "zone");
	return 1;
}

/* True, or nil and why, as result says; the clock on the page follows. */
static int clock_result(lua_State *L, int result, const char *error)
{
	if (result == 0) {
		lua_of(L)->app->clock_version++;
		lua_pushboolean(L, 1);
		return 1;
	}
	lua_pushnil(L);
	lua_pushstring(L, error);
	return 2;
}

/* set_time(seconds since 1970, UTC): from 2005, when the 360 came, to 2099. */
static int c_set_time(lua_State *L)
{
	const lua_Number time = luaL_checknumber(L, 1);
	char error[LM_LABEL_BYTES];
	luaL_argcheck(L, time >= 1104537600.0 && time < 4070908800.0, 1, "a time in seconds since 1970, from 2005 to 2098");
	const int64_t was = lm_time_ms();
	const int result = lm_time_set((int64_t)(time * 1000), error, sizeof error);
	if (result == 0)
		lm_log("clock: set, moved by %lld s", (long long)(((int64_t)(time * 1000) - was) / 1000));
	return clock_result(L, result, error);
}

static void rule_field(lua_State *L, const char *field, lm_zone_rule *rule)
{
	uint8_t *const numbers[4] = { &rule->month, &rule->week, &rule->day, &rule->hour };
	if (lua_getfield(L, 1, field) == LUA_TTABLE) {
		for (int i = 0; i < 4; i++) {
			lua_rawgeti(L, -1, i + 1);
			const lua_Integer number = lua_tointeger(L, -1);
			/* What doesn't fit is out of every range lm_zone_wrong takes. */
			*numbers[i] = number < 0 || number > 255 ? 255 : (uint8_t)number;
			lua_pop(L, 1);
		}
	}
	lua_pop(L, 1);
}

/* set_time_zone(zone): a table as clock()'s zone. */
static int c_set_time_zone(lua_State *L)
{
	lm_time_zone zone = { 0 };
	char error[LM_LABEL_BYTES];
	luaL_checktype(L, 1, LUA_TTABLE);
	lua_getfield(L, 1, "offset");
	luaL_argcheck(L, lua_isinteger(L, -1) && lua_tointeger(L, -1) > -10000 && lua_tointeger(L, -1) < 10000, 1,
		"a zone needs an offset, in whole minutes east of UTC");
	zone.offset = (int)lua_tointeger(L, -1);
	lua_getfield(L, 1, "name");
	const char *name = luaL_optstring(L, -1, "");
	lua_getfield(L, 1, "summer_name");
	const char *summer_name = luaL_optstring(L, -1, "");
	luaL_argcheck(L, strlen(name) <= 4 && strlen(summer_name) <= 4, 1, "a zone's names are 1 to 4 characters");
	strcpy(zone.name, name);
	strcpy(zone.summer_name, summer_name);
	rule_field(L, "summer_starts", &zone.summer_starts);
	rule_field(L, "summer_ends", &zone.summer_ends);
	if (zone.summer_starts.month) {
		lua_getfield(L, 1, "summer_shift");
		const lua_Integer shift = luaL_optinteger(L, -1, 60);
		zone.summer_shift = shift < 0 || shift > 10000 ? 10000 : (int)shift;
		lua_getfield(L, 1, "summer_on");
		zone.summer_on = lua_isnil(L, -1) || lua_toboolean(L, -1);
	} else {
		zone.summer_on = 1;
	}
	const char *wrong = lm_zone_wrong(&zone);
	luaL_argcheck(L, wrong == NULL, 1, wrong);
	const int result = lm_time_zone_set(&zone, error, sizeof error);
	if (result == 0)
		lm_log("clock: the time zone is %s, %d minutes from UTC", zone.name, zone.offset);
	return clock_result(L, result, error);
}

static void text_field(lua_State *L, const char *field, const char *text)
{
	if (text == NULL)
		return;
	lua_pushstring(L, text);
	lua_setfield(L, -2, field);
}

/* console(): { kernel, memory_free, memory_total, temperatures = { cpu, gpu, memory, board }, language, region, tray },
 * each there when this console says it. */
static int c_console(lua_State *L)
{
	static const char *const sensors[4] = { "cpu", "gpu", "memory", "board" };
	char kernel[LM_LABEL_BYTES];
	uint64_t free_bytes, total_bytes;
	float celsius[4];
	lua_createtable(L, 0, 7);
	lm_kernel_version(kernel, sizeof kernel);
	text_field(L, "kernel", kernel);
	if (lm_memory(&free_bytes, &total_bytes) == 0) {
		lua_pushinteger(L, (lua_Integer)free_bytes);
		lua_setfield(L, -2, "memory_free");
		lua_pushinteger(L, (lua_Integer)total_bytes);
		lua_setfield(L, -2, "memory_total");
	}
	if (lm_temperatures(celsius) == 0) {
		lua_createtable(L, 0, 4);
		for (int i = 0; i < 4; i++) {
			if (celsius[i] <= 0)
				continue;
			lua_pushnumber(L, (lua_Number)celsius[i]);
			lua_setfield(L, -2, sensors[i]);
		}
		lua_setfield(L, -2, "temperatures");
	}
	text_field(L, "language", lm_language());
	text_field(L, "region", lm_region());
	text_field(L, "tray", lm_tray());
	return 1;
}

static int done_or_why(lua_State *L, int result, const char *error)
{
	if (result == 0) {
		lua_pushboolean(L, 1);
		return 1;
	}
	lua_pushnil(L);
	lua_pushstring(L, error);
	return 2;
}

/* set_tray("open" or "closed") */
static int c_set_tray(lua_State *L)
{
	static const char *const states[] = { "closed", "open", NULL };
	char error[LM_LABEL_BYTES];
	const int open = luaL_checkoption(L, 1, NULL, states);
	return done_or_why(L, lm_tray_move(open, error, sizeof error), error);
}

/* power("off", "restart" or "dashboard"): ends Lumen. */
static int c_power(lua_State *L)
{
	static const char *const actions[] = { "off", "restart", "dashboard", NULL };
	char error[LM_LABEL_BYTES];
	const int action = luaL_checkoption(L, 1, NULL, actions);
	lm_app *app = lua_of(L)->app;
	if (action == 2) {
		lm_app_exit(app);
		return done_or_why(L, 0, NULL);
	}
	return done_or_why(L, lm_app_power(app, action == 1, error, sizeof error), error);
}

static const luaL_Reg primitives[] = {
	{ "clock", c_clock },
	{ "set_time", c_set_time },
	{ "set_time_zone", c_set_time_zone },
	{ "console", c_console },
	{ "set_tray", c_set_tray },
	{ "power", c_power },
	{ "log", c_log },
	{ "notify", c_notify },
	{ "now", c_now },
	{ "launch", c_launch },
	{ "address", c_address },
	{ "games", c_games },
	{ "tags", c_tags },
	{ "exif", c_exif },
	{ "network", c_network },
	{ "title", c_title },
	{ "set_title", c_set_title },
	{ "list", c_list },
	{ "mkdir", c_mkdir },
	{ "rescan", c_rescan },
	{ "gameshare", c_gameshare },
	{ "setting", c_setting },
	{ "disc", c_disc },
	{ "set_disc_info", c_set_disc_info },
	{ "art_changed", c_art_changed },
	{ "store_get", c_store_get },
	{ "store_set", c_store_set },
	{ "store_keys", c_store_keys },
	{ "about", c_about },
	{ "ask_start", c_ask_start },
	{ "ask_result", c_ask_result },
	{ "error", c_error },
	{ "page_push", c_page_push },
	{ "page_set", c_page_set },
	{ "page_selected", c_page_selected },
	{ "page_close", c_page_close },
	{ "menu_changed", c_menu_changed },
	{ "page_picture", c_page_picture },
	{ "http_start", c_http_start },
	{ "http_result", c_http_result },
	{ "http_progress", c_http_progress },
	{ "http_cancel", c_http_cancel },
	{ "job_verify", c_job_verify },
	{ "job_sha256", c_job_sha256 },
	{ "job_unzip", c_job_unzip },
	{ "job_result", c_job_result },
	{ "job_progress", c_job_progress },
	{ "job_cancel", c_job_cancel },
	{ "job_free", c_job_free },
	{ "dialog_open", c_dialog_open },
	{ "dialog_set", c_dialog_set },
	{ "dialog_close", c_dialog_close },
	{ "native_load", c_native_load },
	{ "resolve_start", c_resolve_start },
	{ "resolve_result", c_resolve_result },
	{ "resolve_cancel", c_resolve_cancel },
	{ NULL, NULL },
};

/* Calling into Lua */

static int traceback(lua_State *L)
{
	luaL_traceback(L, L, lua_tostring(L, 1), 1);
	return 1;
}

/* Calls lumen[name] with the nargs values on the stack, leaving nresults; 0 when it ran. */
static int call_lumen(struct lm_lua *lua, const char *name, int nargs, int nresults)
{
	lua_State *L = lua->L;
	lua_pushcfunction(L, traceback);
	lua_rawgeti(L, LUA_REGISTRYINDEX, lua->lumen);
	lua_getfield(L, -1, name);
	lua_remove(L, -2);
	/* The handler and the function under the arguments. */
	lua_rotate(L, -(nargs + 2), 2);
	const int base = lua_gettop(L) - nargs - 1;
	lua->periods = 0;
	if (lua_pcall(L, nargs, nresults, base) != LUA_OK) {
		lm_log("lua: lumen.%s failed: %s", name, lua_tostring(L, -1));
		lua_pop(L, 2);
		return -1;
	}
	lua_remove(L, base);
	return 0;
}

static void set_package_path(lua_State *L, const char *base)
{
	char lib[LM_PATH_BYTES];
	char path[LM_PATH_BYTES * 2 + 32];
	if (lm_path_join(lib, sizeof lib, base, "lib") != 0)
		return;
	snprintf(path, sizeof path, "%s%c?.lua;%s%c?%cinit.lua", lib, lm_sep, lib, lm_sep, lm_sep);
	lua_getglobal(L, "package");
	lua_pushstring(L, path);
	lua_setfield(L, -2, "path");
	/* No C modules from files: plugins bring native code as .xex plugins, not shared libraries. */
	lua_pushstring(L, "");
	lua_setfield(L, -2, "cpath");
	lua_getfield(L, -1, "preload");
#ifndef LUMEN_NO_LUASOCKET
	lua_pushcfunction(L, luaopen_socket_core);
	lua_setfield(L, -2, "socket.core");
	lua_pushcfunction(L, luaopen_mime_core);
	lua_setfield(L, -2, "mime.core");
#endif
	lua_pop(L, 2);
}

struct lm_lua *lm_lua_open(lm_app *app)
{
	struct lm_lua *lua = calloc(1, sizeof *lua);
	if (lua == NULL)
		return NULL;
	lua->app = app;
	lua->L = luaL_newstate();
	if (lua->L == NULL) {
		lm_log("lua: no memory for a state");
		free(lua);
		return NULL;
	}
	lua_State *L = lua->L;
	*(struct lm_lua **)lua_getextraspace(L) = lua;
	luaL_openlibs(L);
	/* Ending the process or running commands would take the dashboard down with the plugin. */
	lua_getglobal(L, "os");
	lua_pushnil(L);
	lua_setfield(L, -2, "exit");
	lua_pushnil(L);
	lua_setfield(L, -2, "execute");
	lua_pop(L, 1);
	set_package_path(L, app->base);
	lua_sethook(L, budget_hook, LUA_MASKCOUNT, HOOK_EVERY);
	lua->resolver = lm_resolver_open();
	lua->natives = lm_natives_open();
	char cainfo[LM_PATH_BYTES], error[160];
	struct stat info;
	if (lm_path_join(cainfo, sizeof cainfo, app->base, "cacert.pem") == 0) {
		lua->http = lm_http_open(cainfo, "Lumen/" LM_VERSION, error, sizeof error);
		if (lua->http == NULL)
			lm_log("http: %s", error);
		else if (stat(cainfo, &info) != 0)
			lm_log("http: no %s, so HTTPS can't check certificates and fails", cainfo);
	}

	if (luaL_loadbuffer(L, prelude, sizeof prelude - 1, "=prelude") != LUA_OK) {
		lm_log("lua: the prelude didn't load: %s", lua_tostring(L, -1));
		lm_lua_close(lua);
		return NULL;
	}
	luaL_newmetatable(L, JOB_TYPE);
	lua_pushcfunction(L, c_job_free);
	lua_setfield(L, -2, "__gc");
	lua_pop(L, 1);
	luaL_newlib(L, primitives);
	lua_pushstring(L, LM_VERSION);
	lua_setfield(L, -2, "version");
	lua_pushstring(L, lm_platform_name);
	lua_setfield(L, -2, "platform");
	lua_pushlstring(L, &lm_sep, 1);
	lua_setfield(L, -2, "sep");
	lua_pushstring(L, app->base);
	lua_setfield(L, -2, "base");
	lua_pushstring(L, lm_native_suffix);
	lua_setfield(L, -2, "native_suffix");
	lua->periods = 0;
	if (lua_pcall(L, 1, 1, 0) != LUA_OK || !lua_istable(L, -1)) {
		lm_log("lua: the prelude failed: %s", lua_tostring(L, -1));
		lm_lua_close(lua);
		return NULL;
	}
	lua_pushvalue(L, -1);
	lua_setglobal(L, "lumen");
	lua->lumen = luaL_ref(L, LUA_REGISTRYINDEX);
	lm_log("lua: %s ready", LUA_RELEASE);
	return lua;
}

void lm_lua_close(struct lm_lua *lua)
{
	if (lua == NULL)
		return;
	/* A plugin's dialog: nothing would be left to answer. */
	if (lua->app->dialog.done == NULL)
		lm_dialog_close(lua->app, lua->app->dialog.id);
	if (lua->L)
		lua_close(lua->L);
	free(lua->answer);
	/* After Lua, which holds closures into them. */
	lm_natives_close(lua->natives);
	lm_http_close(lua->http);
	lm_resolver_close(lua->resolver);
	free(lua);
}

static int by_name(const void *a, const void *b)
{
	return strcmp(((const lm_plugin *)a)->name, ((const lm_plugin *)b)->name);
}

void lm_lua_load_plugins(struct lm_lua *lua)
{
	lm_app *app = lua->app;
	char root[LM_PATH_BYTES];
	if (lm_path_join(root, sizeof root, app->base, "plugins") != 0)
		return;
	DIR *dir = opendir(root);
	if (dir == NULL) {
		lm_log("plugins: no %s", root);
		return;
	}
	struct dirent *entry;
	while ((entry = readdir(dir)) != NULL && app->plugin_count < LM_MAX_PLUGINS) {
		if (entry->d_name[0] == '.')
			continue;
		lm_plugin *plugin = &app->plugins[app->plugin_count];
		memset(plugin, 0, sizeof *plugin);
		char main[LM_PATH_BYTES];
		struct stat info;
		if (snprintf(plugin->name, sizeof plugin->name, "%s", entry->d_name) >= (int)sizeof plugin->name ||
			lm_path_join(plugin->dir, sizeof plugin->dir, root, entry->d_name) != 0 ||
			lm_path_join(main, sizeof main, plugin->dir, "main.lua") != 0 || stat(main, &info) != 0 ||
			!S_ISREG(info.st_mode))
			continue;
		app->plugin_count++;
	}
	closedir(dir);
	qsort(app->plugins, app->plugin_count, sizeof app->plugins[0], by_name);

	for (size_t i = 0; i < app->plugin_count; i++) {
		lm_plugin *plugin = &app->plugins[i];
		char main[LM_PATH_BYTES];
		lm_path_join(main, sizeof main, plugin->dir, "main.lua");
		lua_pushstring(lua->L, plugin->name);
		lua_pushstring(lua->L, plugin->dir);
		lua_pushstring(lua->L, main);
		if (call_lumen(lua, "_load", 3, 2) != 0) {
			snprintf(plugin->message, sizeof plugin->message, "error: Lumen's loader failed");
			continue;
		}
		plugin->ok = lua_toboolean(lua->L, -2);
		if (!plugin->ok && plugin->message[0] == '\0') {
			/* A syntax error, which the loader returns rather than reports. */
			const char *why = lua_tostring(lua->L, -1);
			snprintf(plugin->message, sizeof plugin->message, "error: %s", why ? why : "didn't load");
			lm_log("plugin %s: %s", plugin->name, plugin->message);
		}
		lua_pop(lua->L, 2);
		lm_log("plugin %s: %s", plugin->name, plugin->ok ? "loaded" : plugin->message);
	}
}

void lm_lua_event(struct lm_lua *lua, const char *name)
{
	lua_pushstring(lua->L, name);
	call_lumen(lua, "_event", 1, 0);
}

void lm_lua_dialog(struct lm_lua *lua, int id, int answer)
{
	lua_pushinteger(lua->L, id);
	lua_pushinteger(lua->L, answer);
	call_lumen(lua, "_dialog", 2, 0);
}

void lm_lua_tick(struct lm_lua *lua)
{
	call_lumen(lua, "_tick", 0, 0);
}

void lm_lua_select(struct lm_lua *lua, int page_id, size_t index)
{
	lua_pushinteger(lua->L, page_id);
	lua_pushinteger(lua->L, (lua_Integer)index + 1);
	call_lumen(lua, "_select", 2, 0);
}

int lm_lua_back(struct lm_lua *lua, int page_id)
{
	lua_pushinteger(lua->L, page_id);
	if (call_lumen(lua, "_back", 1, 1) != 0)
		return 0;
	const int handled = lua_toboolean(lua->L, -1);
	lua_pop(lua->L, 1);
	return handled;
}

void lm_lua_closed(struct lm_lua *lua, int page_id)
{
	lua_pushinteger(lua->L, page_id);
	call_lumen(lua, "_closed", 1, 0);
}

void lm_lua_read_menu(struct lm_lua *lua)
{
	lm_app *app = lua->app;
	if (call_lumen(lua, "_menu", 0, 1) != 0)
		return;
	lua_State *L = lua->L;
	const lua_Integer count = luaL_len(L, -1);
	lm_menu_entry *menu = count > 0 ? calloc((size_t)count, sizeof *menu) : NULL;
	if (count > 0 && menu == NULL) {
		lua_pop(L, 1);
		return;
	}
	static const char *const AREAS[] = { [LM_AREA_PLUGINS] = "plugins", [LM_AREA_GAMES] = "games",
		[LM_AREA_MUSIC] = "music", [LM_AREA_GAMESHARE] = "gameshare", [LM_AREA_SYSTEM] = "system" };
	for (lua_Integer i = 0; i < count; i++) {
		/* { label, area } */
		lua_rawgeti(L, -1, i + 1);
		lua_rawgeti(L, -1, 1);
		lua_rawgeti(L, -2, 2);
		snprintf(menu[i].label, sizeof menu[i].label, "%s", lua_tostring(L, -2) ? lua_tostring(L, -2) : "");
		const char *area = lua_tostring(L, -1);
		menu[i].area = LM_AREA_PLUGINS;
		for (int a = 0; area && a < (int)(sizeof AREAS / sizeof AREAS[0]); a++)
			if (strcmp(area, AREAS[a]) == 0)
				menu[i].area = a;
		lua_pop(L, 3);
	}
	lua_pop(L, 1);
	free(app->menu);
	app->menu = menu;
	app->menu_count = (size_t)count;
}

void lm_lua_menu_select(struct lm_lua *lua, size_t index)
{
	lua_pushinteger(lua->L, (lua_Integer)index + 1);
	call_lumen(lua, "_menu_select", 1, 0);
}

int lm_lua_has_settings(struct lm_lua *lua, const char *plugin)
{
	lua_pushstring(lua->L, plugin);
	if (call_lumen(lua, "_has_settings", 1, 1) != 0)
		return 0;
	const int has = lua_toboolean(lua->L, -1);
	lua_pop(lua->L, 1);
	return has;
}

void lm_lua_open_settings(struct lm_lua *lua, const char *plugin)
{
	lua_pushstring(lua->L, plugin);
	call_lumen(lua, "_open_settings", 1, 0);
}

void lm_lua_add_game_actions(struct lm_lua *lua, const lm_game *game, lm_page *page)
{
	lua_State *L = lua->L;
	push_game(L, game);
	if (call_lumen(lua, "_game_actions", 1, 1) != 0)
		return;
	/* { { index, label, detail }, ... } */
	const lua_Integer count = luaL_len(L, -1);
	for (lua_Integer i = 1; i <= count; i++) {
		lua_rawgeti(L, -1, i);
		lua_rawgeti(L, -1, 1);
		lua_rawgeti(L, -2, 2);
		lua_rawgeti(L, -3, 3);
		const char *label = lua_tostring(L, -2), *detail = lua_tostring(L, -1);
		lm_page_add(page, label ? label : "", detail ? detail : "", LM_ACT_GAME_ACTION, (int)lua_tointeger(L, -3));
		lua_pop(L, 4);
	}
	lua_pop(L, 1);
}

void lm_lua_game_action(struct lm_lua *lua, int index, const lm_game *game)
{
	lua_pushinteger(lua->L, index);
	push_game(lua->L, game);
	call_lumen(lua, "_game_action", 2, 0);
}

int lm_lua_run(struct lm_lua *lua, const char *code, const char *name)
{
	lua_State *L = lua->L;
	lua_pushcfunction(L, traceback);
	if (luaL_loadbuffer(L, code, strlen(code), name) != LUA_OK) {
		lm_log("lua: %s: %s", name, lua_tostring(L, -1));
		lua_pop(L, 2);
		return -1;
	}
	lua->periods = 0;
	if (lua_pcall(L, 0, 0, -2) != LUA_OK) {
		lm_log("lua: %s: %s", name, lua_tostring(L, -1));
		lua_pop(L, 2);
		return -1;
	}
	lua_pop(L, 1);
	return 0;
}
