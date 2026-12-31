#include "lm_plugins.h"

#include <stdio.h>
#include <string.h>

#include "lm_app.h"
#include "lm_lua.h"
#include "lm_platform.h"
#include "lm_settings.h"

static const char PLUGINS_TITLE[] = "Manage plugins";

int lm_plugins_start(lm_app *app)
{
	app->plugin_count = 0;
	app->menu_count = 0;
	app->lua = lm_lua_open(app);
	if (app->lua == NULL) {
		lm_app_notify(app, "Plugins are off: Lua didn't start");
		return 0;
	}
	lm_lua_load_plugins(app->lua);
	lm_lua_read_menu(app->lua);
	return 1;
}

/* "loaded", "1.2 · loaded", or the error that stopped it. */
static void status_text(const lm_plugin *plugin, char *out, size_t out_bytes)
{
	if (!plugin->ok)
		snprintf(out, out_bytes, "%s", plugin->message);
	else if (plugin->version[0])
		snprintf(out, out_bytes, "%s \xC2\xB7 loaded", plugin->version);
	else
		snprintf(out, out_bytes, "loaded");
}

static void fill_plugins(lm_app *app, lm_page *page)
{
	lm_page_clear(page);
	char text[LM_LABEL_BYTES];
	snprintf(text, sizeof text, "%u plugin%s", (unsigned)app->plugin_count, app->plugin_count == 1 ? "" : "s");
	lm_page_add(page, "Reload plugins", text, LM_ACT_PLUGINS_RELOAD, 0);
	for (size_t i = 0; i < app->plugin_count; i++) {
		status_text(&app->plugins[i], text, sizeof text);
		lm_page_add(page, app->plugins[i].name, text, LM_ACT_PLUGIN, (int)i);
	}
	if (page->selected >= page->count)
		page->selected = 0;
	lm_page_changed(page);
}

void lm_plugins_open(lm_app *app)
{
	lm_page *page = lm_app_push_page(app, PLUGINS_TITLE, 0);
	if (page)
		fill_plugins(app, page);
}

/* A plugin's page: what lumen.about said of it, its settings when it has some, where it is, and how it loaded. */
static void open_plugin(lm_app *app, size_t index)
{
	if (index >= app->plugin_count)
		return;
	const lm_plugin *plugin = &app->plugins[index];
	lm_page *page = lm_app_push_page(app, plugin->name, 0);
	if (page == NULL)
		return;
	if (plugin->description[0])
		lm_page_add(page, plugin->description, "", LM_ACT_NONE, 0);
	if (plugin->ok && app->lua && lm_lua_has_settings(app->lua, plugin->name)) {
		lm_page_add(page, "Settings", "", LM_ACT_PLUGIN_SETTINGS, (int)index);
		page->selected = page->count - 1;
	}
	lm_page_add(page, "Status", plugin->ok ? "loaded" : "not loaded", LM_ACT_NONE, 0);
	if (!plugin->ok)
		lm_page_add(page, plugin->message, "", LM_ACT_NONE, 0);
	if (plugin->version[0])
		lm_page_add(page, "Version", plugin->version, LM_ACT_NONE, 0);
	if (plugin->author[0])
		lm_page_add(page, "By", plugin->author, LM_ACT_NONE, 0);
	lm_page_add(page, "Folder", plugin->dir, LM_ACT_NONE, 0);
}

void lm_plugins_reload(lm_app *app)
{
	/* Plugins' pages first, from the top, while the state their callbacks are in is still open. */
	for (size_t i = app->depth; i-- > 1;)
		if (app->stack[i]->lua)
			lm_app_close_page(app, app->stack[i]->id);
	lm_lua_close(app->lua);
	app->lua = NULL;
	lm_log("plugins: reloading");
	if (lm_plugins_start(app)) {
		size_t failed = 0;
		for (size_t i = 0; i < app->plugin_count; i++)
			failed += !app->plugins[i].ok;
		char text[LM_LABEL_BYTES];
		if (failed)
			snprintf(text, sizeof text, "Plugins reloaded: %u of %u failed (Menu > Plugins > Manage plugins says why)", (unsigned)failed,
				(unsigned)app->plugin_count);
		else
			snprintf(text, sizeof text, "Plugins reloaded: %u", (unsigned)app->plugin_count);
		lm_app_notify(app, text);
	}
	lm_settings_refresh(app);
	/* The pages of Lumen's own that list plugins, and a plugin's page, which may be of one that's gone. */
	for (size_t i = app->depth; i-- > 1;) {
		lm_page *page = app->stack[i];
		if (page->lua)
			continue;
		if (strcmp(page->title, PLUGINS_TITLE) == 0)
			fill_plugins(app, page);
	}
}

int lm_plugins_activate(lm_app *app, lm_page *page, const lm_item *item)
{
	(void)page;
	switch (item->action) {
	case LM_ACT_PLUGINS:
		lm_plugins_open(app);
		return 1;
	case LM_ACT_PLUGIN:
		open_plugin(app, (size_t)item->arg);
		return 1;
	case LM_ACT_PLUGINS_RELOAD:
		lm_plugins_reload(app);
		return 1;
	case LM_ACT_PLUGIN_SETTINGS:
		if (app->lua && item->arg >= 0 && (size_t)item->arg < app->plugin_count)
			lm_lua_open_settings(app->lua, app->plugins[item->arg].name);
		return 1;
	default:
		return 0;
	}
}
