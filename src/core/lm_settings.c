#include "lm_settings.h"

#include <stdio.h>
#include <string.h>

#include "lm_app.h"
#include "lm_config.h"
#include "lm_games.h"
#include "lm_platform.h"

typedef struct setting_def {
	const char *key;
	const char *label;
	/* As lumen.ini has them, and as the page shows them; the first is the default. */
	const char *values[8];
	const char *labels[8];
	int count;
	const char *comment;
} setting_def;

static const setting_def SETTINGS[LM_SETTING_COUNT] = {
	[LM_SET_GAMES_VIEW] = { "games_view", "Games show as", { "list", "covers" }, { "List", "Covers" }, 2,
		"How the games page starts: list or covers (Y switches)." },
	[LM_SET_CLOCK] = { "clock", "Clock", { "24h", "12h" }, { "24-hour", "12-hour" }, 2, "The clock: 24h or 12h." },
	[LM_SET_SCAN_AT_START] = { "scan_at_start", "Scan for games at start", { "no", "yes" }, { "No", "Yes" }, 2,
		"Whether the games are scanned at each start, rather than taken from lumen.db: no or yes." },
	[LM_SET_GAMESHARE] = { "gameshare", "Game Share", { "off", "on" }, { "Off", "On" }, 2,
		"Game Share, sharing games with the other consoles on the LAN while Lumen runs: off or on." },
	[LM_SET_ONLINE] = { "online", "Covers and names online", { "yes", "no" }, { "Yes", "No" }, 2,
		"Whether games' covers and names, and music CDs' names and covers, are fetched online: yes or no." },
	[LM_SET_MAIN_SCREEN] = { "main_screen", "Main screen shows",
		{ "favorites", "all", "god", "arcade", "xbox", "folder" },
		{ "Favorites", "All games", "Games on Demand", "Arcade", "Original Xbox", "Folder games" }, 6,
		"What the main screen starts on: favorites (all games while there are none), all, or all of one kind: god,\n"
		"# arcade, xbox or folder." },
};

const char *lm_settings_value(const int settings[LM_SETTING_COUNT], const char *key)
{
	for (int i = 0; i < LM_SETTING_COUNT; i++)
		if (strcmp(key, SETTINGS[i].key) == 0)
			return SETTINGS[i].values[settings[i]];
	return NULL;
}

void lm_settings_init(int settings[LM_SETTING_COUNT])
{
	for (int i = 0; i < LM_SETTING_COUNT; i++)
		settings[i] = 0;
}

int lm_settings_read(int settings[LM_SETTING_COUNT], const char *key, const char *value)
{
	for (int i = 0; i < LM_SETTING_COUNT; i++) {
		if (strcmp(key, SETTINGS[i].key) != 0)
			continue;
		for (int v = 0; v < SETTINGS[i].count; v++) {
			if (strcmp(value, SETTINGS[i].values[v]) == 0) {
				settings[i] = v;
				return 1;
			}
		}
		lm_log("config: %s = %s isn't one of its values; using %s", key, value, SETTINGS[i].values[0]);
		settings[i] = 0;
		return 1;
	}
	return 0;
}

static void fill_settings(lm_app *app, lm_page *page)
{
	lm_page_clear(page);
	char text[32];
	for (size_t i = 0; i < app->menu_count; i++)
		lm_page_add(page, app->menu[i].label, "", LM_ACT_MENU, (int)i);
	lm_page_add(page, "Files", "", LM_ACT_FILES, 0);
	snprintf(text, sizeof text, "%u", (unsigned)app->plugin_count);
	lm_page_add(page, "Plugins", text, LM_ACT_PLUGINS, 0);
	lm_page_add(page, "System", "", LM_ACT_SYSTEM, 0);
	snprintf(text, sizeof text, "%u game%s", (unsigned)app->library.count, app->library.count == 1 ? "" : "s");
	lm_page_add(page, "Scan for games", text, LM_ACT_SCAN, 0);
	snprintf(text, sizeof text, "%u folder%s", (unsigned)app->library.root_count, app->library.root_count == 1 ? "" : "s");
	lm_page_add(page, "Game folders", text, LM_ACT_FOLDERS, 0);
	for (int i = 0; i < LM_SETTING_COUNT; i++)
		lm_page_add(page, SETTINGS[i].label, SETTINGS[i].labels[app->settings[i]], LM_ACT_SETTING, i);
	lm_page_add(page, "Theme", lm_theme_preset_name(&app->theme), LM_ACT_THEME, 0);
	lm_page_add(page, "Music", "Back on the games", LM_ACT_MUSIC, 0);
	lm_page_add(page, "Exit to the Xbox dashboard", "", LM_ACT_EXIT, 0);
	if (page->selected >= page->count)
		page->selected = 0;
}

void lm_settings_refresh(lm_app *app)
{
	for (size_t i = 0; i < app->depth; i++) {
		lm_page *page = app->stack[i];
		if (!page->lua && page->kind == LM_PAGE_LIST && strcmp(page->title, "Settings") == 0)
			fill_settings(app, page);
	}
}

void lm_settings_open(lm_app *app)
{
	lm_page *page = lm_app_push_page(app, "Settings", 0);
	if (page)
		fill_settings(app, page);
}

/* A setting moved on to its next value, saved, and put into effect. */
static void cycle(lm_app *app, lm_page *page, int id)
{
	if (id < 0 || id >= LM_SETTING_COUNT)
		return;
	const setting_def *def = &SETTINGS[id];
	app->settings[id] = (app->settings[id] + 1) % def->count;
	const char *value = def->values[app->settings[id]];
	if (lm_config_write(app->base, def->key, &value, 1, def->comment) == 0)
		lm_log("config: %s = %s", def->key, value);
	else
		lm_app_notify(app, "Couldn't save lumen.ini");
	if (id == LM_SET_GAMES_VIEW)
		app->covers = app->settings[id] == 1;
	else if (id == LM_SET_GAMESHARE)
		lm_app_gameshare_apply(app);
	else if (id == LM_SET_MAIN_SCREEN)
		lm_games_start(app, 1);
	fill_settings(app, page);
}

int lm_settings_activate(lm_app *app, lm_page *page, const lm_item *item)
{
	switch (item->action) {
	case LM_ACT_SETTINGS:
		lm_settings_open(app);
		return 1;
	case LM_ACT_SETTING:
		cycle(app, page, item->arg);
		return 1;
	default:
		return 0;
	}
}
