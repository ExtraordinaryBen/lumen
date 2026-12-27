#ifndef LM_LUA_H
#define LM_LUA_H

#include <stddef.h>

struct lm_app;
struct lm_game;
struct lm_page;

/* The Lua side of Lumen: one state for every plugin, Lua 5.4's libraries but os.exit and os.execute, LuaSocket
 * (require "socket"), and the lumen API, whose Lua half is src/core/prelude.lua. Every call into Lua runs under an
 * instruction budget, so a plugin stuck in a loop fails with an error instead of hanging the dashboard. */

struct lm_lua *lm_lua_open(struct lm_app *app);
void lm_lua_close(struct lm_lua *lua);
/* Loads each plugins\<name>\main.lua under the app's base, recording each in app->plugins. */
void lm_lua_load_plugins(struct lm_lua *lua);
/* Runs timers and tasks that are due. */
void lm_lua_tick(struct lm_lua *lua);
/* A Lua page's item chosen: index from 0. */
void lm_lua_select(struct lm_lua *lua, int page_id, size_t index);
/* B on a Lua page: 1 when the plugin handled it and the page stays. */
int lm_lua_back(struct lm_lua *lua, int page_id);
/* The page left the stack. */
void lm_lua_closed(struct lm_lua *lua, int page_id);
/* The plugins' menu entries, for the Settings page, into app->menu. */
void lm_lua_read_menu(struct lm_lua *lua);
void lm_lua_menu_select(struct lm_lua *lua, size_t index);
/* Whether the plugin has settings (lumen.settings), and their page opened. */
int lm_lua_has_settings(struct lm_lua *lua, const char *plugin);
void lm_lua_open_settings(struct lm_lua *lua, const char *plugin);
/* The dialog a plugin opened was answered: its button, from 1, or 0 for B. */
void lm_lua_dialog(struct lm_lua *lua, int id, int answer);
/* The plugins' actions for a game (lumen.game_action), those that apply to it, added to page as LM_ACT_GAME_ACTION
 * items, each's arg what lm_lua_game_action takes. */
void lm_lua_add_game_actions(struct lm_lua *lua, const struct lm_game *game, struct lm_page *page);
/* A game's action chosen, index its item's arg: the plugin's function run with the game. */
void lm_lua_game_action(struct lm_lua *lua, int index, const struct lm_game *game);
/* Something plugins may listen for with lumen.on happened: "library" (the games scanned again) or "disc" (what's
 * in the disc drive changed). */
void lm_lua_event(struct lm_lua *lua, const char *name);
/* Runs a chunk of Lua in the plugins' state, as tests do; 0 when it ran without error. */
int lm_lua_run(struct lm_lua *lua, const char *code, const char *name);

#endif
