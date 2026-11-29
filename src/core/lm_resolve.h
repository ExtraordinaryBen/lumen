#ifndef LM_RESOLVE_H
#define LM_RESOLVE_H

#include <stddef.h>

/* Name lookups for plugins (lumen.resolve), each on a thread of its own, as getaddrinfo blocks: on the console XAM's
 * DNS can hold one for 30 s. A lookup given up on runs to its end on its thread and is freed there, so a stuck one
 * holds up nothing but itself. */

typedef struct lm_resolver lm_resolver;

enum {
	/* Lookups running at once, those given up on included. */
	LM_RESOLVE_MAX_RUNNING = 4,
	LM_RESOLVE_ADDRESS_BYTES = 48,
};

lm_resolver *lm_resolver_open(void);
/* Gives up on every lookup still running. */
void lm_resolver_close(lm_resolver *resolver);
/* Starts looking name up: the lookup's id, above 0, or -1 with why in error. */
int lm_resolve_start(lm_resolver *resolver, const char *name, char *error, size_t error_bytes);
/* 1 when the lookup is done: its IPv4 address in address, or address empty and why in error. 0 while it runs; -1 for
 * an id it doesn't know. */
int lm_resolve_poll(lm_resolver *resolver, int id, char *address, size_t address_bytes, char *error, size_t error_bytes);
/* Gives up on the lookup, or frees it once done. */
void lm_resolve_forget(lm_resolver *resolver, int id);

#endif
