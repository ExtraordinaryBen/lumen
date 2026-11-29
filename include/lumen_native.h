#ifndef LUMEN_NATIVE_H
#define LUMEN_NATIVE_H

/* Lumen's native plugins: C for what Lua can't do fast. A native plugin is a shared library on a PC and, on the
 * console, a system DLL (an xsdk plugin). It provides one function, lumen_native_get, returning its table: its
 * functions, each callable from Lua through lumen.native (docs/PLUGINS.md, "Native plugins").
 *
 * Nothing here uses floating point, as an xsdk plugin may not: Lua's numbers reach a native function as 64-bit
 * integers, and a number with a fraction as LUMEN_OTHER. An xsdk plugin has no malloc either, so the host lends it
 * Lumen's (alloc and free). Native functions run on Lumen's thread, between frames, outside Lua's instruction budget:
 * one that doesn't return holds the dashboard up. */

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The version of this header's tables. A plugin built for another isn't loaded; tables only grow within a version,
 * each table's size telling how much of it the other side has. */
#ifndef LUMEN_NATIVE_VERSION
#define LUMEN_NATIVE_VERSION 1
#endif

/* What a native function returns: LUMEN_OK, or LUMEN_ERROR after host->error. */
#define LUMEN_OK 0
#define LUMEN_ERROR 1

/* An argument's type. */
enum {
	LUMEN_NIL = 0,
	LUMEN_BOOLEAN = 1,
	LUMEN_INTEGER = 2,
	LUMEN_STRING = 3,
	/* A table, a function, a number with a fraction: what a native function can't take. */
	LUMEN_OTHER = 4,
};

/* One call into a native function, which the host's functions read its arguments from and push its results to. */
typedef struct lumen_call lumen_call;

typedef struct lumen_host {
	uint32_t version;
	uint32_t size;
	/* A line in Lumen's log, marked with the plugin's name. */
	void (*log)(const char *text);
	/* Lumen's memory, for a plugin without malloc of its own. alloc returns NULL when there's none. */
	void *(*alloc)(uint32_t bytes);
	void (*free)(void *memory);
	/* The call's arguments, from 0. Past the last, each is LUMEN_NIL. */
	uint32_t (*arg_count)(lumen_call *call);
	uint32_t (*arg_type)(lumen_call *call, uint32_t index);
	int (*arg_boolean)(lumen_call *call, uint32_t index);
	int64_t (*arg_integer)(lumen_call *call, uint32_t index);
	/* The string's bytes, not nul-terminated, and their count; NULL for an argument that isn't a string. They last
	 * until the function returns. */
	const char *(*arg_string)(lumen_call *call, uint32_t index, uint32_t *length);
	/* The call's results, in order. */
	void (*push_nil)(lumen_call *call);
	void (*push_boolean)(lumen_call *call, int value);
	void (*push_integer)(lumen_call *call, int64_t value);
	void (*push_string)(lumen_call *call, const char *bytes, uint32_t length);
	/* Ends the call with an error Lua sees: return host->error(call, "why"). */
	int (*error)(lumen_call *call, const char *text);
} lumen_host;

typedef int (*lumen_native_function_fn)(const lumen_host *host, lumen_call *call);

typedef struct lumen_native_function {
	const char *name;
	lumen_native_function_fn function;
} lumen_native_function;

typedef struct lumen_native_plugin {
	/* LUMEN_NATIVE_VERSION, and sizeof(lumen_native_plugin), as the plugin was built. */
	uint32_t version;
	uint32_t size;
	const char *name;
	/* The plugin's own version, as text. */
	const char *plugin_version;
	/* Run once, as it's loaded: LUMEN_OK, or LUMEN_ERROR (logged) and it isn't used. NULL for nothing to do. */
	int (*load)(const lumen_host *host);
	/* Run once, as Lumen ends or before it's unloaded. NULL for nothing to do. */
	void (*unload)(void);
	const lumen_native_function *functions;
	uint32_t function_count;
} lumen_native_plugin;

/* What a plugin provides: its table, which lasts as long as it's loaded. On the console it's the plugin's export 1. */
const lumen_native_plugin *lumen_native_get(void);

#ifdef __cplusplus
}
#endif

#endif
