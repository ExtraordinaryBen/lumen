/* A native plugin for tests/run_host.sh, using every part of include/lumen_native.h: integers, strings through the
 * host's memory, types, errors, state kept from load, and the log. Built as a shared library on a PC; on the console
 * the same source would be an xsdk plugin, so it uses no floating point and no malloc of its own. */
#include <stddef.h>

#include "lumen_native.h"

static const lumen_host *host;
static int64_t counted;

static int add(const lumen_host *h, lumen_call *call)
{
	if (h->arg_type(call, 0) != LUMEN_INTEGER || h->arg_type(call, 1) != LUMEN_INTEGER)
		return h->error(call, "add needs two whole numbers");
	h->push_integer(call, h->arg_integer(call, 0) + h->arg_integer(call, 1));
	return LUMEN_OK;
}

/* The string backwards, built in the host's memory. */
static int reverse(const lumen_host *h, lumen_call *call)
{
	uint32_t length = 0;
	const char *text = h->arg_string(call, 0, &length);
	if (text == NULL)
		return h->error(call, "reverse needs a string");
	char *out = h->alloc(length);
	if (out == NULL)
		return h->error(call, "out of memory");
	for (uint32_t i = 0; i < length; i++)
		out[i] = text[length - 1 - i];
	h->push_string(call, out, length);
	h->free(out);
	return LUMEN_OK;
}

/* Each argument's type, as a string of letters, and how many there were. */
static int types(const lumen_host *h, lumen_call *call)
{
	static const char letters[] = "nbiso";
	char out[32];
	uint32_t n = h->arg_count(call);
	if (n > sizeof out)
		n = sizeof out;
	for (uint32_t i = 0; i < n; i++)
		out[i] = letters[h->arg_type(call, i)];
	h->push_string(call, out, n);
	h->push_integer(call, (int64_t)h->arg_count(call));
	h->push_boolean(call, h->arg_boolean(call, 0));
	h->push_nil(call);
	return LUMEN_OK;
}

static int count(const lumen_host *h, lumen_call *call)
{
	h->push_integer(call, ++counted);
	return LUMEN_OK;
}

static int fail(const lumen_host *h, lumen_call *call)
{
	h->push_integer(call, 1);
	return h->error(call, "failed on purpose");
}

static int load(const lumen_host *h)
{
	host = h;
	counted = 100;
	h->log("loaded");
	return LUMEN_OK;
}

static void unload(void)
{
	host->log("unloaded");
}

static const lumen_native_function functions[] = {
	{ "add", add },
	{ "reverse", reverse },
	{ "types", types },
	{ "count", count },
	{ "fail", fail },
};

static const lumen_native_plugin plugin = {
	LUMEN_NATIVE_VERSION,
	sizeof(lumen_native_plugin),
	"example",
	"1.0",
	load,
	unload,
	functions,
	sizeof functions / sizeof functions[0],
};

const lumen_native_plugin *lumen_native_get(void)
{
	return &plugin;
}
