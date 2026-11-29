#include "lm_native.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "lauxlib.h"
#include "lua.h"
#include "lumen_native.h"

#include "lm_platform.h"

enum {
	/* The most functions a plugin may have, a check on a table that isn't what it says. */
	MAX_FUNCTIONS = 256,
};

typedef struct module {
	char path[1024];
	void *handle;
	const lumen_native_plugin *table;
	struct module *next;
} module;

struct lm_natives {
	module *modules;
};

struct lumen_call {
	lua_State *L;
	/* The arguments' place on Lua's stack, and how many there are. */
	int base;
	int count;
	int failed;
	char error[256];
};

/* The plugin whose code is running, for its log lines. Native code runs on Lumen's one thread. */
static const module *current;

static void host_log(const char *text)
{
	lm_log("native %s: %s", current ? current->table->name : "?", text ? text : "");
}

static void *host_alloc(uint32_t bytes)
{
	return malloc(bytes ? bytes : 1);
}

static void host_free(void *memory)
{
	free(memory);
}

static uint32_t host_arg_count(lumen_call *call)
{
	return (uint32_t)call->count;
}

static uint32_t host_arg_type(lumen_call *call, uint32_t index)
{
	if (index >= (uint32_t)call->count)
		return LUMEN_NIL;
	const int at = call->base + (int)index;
	switch (lua_type(call->L, at)) {
	case LUA_TNIL:
		return LUMEN_NIL;
	case LUA_TBOOLEAN:
		return LUMEN_BOOLEAN;
	case LUA_TNUMBER: {
		int whole = 0;
		lua_tointegerx(call->L, at, &whole);
		return whole ? LUMEN_INTEGER : LUMEN_OTHER;
	}
	case LUA_TSTRING:
		return LUMEN_STRING;
	default:
		return LUMEN_OTHER;
	}
}

static int host_arg_boolean(lumen_call *call, uint32_t index)
{
	return index < (uint32_t)call->count && lua_toboolean(call->L, call->base + (int)index);
}

static int64_t host_arg_integer(lumen_call *call, uint32_t index)
{
	if (index >= (uint32_t)call->count || lua_type(call->L, call->base + (int)index) != LUA_TNUMBER)
		return 0;
	return (int64_t)lua_tointegerx(call->L, call->base + (int)index, NULL);
}

static const char *host_arg_string(lumen_call *call, uint32_t index, uint32_t *length)
{
	size_t bytes = 0;
	const char *text = NULL;
	if (index < (uint32_t)call->count && lua_type(call->L, call->base + (int)index) == LUA_TSTRING)
		text = lua_tolstring(call->L, call->base + (int)index, &bytes);
	if (length)
		*length = text ? (uint32_t)bytes : 0;
	return text;
}

static void host_push_nil(lumen_call *call)
{
	luaL_checkstack(call->L, 1, "native results");
	lua_pushnil(call->L);
}

static void host_push_boolean(lumen_call *call, int value)
{
	luaL_checkstack(call->L, 1, "native results");
	lua_pushboolean(call->L, value);
}

static void host_push_integer(lumen_call *call, int64_t value)
{
	luaL_checkstack(call->L, 1, "native results");
	lua_pushinteger(call->L, (lua_Integer)value);
}

static void host_push_string(lumen_call *call, const char *bytes, uint32_t length)
{
	luaL_checkstack(call->L, 1, "native results");
	lua_pushlstring(call->L, bytes ? bytes : "", bytes ? length : 0);
}

static int host_error(lumen_call *call, const char *text)
{
	call->failed = 1;
	snprintf(call->error, sizeof call->error, "%s", text ? text : "failed");
	return LUMEN_ERROR;
}

static const lumen_host HOST = {
	LUMEN_NATIVE_VERSION,
	sizeof(lumen_host),
	host_log,
	host_alloc,
	host_free,
	host_arg_count,
	host_arg_type,
	host_arg_boolean,
	host_arg_integer,
	host_arg_string,
	host_push_nil,
	host_push_boolean,
	host_push_integer,
	host_push_string,
	host_error,
};

/* A native function, from Lua: upvalue 1 its module, upvalue 2 its index. */
static int call_native(lua_State *L)
{
	const module *m = lua_touserdata(L, lua_upvalueindex(1));
	const lua_Integer index = lua_tointeger(L, lua_upvalueindex(2));
	const lumen_native_function *fn = &m->table->functions[index];
	lumen_call call = { L, 1, lua_gettop(L), 0, "" };
	const int top = lua_gettop(L);
	const module *previous = current;
	current = m;
	const int result = fn->function(&HOST, &call);
	current = previous;
	if (call.failed || result != LUMEN_OK) {
		lua_settop(L, top);
		return luaL_error(L, "%s.%s: %s", m->table->name, fn->name, call.error[0] ? call.error : "failed");
	}
	return lua_gettop(L) - top;
}

/* Why a plugin's table can't be used, or NULL when it can. */
static const char *table_problem(const lumen_native_plugin *t)
{
	if (t == NULL)
		return "lumen_native_get gave no table";
	if (t->version != LUMEN_NATIVE_VERSION)
		return "it was built for another version of lumen_native.h";
	if (t->size < sizeof(lumen_native_plugin))
		return "its table is smaller than this version's";
	if (t->name == NULL || t->name[0] == '\0')
		return "its table has no name";
	if (t->function_count > MAX_FUNCTIONS || (t->function_count && t->functions == NULL))
		return "its table's functions aren't right";
	for (uint32_t i = 0; i < t->function_count; i++)
		if (t->functions[i].name == NULL || t->functions[i].function == NULL)
			return "one of its functions has no name or no code";
	return NULL;
}

static void push_table(lua_State *L, module *m)
{
	const lumen_native_plugin *t = m->table;
	lua_createtable(L, 0, (int)t->function_count + 2);
	lua_pushstring(L, t->name);
	lua_setfield(L, -2, "name");
	lua_pushstring(L, t->plugin_version ? t->plugin_version : "");
	lua_setfield(L, -2, "version");
	for (uint32_t i = 0; i < t->function_count; i++) {
		lua_pushlightuserdata(L, m);
		lua_pushinteger(L, (lua_Integer)i);
		lua_pushcclosure(L, call_native, 2);
		lua_setfield(L, -2, t->functions[i].name);
	}
}

lm_natives *lm_natives_open(void)
{
	return calloc(1, sizeof(lm_natives));
}

void lm_natives_close(lm_natives *natives)
{
	if (natives == NULL)
		return;
	while (natives->modules) {
		module *m = natives->modules;
		natives->modules = m->next;
		current = m;
		if (m->table->unload)
			m->table->unload();
		current = NULL;
		lm_native_close(m->handle);
		free(m);
	}
	free(natives);
}

int lm_natives_load(lua_State *L, lm_natives *natives)
{
	const char *path = luaL_checkstring(L, 1);
	for (module *m = natives->modules; m; m = m->next) {
		if (strcmp(m->path, path) == 0) {
			push_table(L, m);
			return 1;
		}
	}
	char error[256];
	void *handle = lm_native_open(path, error, sizeof error);
	if (handle == NULL) {
		lua_pushnil(L);
		lua_pushfstring(L, "can't load %s: %s", path, error);
		return 2;
	}
	const lumen_native_plugin *(*get)(void) = (const lumen_native_plugin *(*)(void))lm_native_entry(handle, error, sizeof error);
	const lumen_native_plugin *table = get ? get() : NULL;
	const char *problem = get ? table_problem(table) : error;
	module *m = problem ? NULL : calloc(1, sizeof *m);
	if (m == NULL) {
		lm_native_close(handle);
		lua_pushnil(L);
		lua_pushfstring(L, "%s: %s", path, problem ? problem : "out of memory");
		return 2;
	}
	snprintf(m->path, sizeof m->path, "%s", path);
	m->handle = handle;
	m->table = table;
	current = m;
	const int loaded = table->load ? table->load(&HOST) : LUMEN_OK;
	current = NULL;
	if (loaded != LUMEN_OK) {
		lm_native_close(handle);
		free(m);
		lua_pushnil(L);
		lua_pushfstring(L, "%s: its load failed", path);
		return 2;
	}
	m->next = natives->modules;
	natives->modules = m;
	lm_log("native %s %s: loaded from %s, %u functions", table->name, table->plugin_version ? table->plugin_version : "",
		path, (unsigned)table->function_count);
	push_table(L, m);
	return 1;
}
