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
	MARGIN_X = 64,
	TITLE_Y = 84,
	RULE_Y = 136,
	LIST_Y = 152,
	ROW_H = 44,
	FOOTER_Y = 660,
	TEXT_SCALE = 2,
};

/* Colours, 0xAARRGGBB. */
enum {
	BACKGROUND = 0xFF0E1420,
	TEXT = 0xFFE8ECF4,
	DIM = 0xFF8792A8,
	ACCENT = 0xFF4FC3B0,
	SELECTED = 0x604FC3B0,
	RULE = 0xFF263248,
	TOAST_BG = 0xE0182234,
	BUTTON_A = 0xFF6CCB5F,
	BUTTON_B = 0xFFE5534B,
	BUTTON_Y = 0xFFE8C547,
};

static const uint32_t REPEATING = LM_IN_UP | LM_IN_DOWN | LM_IN_LB | LM_IN_RB | LM_IN_LEFT | LM_IN_RIGHT;

uint32_t lm_app_background(void)
{
	return BACKGROUND;
}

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
	return item;
}

void lm_page_clear(lm_page *page)
{
	page->count = 0;
}

static void clamp_selection(lm_page *page)
{
	if (page->selected >= page->count)
		page->selected = page->count ? page->count - 1 : 0;
	if (page->selected < page->top)
		page->top = page->selected;
	if (page->selected >= page->top + LM_ROWS)
		page->top = page->selected - LM_ROWS + 1;
	if (page->top + LM_ROWS > page->count)
		page->top = page->count > LM_ROWS ? page->count - LM_ROWS : 0;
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
	snprintf(page->empty, sizeof page->empty, "No games found. Press Y to scan again.");
	clamp_selection(page);
}

static void open_games(lm_app *app)
{
	lm_page *page = lm_app_push_page(app, "Games", 0);
	if (page)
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
		if (!app->stack[i]->lua && strcmp(app->stack[i]->title, "Games") == 0)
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
	clamp_selection(page);
}

static void handle(lm_app *app, uint32_t pressed)
{
	lm_page *page = lm_app_top(app);
	if (page == NULL)
		return;
	if (pressed & LM_IN_UP)
		move(page, -1);
	if (pressed & LM_IN_DOWN)
		move(page, 1);
	if (pressed & (LM_IN_LB | LM_IN_LEFT))
		move(page, -LM_ROWS);
	if (pressed & (LM_IN_RB | LM_IN_RIGHT))
		move(page, LM_ROWS);
	if (pressed & LM_IN_A)
		activate(app, page);
	else if (pressed & LM_IN_B)
		go_back(app);
	else if ((pressed & LM_IN_Y) && !page->lua && strcmp(page->title, "Games") == 0)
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

/* Drawing */

static size_t columns_of(const char *text);

/* The bytes of text's first count code points. */
static size_t prefix_bytes(const char *text, size_t count)
{
	size_t bytes = 0;
	for (size_t chars = 0; text[bytes] && chars < count; chars++) {
		bytes++;
		while ((text[bytes] & 0xC0) == 0x80)
			bytes++;
	}
	return bytes;
}

/* text cut to at most columns characters, counting UTF-8 code points, ending in "..." when cut. */
static void fit(char *out, size_t out_bytes, const char *text, size_t columns)
{
	size_t keep = prefix_bytes(text, columns);
	const char *dots = "";
	if (text[keep] != '\0') {
		keep = prefix_bytes(text, columns > 3 ? columns - 3 : 0);
		dots = columns >= 3 ? "..." : "";
	}
	snprintf(out, out_bytes, "%.*s%s", (int)keep, text, dots);
}

static size_t columns_of(const char *text)
{
	size_t chars = 0;
	for (const char *p = text; *p; p++)
		chars += (*p & 0xC0) != 0x80;
	return chars;
}

static void draw_text(const lm_canvas *canvas, int32_t x, int32_t y, uint32_t scale, uint32_t argb, const char *text)
{
	canvas->text(canvas->context, x, y, scale, argb, text);
}

static void draw_header(lm_app *app, const lm_canvas *canvas, const lm_page *page)
{
	draw_text(canvas, MARGIN_X, 32, TEXT_SCALE, ACCENT, "Lumen");
	char clock[16] = "";
	const time_t now = time(NULL);
	struct tm local;
	if (now != (time_t)-1 && localtime_r(&now, &local))
		strftime(clock, sizeof clock, "%H:%M", &local);
	draw_text(canvas, LM_SCREEN_W - MARGIN_X - (int32_t)(columns_of(clock) * LM_CELL_W * TEXT_SCALE), 32, TEXT_SCALE,
		DIM, clock);

	/* The trail of pages above this one, then its title. */
	char trail[LM_LABEL_BYTES] = "";
	for (size_t i = 1; i + 1 < app->depth; i++) {
		const size_t used = strlen(trail);
		snprintf(trail + used, sizeof trail - used, "%s \xE2\x80\xBA ", app->stack[i]->title);
	}
	char title[LM_LABEL_BYTES];
	fit(title, sizeof title, page->title, 40);
	if (trail[0]) {
		draw_text(canvas, MARGIN_X, TITLE_Y - 24, 1, DIM, trail);
	}
	draw_text(canvas, MARGIN_X, TITLE_Y, 3, TEXT, app->depth == 1 ? "Home" : title);
	canvas->fill(canvas->context, MARGIN_X, RULE_Y, LM_SCREEN_W - 2 * MARGIN_X, 2, RULE);
}

static void draw_list(const lm_canvas *canvas, const lm_page *page)
{
	const int32_t width = LM_SCREEN_W - 2 * MARGIN_X;
	const int32_t text_y_offset = (ROW_H - LM_CELL_H * TEXT_SCALE) / 2;
	if (page->count == 0) {
		draw_text(canvas, MARGIN_X + 32, LIST_Y + text_y_offset, TEXT_SCALE, DIM, page->empty);
		return;
	}
	const size_t total_columns = (size_t)(width - 64) / (LM_CELL_W * TEXT_SCALE);
	for (size_t row = 0; row < LM_ROWS && page->top + row < page->count; row++) {
		const size_t index = page->top + row;
		const lm_item *item = &page->items[index];
		const int32_t y = LIST_Y + (int32_t)row * ROW_H;
		const int selected = index == page->selected;
		if (selected) {
			canvas->fill(canvas->context, MARGIN_X, y, width, ROW_H, SELECTED);
			draw_text(canvas, MARGIN_X + 8, y + text_y_offset, TEXT_SCALE, ACCENT, "\xE2\x80\xBA");
		}
		/* The detail on the right gets what it needs, up to half the row; the label the rest. */
		char detail[LM_LABEL_BYTES];
		fit(detail, sizeof detail, item->detail, total_columns / 2);
		const size_t detail_columns = columns_of(detail);
		char label[LM_LABEL_BYTES];
		fit(label, sizeof label, item->label, total_columns - detail_columns - (detail_columns ? 2 : 0));
		draw_text(canvas, MARGIN_X + 32, y + text_y_offset, TEXT_SCALE, selected ? TEXT : 0xFFC8D0DE, label);
		if (detail_columns)
			draw_text(canvas,
				MARGIN_X + width - 16 - (int32_t)(detail_columns * LM_CELL_W * TEXT_SCALE),
				y + text_y_offset, TEXT_SCALE, DIM, detail);
	}
	if (page->top > 0)
		draw_text(canvas, LM_SCREEN_W - MARGIN_X + 8, LIST_Y, 1, DIM, "\xE2\x96\xB2");
	if (page->top + LM_ROWS < page->count)
		draw_text(canvas, LM_SCREEN_W - MARGIN_X + 8, LIST_Y + LM_ROWS * ROW_H - LM_CELL_H, 1, DIM, "\xE2\x96\xBC");
}

static int32_t draw_hint(const lm_canvas *canvas, int32_t x, uint32_t colour, const char *button, const char *what)
{
	draw_text(canvas, x, FOOTER_Y, TEXT_SCALE, colour, button);
	x += (int32_t)(columns_of(button) + 1) * LM_CELL_W * TEXT_SCALE;
	draw_text(canvas, x, FOOTER_Y, TEXT_SCALE, DIM, what);
	return x + (int32_t)(columns_of(what) + 3) * LM_CELL_W * TEXT_SCALE;
}

static void draw_footer(lm_app *app, const lm_canvas *canvas, const lm_page *page)
{
	int32_t x = MARGIN_X;
	if (page->count && page->items[page->selected].action != LM_ACT_NONE)
		x = draw_hint(canvas, x, BUTTON_A, "A", "Select");
	if (app->depth > 1)
		x = draw_hint(canvas, x, BUTTON_B, "B", "Back");
	if (!page->lua && strcmp(page->title, "Games") == 0)
		draw_hint(canvas, x, BUTTON_Y, "Y", "Scan again");
}

static void draw_toasts(lm_app *app, const lm_canvas *canvas)
{
	int32_t y = FOOTER_Y - 56;
	for (size_t i = 0; i < LM_MAX_TOASTS; i++) {
		const lm_toast *toast = &app->toasts[i];
		if (toast->until_ms <= app->now_ms)
			continue;
		char text[LM_LABEL_BYTES];
		fit(text, sizeof text, toast->text, 54);
		const int32_t w = (int32_t)columns_of(text) * LM_CELL_W * TEXT_SCALE + 32;
		const int32_t x = LM_SCREEN_W - MARGIN_X - w;
		canvas->fill(canvas->context, x, y, w, 48, TOAST_BG);
		canvas->fill(canvas->context, x, y, 4, 48, ACCENT);
		draw_text(canvas, x + 16, y + 4, TEXT_SCALE, TEXT, text);
		y -= 56;
	}
}

void lm_app_draw(lm_app *app, const lm_canvas *canvas)
{
	lm_page *page = lm_app_top(app);
	if (page == NULL)
		return;
	clamp_selection(page);
	draw_header(app, canvas, page);
	draw_list(canvas, page);
	draw_footer(app, canvas, page);
	draw_toasts(app, canvas);
}
