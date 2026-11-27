#include "lm_app.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "lm_lua.h"
#include "lm_platform.h"

enum {
	REPEAT_DELAY_MS = 400,
	REPEAT_EVERY_MS = 90,
};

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

static void fill_home(lm_app *app, lm_page *home)
{
	char detail[32];
	lm_page_clear(home);
	snprintf(detail, sizeof detail, "%u", (unsigned)app->library.count);
	lm_page_add(home, "Games", detail, LM_ACT_GAMES, 0);
	for (size_t i = 0; i < app->menu_count; i++)
		lm_page_add(home, app->menu[i].label, "", LM_ACT_MENU, (int)i);
	snprintf(detail, sizeof detail, "%u", (unsigned)app->plugin_count);
	lm_page_add(home, "Plugins", detail, LM_ACT_PLUGINS, 0);
	lm_page_add(home, "System", "", LM_ACT_SYSTEM, 0);
	lm_page_add(home, "Exit to the Xbox dashboard", "", LM_ACT_EXIT, 0);
	clamp_selection(home);
}

static void fill_games(lm_app *app, lm_page *page)
{
	lm_page_clear(page);
	for (size_t i = 0; i < app->library.count; i++)
		lm_page_add(page, app->library.games[i].name, "", LM_ACT_LAUNCH, (int)i);
	snprintf(page->empty, sizeof page->empty, "No games found. Press X to scan again.");
	clamp_selection(page);
}

static void open_games(lm_app *app)
{
	lm_page *page = lm_app_push_page(app, "Games", 0);
	if (page == NULL)
		return;
	page->kind = LM_PAGE_GAMES;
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

static void open_system(lm_app *app)
{
	lm_page *page = lm_app_push_page(app, "System", 0);
	if (page == NULL)
		return;
	char text[LM_LABEL_BYTES];
	lm_page_add(page, "Lumen", LM_VERSION, LM_ACT_NONE, 0);
	lm_page_add(page, "Platform", lm_platform_name, LM_ACT_NONE, 0);
	if (lm_address(text, sizeof text) != 0)
		snprintf(text, sizeof text, "no network");
	lm_page_add(page, "IP address", text, LM_ACT_NONE, 0);
	lm_page_add(page, "Lumen's folder", app->base, LM_ACT_NONE, 0);
	for (size_t i = 0; i < app->library.root_count; i++)
		lm_page_add(page, i == 0 ? "Game folders" : "", app->library.roots[i], LM_ACT_NONE, 0);
}

static void rescan(lm_app *app)
{
	const size_t count = lm_library_scan(&app->library);
	char text[64];
	snprintf(text, sizeof text, "%u games found", (unsigned)count);
	lm_app_notify(app, text);
	for (size_t i = 0; i < app->depth; i++)
		if (app->stack[i]->kind == LM_PAGE_GAMES)
			fill_games(app, app->stack[i]);
	app->menu_dirty = 1;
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
	case LM_ACT_GAMES:
		open_games(app);
		break;
	case LM_ACT_LAUNCH: {
		if ((size_t)item.arg >= app->library.count)
			break;
		const lm_game *game = &app->library.games[item.arg];
		char error[LM_LABEL_BYTES];
		lm_log("launch: %s", game->xex);
		if (lm_launch(game->xex, error, sizeof error) != 0) {
			char text[LM_LABEL_BYTES + 32];
			snprintf(text, sizeof text, "Can't start %s: %s", game->name, error);
			lm_app_notify(app, text);
		}
		break;
	}
	case LM_ACT_PLUGINS:
		open_plugins(app);
		break;
	case LM_ACT_SYSTEM:
		open_system(app);
		break;
	case LM_ACT_EXIT:
		lm_log("exit: to the Xbox dashboard");
		lm_exit();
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
	if (pressed & LM_IN_LB)
		move(page, -LM_PAGE_STEP);
	if (pressed & LM_IN_RB)
		move(page, LM_PAGE_STEP);
	if (pressed & LM_IN_A)
		activate(app, page);
	else if (pressed & LM_IN_B)
		go_back(app);
	else if ((pressed & LM_IN_Y) && games) {
		app->covers = !app->covers;
		lm_log("games: shown as %s", app->covers ? "covers" : "a list");
	} else if ((pressed & LM_IN_X) && games)
		rescan(app);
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

/* lumen.ini: "scan = <folder>" lines, one per game folder; '#' or ';' starts a comment. */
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
		if (strcmp(key, "scan") == 0 && *value) {
			if (lm_library_add_root(&app->library, value) != 0)
				lm_log("config: too many scan folders, %s left out", value);
		} else {
			lm_log("config: unknown setting %s", key);
		}
	}
	fclose(file);
}

static void default_roots(lm_app *app)
{
	if (strcmp(lm_platform_name, "xbox360") == 0) {
		static const char *const roots[] = { "hdd:\\Games", "hdd:\\Apps", "usb0:\\Games", "usb1:\\Games" };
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
	read_config(app);
	if (app->library.root_count == 0)
		default_roots(app);
	lm_library_scan(&app->library);
	lm_page *home = lm_app_push_page(app, "Home", 0);
	if (home == NULL)
		return -1;
	home->kind = LM_PAGE_HOME;
	app->lua = lm_lua_open(app);
	if (app->lua) {
		lm_lua_load_plugins(app->lua);
		lm_lua_read_menu(app->lua);
	} else {
		lm_app_notify(app, "Lua didn't start: plugins are off");
	}
	fill_home(app, home);
	return 0;
}

void lm_app_frame(lm_app *app, uint64_t now_ms, uint32_t buttons)
{
	app->now_ms = now_ms;
	uint32_t pressed = buttons & ~app->held;
	const uint32_t repeating = buttons & REPEATING;
	if (pressed & REPEATING)
		app->repeat_at_ms = now_ms + REPEAT_DELAY_MS;
	else if (repeating && repeating == (app->held & REPEATING) && now_ms >= app->repeat_at_ms) {
		pressed |= repeating;
		app->repeat_at_ms = now_ms + REPEAT_EVERY_MS;
	}
	app->held = buttons;
	handle(app, pressed);
	if (app->lua)
		lm_lua_tick(app->lua);
	if (app->menu_dirty) {
		app->menu_dirty = 0;
		if (app->lua)
			lm_lua_read_menu(app->lua);
		fill_home(app, app->stack[0]);
	}
}

void lm_app_free(lm_app *app)
{
	if (app->lua)
		lm_lua_close(app->lua);
	app->lua = NULL;
	while (app->depth)
		free_page(app->stack[--app->depth]);
	free(app->menu);
	lm_library_free(&app->library);
}
