#ifndef LM_NATIVE_H
#define LM_NATIVE_H

#include <stddef.h>

/* Native plugins on the Lua side: lumen.native loads one (include/lumen_native.h), checks its table, runs its load,
 * and gives Lua a table of its functions. Each file is loaded once, and every one is unloaded with the Lua state. */

struct lua_State;
typedef struct lm_natives lm_natives;

lm_natives *lm_natives_open(void);
/* Runs each plugin's unload, then unloads them. */
void lm_natives_close(lm_natives *natives);
/* native_load(path), for lm_lua.c's primitives: the plugin's table for Lua, or nil and why. */
int lm_natives_load(struct lua_State *L, lm_natives *natives);

#endif
