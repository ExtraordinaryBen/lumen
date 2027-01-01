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
	[LM_SET_FTP] = { "ftp", "FTP server", { "off", "on" }, { "Off", "On" }, 2,
		"The FTP server, for copying files to and from the console's drives while Lumen runs: off or on." },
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

/* How the other consoles see this one: lumen.ini's gameshare_name, or what Game Share made of it. */
static void gameshare_name(lm_app *app, char *out, size_t out_bytes)
{
	lm_gameshare_status status;
	if (app->gameshare_config.name[0]) {
		snprintf(out, out_bytes, "%s", app->gameshare_config.name);
		return;
	}
	if (app->gameshare) {
		lm_gameshare_status_get(app->gameshare, &status);
		if (status.name[0]) {
			snprintf(out, out_bytes, "%s", status.name);
			return;
		}
	}
	snprintf(out, out_bytes, "%s (its address)", lm_gameshare_console());
}

/* Where downloaded folder games go: lumen.ini's gameshare_folder, or the first game folder that's there. */
static void gameshare_folder(lm_app *app, char *out, size_t out_bytes)
{
	if (app->gameshare_config.folder[0]) {
		snprintf(out, out_bytes, "%s", app->gameshare_config.folder);
		return;
	}
	lm_gameshare_destination(app->gameshare, 0, out, out_bytes);
	if (!out[0])
		snprintf(out, out_bytes, "the first game folder");
}

static const char FOLDERS_TITLE[] = "Downloads to";
static const char FOLDER_COMMENT[] =
	"Where Game Share's downloaded folder games go: the first game folder that's there unless set. Packages go to the\n"
	"# console's Content\\0000000000000000.";
static const char NAME_COMMENT[] = "How the other consoles see this one in Game Share: \"Xbox 360 (<its address's last "
	"number>)\" unless set.";

/* Game Share's settings written to lumen.ini and put into effect: the node started again, a download carrying on. */
static void gameshare_save(lm_app *app, const char *key, const char *value, const char *comment)
{
	if (lm_config_write(app->base, key, &value, value[0] ? 1 : 0, comment) == 0)
		lm_log("config: %s = %s", key, value);
	else
		lm_app_notify(app, LM_NOT_SAVED);
	lm_app_gameshare_restart(app);
	lm_settings_refresh(app);
}

/* The name typed: spaces trimmed, and printable ASCII only, as the other consoles show it; empty for the default. */
static void name_typed(lm_app *app, const char *text, int arg, const char *path)
{
	(void)arg;
	(void)path;
	if (text == NULL)
		return;
	char name[sizeof app->gameshare_config.name];
	size_t n = 0;
	while (*text == ' ')
		text++;
	for (; *text && n + 1 < sizeof name; text++)
		name[n++] = (unsigned char)*text >= 0x20 && (unsigned char)*text < 0x7f ? *text : '_';
	while (n && name[n - 1] == ' ')
		n--;
	name[n] = '\0';
	if (strcmp(name, app->gameshare_config.name) == 0)
		return;
	snprintf(app->gameshare_config.name, sizeof app->gameshare_config.name, "%s", name);
	gameshare_save(app, "gameshare_name", name, NAME_COMMENT);
	char note[LM_LABEL_BYTES];
	snprintf(note, sizeof note, "Game Share's name: %s%s", name[0] ? name : lm_gameshare_console(),
		name[0] ? "" : " (its address)");
	lm_app_notify(app, note);
}

/* Where downloads go: the first game folder that's there, or one of the game folders, which are shared too, so a game
 * downloaded is on the games at once. */
static void fill_folders(lm_app *app, lm_page *page)
{
	lm_page_clear(page);
	const char *chosen = app->gameshare_config.folder;
	lm_page_add(page, "The first game folder", chosen[0] ? "" : "in use", LM_ACT_GAMESHARE_FOLDER, -1);
	for (size_t i = 0; i < app->library.root_count; i++)
		lm_page_add(page, app->library.roots[i], strcmp(chosen, app->library.roots[i]) == 0 ? "in use" : "",
			LM_ACT_GAMESHARE_FOLDER, (int)i);
	/* A folder lumen.ini names that isn't a game folder, shown so it can be left. */
	int listed = !chosen[0];
	for (size_t i = 0; i < app->library.root_count && !listed; i++)
		listed = strcmp(chosen, app->library.roots[i]) == 0;
	if (!listed)
		lm_page_add(page, chosen, "in use \xC2\xB7 not a game folder", LM_ACT_NONE, 0);
	snprintf(page->empty, sizeof page->empty, "No game folders. Menu > Games > Game folders adds them.");
}

/* The Menu, which Start opens from the games, and its areas' pages. */

enum {
	PAGE_MENU,
	PAGE_GAMES,
	PAGE_GAMESHARE,
	PAGE_PLUGINS,
	PAGE_SETTINGS,
	PAGE_COUNT,
};

static const char *const PAGE_TITLES[PAGE_COUNT] = {
	[PAGE_MENU] = "Menu",
	[PAGE_GAMES] = "Games",
	[PAGE_GAMESHARE] = "Game Share",
	[PAGE_PLUGINS] = "Plugins",
	[PAGE_SETTINGS] = "Settings",
};

static void add_setting(lm_app *app, lm_page *page, int id)
{
	lm_page_add(page, SETTINGS[id].label, SETTINGS[id].labels[app->settings[id]], LM_ACT_SETTING, id);
}

/* The plugins' entries for an area (lumen.menu's), in the order they were added; how many. */
size_t lm_settings_add_entries(lm_app *app, lm_page *page, int area)
{
	size_t added = 0;
	for (size_t i = 0; i < app->menu_count; i++) {
		if ((int)app->menu[i].area == area) {
			lm_page_add(page, app->menu[i].label, "", LM_ACT_MENU, (int)i);
			added++;
		}
	}
	return added;
}

/* The Menu: an area a row, then Exit. */
static void fill_menu(lm_app *app, lm_page *page)
{
	char text[32];
	snprintf(text, sizeof text, "%u game%s", (unsigned)app->library.count, app->library.count == 1 ? "" : "s");
	lm_page_add(page, "Games", text, LM_ACT_AREA, PAGE_GAMES);
	lm_page_add(page, "Music", "Back on the games", LM_ACT_MUSIC, 0);
	lm_page_add(page, "Photos", "", LM_ACT_PHOTOS, 0);
	lm_page_add(page, "Game Share", SETTINGS[LM_SET_GAMESHARE].labels[app->settings[LM_SET_GAMESHARE]], LM_ACT_AREA,
		PAGE_GAMESHARE);
	lm_page_add(page, "Files", "", LM_ACT_FILES, 0);
	snprintf(text, sizeof text, "%u", (unsigned)app->plugin_count);
	lm_page_add(page, "Plugins", text, LM_ACT_AREA, PAGE_PLUGINS);
	lm_page_add(page, "Settings", lm_theme_preset_name(&app->theme), LM_ACT_AREA, PAGE_SETTINGS);
	lm_page_add(page, "System", "", LM_ACT_SYSTEM, 0);
	/* On the original Xbox Lumen is the dashboard, so ending it starts the console again (lm_exit). */
	lm_page_add(page, strcmp(lm_platform_name, "xbox") == 0 ? "Restart the console" : "Exit to the Xbox dashboard", "", LM_ACT_EXIT, 0);
}

/* Games: scanning and the folders, how the games show, and the plugins' entries for them. */
static void fill_games(lm_app *app, lm_page *page)
{
	char text[32];
	snprintf(text, sizeof text, "%u game%s", (unsigned)app->library.count, app->library.count == 1 ? "" : "s");
	lm_page_add(page, "Scan for games", text, LM_ACT_SCAN, 0);
	snprintf(text, sizeof text, "%u folder%s", (unsigned)app->library.root_count, app->library.root_count == 1 ? "" : "s");
	lm_page_add(page, "Game folders", text, LM_ACT_FOLDERS, 0);
	add_setting(app, page, LM_SET_MAIN_SCREEN);
	add_setting(app, page, LM_SET_GAMES_VIEW);
	add_setting(app, page, LM_SET_SCAN_AT_START);
	add_setting(app, page, LM_SET_ONLINE);
	lm_settings_add_entries(app, page, LM_AREA_GAMES);
}

/* Game Share: on or off first; while it's on, the plugins' pages for it (the gameshare plugin's), its name and where it
 * downloads to. */
static void fill_gameshare(lm_app *app, lm_page *page)
{
	add_setting(app, page, LM_SET_GAMESHARE);
	if (app->settings[LM_SET_GAMESHARE] != 1) {
		lm_page_add(page, "Shares games with the other consoles on your network running Lumen", "", LM_ACT_NONE, 0);
		return;
	}
	lm_settings_add_entries(app, page, LM_AREA_GAMESHARE);
	char name[64], folder[LM_PATH_BYTES];
	gameshare_name(app, name, sizeof name);
	gameshare_folder(app, folder, sizeof folder);
	lm_page_add(page, "Name", name, LM_ACT_GAMESHARE_NAME, 0);
	lm_page_add(page, "Downloads to", folder, LM_ACT_GAMESHARE_FOLDERS, 0);
}

/* Plugins: the plugins' own entries, then Manage plugins. */
static void fill_plugins(lm_app *app, lm_page *page)
{
	lm_settings_add_entries(app, page, LM_AREA_PLUGINS);
	char text[32];
	snprintf(text, sizeof text, "%u plugin%s", (unsigned)app->plugin_count, app->plugin_count == 1 ? "" : "s");
	lm_page_add(page, "Manage plugins", text, LM_ACT_PLUGINS, 0);
}

/* Settings: the look and the rest that isn't an area's: Theme, Color scheme, the clock, and the FTP server, with where to find it
 * and how to log in while it's on. */
static void fill_look(lm_app *app, lm_page *page)
{
	char layout[LM_THEME_NAME];
	lm_theme_layout_label(&app->theme, layout, sizeof layout);
	lm_page_add(page, "Theme", layout, LM_ACT_LAYOUTS, 0);
	lm_page_add(page, "Color scheme", lm_theme_preset_name(&app->theme), LM_ACT_THEME, 0);
	add_setting(app, page, LM_SET_CLOCK);
	add_setting(app, page, LM_SET_FTP);
	if (app->settings[LM_SET_FTP] != 1)
		return;
	lm_ftp_status status;
	lm_ftp_status_get(app->ftp, &status);
	lm_page_add(page, "FTP address", status.running ? status.address : status.state, LM_ACT_NONE, 0);
	lm_page_add(page, "FTP user", app->ftp_config.user, LM_ACT_FTP_USER, 0);
	lm_page_add(page, "FTP password", app->ftp_config.password, LM_ACT_FTP_PASSWORD, 0);
}

static void fill_page(lm_app *app, lm_page *page, int which)
{
	static void (*const FILLS[PAGE_COUNT])(lm_app *, lm_page *) = {
		[PAGE_MENU] = fill_menu,
		[PAGE_GAMES] = fill_games,
		[PAGE_GAMESHARE] = fill_gameshare,
		[PAGE_PLUGINS] = fill_plugins,
		[PAGE_SETTINGS] = fill_look,
	};
	lm_page_clear(page);
	FILLS[which](app, page);
	lm_page_clamp(page);
}

/* Which of these pages a page is, by its title; -1 for none. */
static int page_of(const lm_page *page)
{
	if (page->lua || page->kind != LM_PAGE_LIST)
		return -1;
	for (int i = 0; i < PAGE_COUNT; i++)
		if (strcmp(page->title, PAGE_TITLES[i]) == 0)
			return i;
	return -1;
}

void lm_settings_refresh(lm_app *app)
{
	for (size_t i = 0; i < app->depth; i++) {
		const int which = page_of(app->stack[i]);
		if (which >= 0)
			fill_page(app, app->stack[i], which);
	}
}

static void open_page(lm_app *app, int which)
{
	if (which < 0 || which >= PAGE_COUNT)
		return;
	lm_page *page = lm_app_push_page(app, PAGE_TITLES[which], 0);
	if (page)
		fill_page(app, page, which);
}

void lm_settings_open(lm_app *app)
{
	open_page(app, PAGE_MENU);
}

/* A setting moved on to its next value, saved, and put into effect. */
static void cycle(lm_app *app, int id)
{
	if (id < 0 || id >= LM_SETTING_COUNT)
		return;
	const setting_def *def = &SETTINGS[id];
	/* The original Xbox has none of the kinds of game that come after "All games". */
	const int count = id == LM_SET_MAIN_SCREEN && strcmp(lm_platform_name, "xbox") == 0 ? 2 : def->count;
	app->settings[id] = (app->settings[id] + 1) % count;
	const char *value = def->values[app->settings[id]];
	if (lm_config_write(app->base, def->key, &value, 1, def->comment) == 0)
		lm_log("config: %s = %s", def->key, value);
	else
		lm_app_notify(app, LM_NOT_SAVED);
	if (id == LM_SET_GAMES_VIEW)
		app->covers = app->settings[id] == 1;
	else if (id == LM_SET_GAMESHARE)
		lm_app_gameshare_apply(app);
	else if (id == LM_SET_MAIN_SCREEN)
		lm_games_start(app, 1);
	else if (id == LM_SET_FTP)
		lm_app_ftp_apply(app);
	lm_settings_refresh(app);
}

/* The FTP server's user or password typed (arg 0 the user, 1 the password): saved to lumen.ini, and the server started
 * again so the new login holds. */
static void ftp_typed(lm_app *app, const char *text, int arg, const char *path)
{
	(void)path;
	if (text == NULL)
		return;
	char *field = arg ? app->ftp_config.password : app->ftp_config.user;
	const size_t bytes = arg ? sizeof app->ftp_config.password : sizeof app->ftp_config.user;
	if (text[0] == '\0' || strlen(text) >= bytes || strchr(text, ' ')) {
		lm_app_notify(app, "A login is 1 to 32 characters, with no spaces");
		return;
	}
	snprintf(field, bytes, "%s", text);
	static const char COMMENT_USER[] = "The FTP server's user: xbox unless set.";
	static const char COMMENT_PASSWORD[] = "The FTP server's password: xbox unless set. Plain text, for a home network you trust.";
	const char *key = arg ? "ftp_password" : "ftp_user";
	if (lm_config_write(app->base, key, &text, 1, arg ? COMMENT_PASSWORD : COMMENT_USER) == 0)
		lm_log("config: %s saved", key);
	else
		lm_app_notify(app, LM_NOT_SAVED);
	lm_app_ftp_restart(app);
	lm_settings_refresh(app);
}

void lm_settings_poll(lm_app *app)
{
	/* The FTP server's page row when it changes (it listens once the network's up), and a toast for each login. */
	lm_ftp_status status;
	lm_ftp_status_get(app->ftp, &status);
	char shown[sizeof app->ftp_shown];
	snprintf(shown, sizeof shown, "%d|%s|%s", status.running, status.state, status.address);
	if (strcmp(shown, app->ftp_shown) != 0) {
		snprintf(app->ftp_shown, sizeof app->ftp_shown, "%s", shown);
		lm_settings_refresh(app);
	}
	char peer[24] = "";
	const uint32_t logins = lm_ftp_logins(app->ftp, peer, sizeof peer);
	if (logins > app->ftp_logins) {
		char text[64];
		snprintf(text, sizeof text, "FTP: %s logged in", peer);
		lm_app_notify(app, text);
	}
	app->ftp_logins = logins;
}

int lm_settings_activate(lm_app *app, lm_page *page, const lm_item *item)
{
	switch (item->action) {
	case LM_ACT_SETTINGS:
		lm_settings_open(app);
		return 1;
	case LM_ACT_SETTING:
		cycle(app, item->arg);
		return 1;
	case LM_ACT_AREA:
		open_page(app, item->arg);
		return 1;
	case LM_ACT_FTP_USER:
		lm_app_ask_text(app, "FTP user", app->ftp_config.user, sizeof app->ftp_config.user, ftp_typed, 0, NULL);
		return 1;
	case LM_ACT_FTP_PASSWORD:
		lm_app_ask_text(app, "FTP password", app->ftp_config.password, sizeof app->ftp_config.password, ftp_typed, 1,
			NULL);
		return 1;
	case LM_ACT_GAMESHARE_NAME:
		lm_app_ask_text(app, "Name: how the other consoles see this one", app->gameshare_config.name,
			sizeof app->gameshare_config.name, name_typed, 0, NULL);
		return 1;
	case LM_ACT_GAMESHARE_FOLDERS: {
		lm_page *opened = lm_app_push_page(app, FOLDERS_TITLE, 0);
		if (opened)
			fill_folders(app, opened);
		return 1;
	}
	case LM_ACT_GAMESHARE_FOLDER: {
		const char *folder = item->arg >= 0 && (size_t)item->arg < app->library.root_count ?
			app->library.roots[item->arg] : "";
		char note[LM_LABEL_BYTES + LM_PATH_BYTES];
		snprintf(note, sizeof note, "Game Share downloads to %s", folder[0] ? folder : "the first game folder");
		lm_app_close_page(app, page->id);
		if (strcmp(folder, app->gameshare_config.folder) != 0) {
			snprintf(app->gameshare_config.folder, sizeof app->gameshare_config.folder, "%s", folder);
			gameshare_save(app, "gameshare_folder", folder, FOLDER_COMMENT);
		}
		lm_app_notify(app, note);
		return 1;
	}
	default:
		return 0;
	}
}
