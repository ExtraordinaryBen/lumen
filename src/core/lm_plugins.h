#ifndef LM_PLUGINS_H
#define LM_PLUGINS_H

/* The plugins as Lumen shows and runs them: their start in Lua (lm_lua.c), the Plugins page (Settings > Plugins)
 * with each plugin's details, and reloading them all without starting Lumen again, for working on one
 * (docs/PLUGINS.md, "Working on a plugin"). */

struct lm_app;
struct lm_page;
struct lm_item;

/* Lua started, and every plugin loaded, its menu entries read; false when Lua didn't start (notified). */
int lm_plugins_start(struct lm_app *app);
/* Every plugin's page closed and Lua started again, the plugins loaded afresh from their files, and a notification of
 * how it went. */
void lm_plugins_reload(struct lm_app *app);
/* The Plugins page. */
void lm_plugins_open(struct lm_app *app);
/* An item of the Plugins pages chosen: 1 when it was one of theirs. */
int lm_plugins_activate(struct lm_app *app, struct lm_page *page, const struct lm_item *item);

#endif
