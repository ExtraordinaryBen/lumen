#include "lm_app.h"

#include <ctype.h>
#include <stdio.h>
#include <sys/stat.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "lm_db.h"
#include "lm_dev.h"
#include "lm_disc.h"
#include "lm_editor.h"
#include "lm_files.h"
#include "lm_folders.h"
#include "lm_games.h"
#include "lm_lua.h"
#include "lm_netgames.h"
#include "lm_settings.h"
#include "lm_platform.h"
#include "lm_plugins.h"
#include "lm_system.h"
#include "lm_stfs.h"

enum {
	REPEAT_DELAY_MS = 400,
	REPEAT_EVERY_MS = 90,
	/* How long a game asked for during a download waits to be asked for again. */
	CONFIRM_LAUNCH_MS = 5000,
	/* A frame of the core's this long or longer is logged, with where its time went. */
	SLOW_FRAME_MS = 100,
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
	item->swatch = 0;
	item->has_swatch = 0;
	item->icon = LM_ICON_NONE;
	item->image = 0;
	page->version++;
	return item;
}

int lm_page_add_image(lm_page *page, const char *path)
{
	char (*images)[LM_PATH_BYTES] = realloc(page->images, (page->image_count + 1) * sizeof *images);
	if (images == NULL)
		return 0;
	page->images = images;
	snprintf(images[page->image_count], sizeof images[0], "%s", path);
	return (int)++page->image_count;
}

const char *lm_page_picture(const lm_page *page)
{
	if (page->selected < page->count) {
		const int image = page->items[page->selected].image;
		if (image > 0 && (size_t)image <= page->image_count)
			return page->images[image - 1];
	}
	return page->picture[0] ? page->picture : NULL;
}

void lm_page_clear(lm_page *page)
{
	page->count = 0;
	page->image_count = 0;
	page->version++;
}

void lm_page_changed(lm_page *page)
{
	page->version++;
}

void lm_page_clamp(lm_page *page)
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
	free(page->images);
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

size_t lm_app_notify(lm_app *app, const char *text)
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
	return slot;
}

/* The built-in pages */

void lm_size_text(uint64_t bytes, char *out, size_t out_bytes)
{
	const uint64_t mb = 1024 * 1024, gb = mb * 1024;
	if (bytes >= gb)
		snprintf(out, out_bytes, "%.1f GB", (double)bytes / (double)gb);
	else
		snprintf(out, out_bytes, "%u MB", (unsigned)((bytes + mb / 2) / mb));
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
	case LM_ACT_EXIT:
		lm_app_exit(app);
		break;
	default:
		if (!lm_netgames_activate(app, page, &item) && !lm_games_activate(app, page, &item) &&
			!lm_settings_activate(app, page, &item) &&
			!lm_plugins_activate(app, page, &item) && !lm_system_activate(app, page, &item) &&
			!lm_files_activate(app, page, &item) &&
			!lm_editor_activate(app, page, &item) && !lm_music_activate(app, page, &item) &&
			!lm_photos_activate(app, page, &item) &&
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

/* The triggers: LT scrolls up and RT down, by how far down they are. A touch past TRIGGER_PRESS moves one item, at
 * once; held past TRIGGER_HOLD_MS it goes on, from TRIGGER_MIN_RATE items a second at the lightest to TRIGGER_MAX_RATE
 * all the way down, the rate growing with the square of the depth, so the light range has fine control and the far end
 * is fast. Let go below TRIGGER_RELEASE (lower than the press, so a trigger resting there doesn't flutter). Stops at the
 * ends of the page, not round them as the d-pad does. */
enum {
	TRIGGER_PRESS = 30,
	TRIGGER_RELEASE = 18,
	TRIGGER_HOLD_MS = 350,
	TRIGGER_MIN_RATE = 4,
	TRIGGER_MAX_RATE = 90,
};

static void scroll_by(lm_page *page, long by)
{
	if (page->count == 0)
		return;
	long selected = (long)page->selected + by;
	selected = selected < 0 ? 0 : selected >= (long)page->count ? (long)page->count - 1 : selected;
	page->selected = (size_t)selected;
}

static void trigger_scroll(lm_app *app, uint64_t now_ms)
{
	/* The deeper trigger, as down if both are; the direction it had counts as pressed until it's let go. */
	const int dir = app->trigger[1] > app->trigger[0] ? 1 : -1;
	const int depth = app->trigger[dir == 1 ? 1 : 0];
	const int limit = app->scroll_dir == dir ? TRIGGER_RELEASE : TRIGGER_PRESS;
	lm_page *page = lm_app_top(app);
	if (depth < limit || page == NULL || app->dialog.id) {
		app->scroll_dir = 0;
		return;
	}
	if (app->scroll_dir != dir) {
		app->scroll_dir = dir;
		app->scroll_since_ms = app->scroll_last_ms = now_ms;
		app->scroll_owed = 0;
		scroll_by(page, dir);
		return;
	}
	const uint64_t since = now_ms - app->scroll_last_ms;
	app->scroll_last_ms = now_ms;
	if (now_ms - app->scroll_since_ms < TRIGGER_HOLD_MS)
		return;
	/* Items a second, in thousandths, from how far down: 0 at the press, 1000 all the way. */
	const uint64_t t = depth <= TRIGGER_PRESS ? 0 : (uint64_t)(depth - TRIGGER_PRESS) * 1000 / (255 - TRIGGER_PRESS);
	const uint64_t rate = (uint64_t)TRIGGER_MIN_RATE * 1000 + (uint64_t)(TRIGGER_MAX_RATE - TRIGGER_MIN_RATE) * t * t / 1000;
	app->scroll_owed += (uint32_t)(rate * since / 1000);
	const long steps = (long)(app->scroll_owed / 1000);
	app->scroll_owed %= 1000;
	if (steps)
		scroll_by(page, dir * steps);
}

void lm_app_set_triggers(lm_app *app, int left, int right)
{
	app->trigger[0] = left < 0 ? 0 : left > 255 ? 255 : left;
	app->trigger[1] = right < 0 ? 0 : right > 255 ? 255 : right;
}

static void handle(lm_app *app, uint32_t pressed)
{
	if (app->dialog.id) {
		lm_dialog_press(app, pressed);
		return;
	}
	lm_page *page = lm_app_top(app);
	if (page == NULL)
		return;
	if (lm_music_press(app, page, pressed) || lm_theme_press(app, page, pressed) || lm_photos_press(app, page, pressed))
		return;
	pressed &= ~(uint32_t)lm_games_press(app, page, pressed);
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
	else if (pressed & LM_IN_B) {
		if (!lm_folders_back(app, page) && !lm_files_back(app, page) && !lm_editor_back(app, page) &&
			!lm_theme_back(app, page))
			go_back(app);
	}
	else if ((pressed & LM_IN_START) && app->depth == 1)
		lm_settings_open(app);
	else if (pressed & LM_IN_START) {
		if (!lm_folders_menu(app, page))
			lm_files_menu(app, page);
	}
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
 * Menu > Games > Game folders writes the scan lines (lm_folders.c). */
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
		} else if (strcmp(key, "photos") == 0) {
			lm_photos_add_root(app, value);
		} else if (strcmp(key, "photo_interval") == 0) {
			lm_photos_set_interval(app, value);
		} else if (strcmp(key, "scan") == 0) {
			app->scan_set = 1;
			if (*value && lm_library_add_root(&app->library, value) != 0)
				lm_log("config: too many scan folders, %s left out", value);
		} else if (!lm_gameshare_read(&app->gameshare_config, key, value) && !lm_ftp_read(&app->ftp_config, key, value) &&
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
	} else if (strcmp(lm_platform_name, "xbox") == 0) {
		/* The original Xbox: a game is a folder with a default.xbe, on the hard disk's E:, F: or G:. */
		static const char *const roots[] = { "E:\\Games", "F:\\Games", "G:\\Games" };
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
	lm_ftp_config_init(&app->ftp_config);
	read_config(app);
	app->dev = lm_dev_start(app->base);
	app->covers = app->settings[LM_SET_GAMES_VIEW] == 1;
	if (!app->scan_set)
		default_roots(app);
	if (!app->music_set)
		lm_music_default_roots(app);
	if (!app->photos_set)
		lm_photos_default_roots(app);
	lm_games_load(app);
	/* The main screen: what Settings' Main screen shows says, the favorites unless it says otherwise. */
	lm_page *games = lm_app_push_page(app, "Favorites", 0);
	if (games == NULL)
		return -1;
	games->kind = LM_PAGE_GAMES;
	lm_games_start(app, 0);
	app->disc = lm_disc_open(lm_disc_root());
	lm_app_gameshare_apply(app);
	lm_app_ftp_apply(app);
	lm_plugins_start(app);
	lm_games_fill(app, games);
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
	/* Ending Lumen would leave a copy half done. */
	if (lm_files_busy(app)) {
		snprintf(error, error_bytes, "files are being copied, moved or deleted. Wait for that, or cancel it in Files");
		lm_log("launch: %s refused, as Files is busy", path);
		return -1;
	}
	if (lm_gameshare_busy(app->gameshare) &&
		(strcmp(app->confirm_launch, path) != 0 || app->now_ms >= app->confirm_until_ms)) {
		snprintf(app->confirm_launch, sizeof app->confirm_launch, "%s", path);
		app->confirm_until_ms = app->now_ms + CONFIRM_LAUNCH_MS;
		snprintf(error, error_bytes, "a download is running. Start it again to pause it until you're back in Lumen");
		lm_log("launch: %s waits, as a download is running", path);
		return -1;
	}
	if (lm_ftp_busy(app->ftp) &&
		(strcmp(app->confirm_launch, path) != 0 || app->now_ms >= app->confirm_until_ms)) {
		snprintf(app->confirm_launch, sizeof app->confirm_launch, "%s", path);
		app->confirm_until_ms = app->now_ms + CONFIRM_LAUNCH_MS;
		snprintf(error, error_bytes, "a file is being copied over FTP. Start it again to stop the copy");
		lm_log("launch: %s waits, as an FTP transfer is running", path);
		return -1;
	}
	app->confirm_launch[0] = '\0';
	lm_log("launch: %s", path);
	/* Before it starts, as Lumen ends with it: the main screen starts on it next time. */
	if (strcmp(path, app->last_launched) != 0) {
		snprintf(app->last_launched, sizeof app->last_launched, "%s", path);
		if (app->db && lm_db_set_last_launched(app->db, path) != 0)
			lm_log("db: the game launched last couldn't be saved");
	}
	lm_music_stop(app);
	/* Nothing is shared while a game runs. */
	lm_app_gameshare_stop(app);
	lm_app_ftp_stop(app);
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
	lm_app_ftp_apply(app);
	return result;
}

void lm_app_exit(lm_app *app)
{
	if (app->system_ui) {
		app->pending_exit = 1;
		lm_log("exit: once the Guide closes");
		return;
	}
	if (lm_files_busy(app)) {
		lm_app_notify(app, "Files are being copied, moved or deleted. Wait for that, or cancel it in Files");
		return;
	}
	lm_log("exit: to the Xbox dashboard");
	lm_app_gameshare_stop(app);
	lm_app_ftp_stop(app);
	lm_exit();
}

int lm_app_power(lm_app *app, int restart, char *error, size_t error_bytes)
{
	if (app->system_ui) {
		snprintf(error, error_bytes, "the Guide is open");
		return -1;
	}
	if (lm_ftp_busy(app->ftp)) {
		snprintf(error, error_bytes, "a file is being copied over FTP");
		return -1;
	}
	if (lm_files_busy(app)) {
		snprintf(error, error_bytes, "files are being copied, moved or deleted");
		return -1;
	}
	lm_log("power: %s", restart ? "starting the console again" : "turning the console off");
	lm_music_stop(app);
	lm_app_gameshare_stop(app);
	lm_app_ftp_stop(app);
	const int result = restart ? lm_restart(error, error_bytes) : lm_power_off(error, error_bytes);
	if (result != 0) {
		lm_log("power: %s", error);
		lm_app_gameshare_apply(app);
		lm_app_ftp_apply(app);
	}
	return result;
}

void lm_app_gameshare_apply(lm_app *app)
{
	const int on = app->settings[LM_SET_GAMESHARE] == 1;
	if (on && app->gameshare == NULL) {
		/* The games' ids from its last run, so it reads only the games new or changed since; and the downloads it had
		 * still to do, carried on with. */
		free(app->shared_ids);
		app->shared_ids = NULL;
		const long known_count = app->db ? lm_db_shared_ids(app->db, &app->shared_ids) : 0;
		app->shared_id_count = known_count > 0 ? (size_t)known_count : 0;
		lm_download *queue = NULL;
		const long queue_count = app->db ? lm_db_downloads(app->db, &queue) : 0;
		if (queue_count > 0)
			lm_log("gameshare: carrying on with %ld download%s", queue_count, queue_count == 1 ? "" : "s");
		app->downloads_ended = 0;
		app->gameshare = lm_gameshare_start(&app->gameshare_config, &app->library, app->base, app->shared_ids,
			app->shared_id_count, queue, queue_count > 0 ? (size_t)queue_count : 0);
		free(queue);
	} else if (!on && app->gameshare) {
		lm_app_gameshare_stop(app);
	}
}

void lm_app_gameshare_stop(lm_app *app)
{
	lm_download *downloads;
	size_t count;
	if (app->gameshare == NULL)
		return;
	const int changed = lm_gameshare_stop(app->gameshare, &downloads, &count);
	app->gameshare = NULL;
	if (changed)
		lm_netgames_keep_downloads(app, downloads, count);
	free(downloads);
}

void lm_app_ftp_apply(lm_app *app)
{
	const int on = app->settings[LM_SET_FTP] == 1;
	if (on && app->ftp == NULL) {
		/* A PC shows Lumen's own folder; the consoles, the 360 and the original Xbox, their drives. */
		if (strcmp(lm_platform_name, "xbox360") != 0 && strcmp(lm_platform_name, "xbox") != 0)
			snprintf(app->ftp_config.root, sizeof app->ftp_config.root, "%s", app->base);
		app->ftp = lm_ftp_start(&app->ftp_config);
		if (app->ftp == NULL)
			lm_log("ftp: it didn't start");
	} else if (!on && app->ftp) {
		lm_app_ftp_stop(app);
	}
}

void lm_app_ftp_stop(lm_app *app)
{
	if (app->ftp == NULL)
		return;
	lm_ftp_stop(app->ftp);
	app->ftp = NULL;
}

void lm_app_ftp_restart(lm_app *app)
{
	if (app->ftp == NULL)
		return;
	lm_app_ftp_stop(app);
	lm_app_ftp_apply(app);
}

void lm_app_gameshare_restart(lm_app *app)
{
	if (app->gameshare == NULL)
		return;
	if (lm_gameshare_busy(app->gameshare))
		lm_log("gameshare: starting again during a download; it carries on from where it got to");
	lm_app_gameshare_stop(app);
	lm_app_gameshare_apply(app);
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
		lm_games_disc_changed(app, &disc);
	/* While text is asked for, the platform's keyboard has the controller; buttons held then don't press after. */
	if (poll_ask(app)) {
		app->held = buttons;
		app->scroll_dir = 0;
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
	trigger_scroll(app, now_ms);
	handle(app, pressed);
	took[0] = lm_now_ms() - mark, mark += took[0];
	lm_games_poll(app);
	took[1] = lm_now_ms() - mark, mark += took[1];
	lm_netgames_poll(app);
	lm_settings_poll(app);
	if (lm_dev_restart_wanted(app->dev))
		dev_restart(app);
	if (lm_dev_reload_wanted(app->dev))
		lm_plugins_reload(app);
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
	lm_app_gameshare_stop(app);
	lm_app_ftp_stop(app);
	free(app->shared_ids);
	app->shared_ids = NULL;
	free(app->queue);
	app->queue = NULL;
	lm_dev_stop(app->dev);
	app->dev = NULL;
	lm_library_scan_cancel(app->scan_job);
	app->scan_job = NULL;
	free(app->net);
	app->net = NULL;
	app->net_count = 0;
	lm_music_free(app);
	lm_photos_free(app);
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
