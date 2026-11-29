#include "lm_resolve.h"

#include <arpa/inet.h>
#include <netdb.h>
#include <netinet/in.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>

enum { CLOSE_WAIT_MS = 250 };

/* A lookup, shared by its thread and the resolver: whichever lets go of it last frees it. */
typedef struct lookup {
	int id;
	/* The thread's and the resolver's holds on it, under lock. */
	int holds;
	int done;
	char name[256];
	char address[LM_RESOLVE_ADDRESS_BYTES];
	char error[128];
	struct lookup *next;
} lookup;

struct lm_resolver {
	lookup *lookups;
	int next_id;
};

/* One lock for every lookup's state and the count of threads, as they're touched only briefly. */
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static int running;

/* Lets go of a hold on l, freeing it when it was the last; under lock. */
static void release(lookup *l)
{
	if (--l->holds == 0)
		free(l);
}

static void *look_up(void *arg)
{
	lookup *l = arg;
	struct addrinfo hints;
	memset(&hints, 0, sizeof hints);
	hints.ai_family = AF_INET;
	hints.ai_socktype = SOCK_STREAM;
	struct addrinfo *found = NULL;
	char address[LM_RESOLVE_ADDRESS_BYTES] = "";
	char error[128] = "";
	const int result = getaddrinfo(l->name, NULL, &hints, &found);
	if (result != 0) {
		snprintf(error, sizeof error, "%s", gai_strerror(result));
	} else if (found == NULL || found->ai_family != AF_INET ||
		inet_ntop(AF_INET, &((const struct sockaddr_in *)(const void *)found->ai_addr)->sin_addr, address,
			sizeof address) == NULL) {
		snprintf(error, sizeof error, "no IPv4 address");
		address[0] = '\0';
	}
	if (found)
		freeaddrinfo(found);
	pthread_mutex_lock(&lock);
	memcpy(l->address, address, sizeof address);
	memcpy(l->error, error, sizeof error);
	l->done = 1;
	running--;
	release(l);
	pthread_mutex_unlock(&lock);
	return NULL;
}

lm_resolver *lm_resolver_open(void)
{
	lm_resolver *resolver = calloc(1, sizeof *resolver);
	if (resolver)
		resolver->next_id = 1;
	return resolver;
}

void lm_resolver_close(lm_resolver *resolver)
{
	if (resolver == NULL)
		return;
	while (resolver->lookups)
		lm_resolve_forget(resolver, resolver->lookups->id);
	free(resolver);
	/* A little while for lookups still running to end and free themselves, so none is left at exit; one stuck longer
	 * is left to end on its own, as waiting for it would hold up launching a game. */
	for (int waited = 0; waited < CLOSE_WAIT_MS; waited += 5) {
		pthread_mutex_lock(&lock);
		const int left = running;
		pthread_mutex_unlock(&lock);
		if (left == 0)
			break;
		const struct timespec pause = { 0, 5 * 1000 * 1000 };
		nanosleep(&pause, NULL);
	}
}

int lm_resolve_start(lm_resolver *resolver, const char *name, char *error, size_t error_bytes)
{
	if (strlen(name) >= sizeof ((lookup *)0)->name) {
		snprintf(error, error_bytes, "the name is too long");
		return -1;
	}
	lookup *l = calloc(1, sizeof *l);
	if (l == NULL) {
		snprintf(error, error_bytes, "out of memory");
		return -1;
	}
	snprintf(l->name, sizeof l->name, "%s", name);
	l->holds = 2;
	pthread_mutex_lock(&lock);
	if (running >= LM_RESOLVE_MAX_RUNNING) {
		pthread_mutex_unlock(&lock);
		free(l);
		snprintf(error, error_bytes, "too many lookups at once (%d)", LM_RESOLVE_MAX_RUNNING);
		return -1;
	}
	running++;
	pthread_mutex_unlock(&lock);
	pthread_attr_t attributes;
	pthread_attr_init(&attributes);
	pthread_attr_setdetachstate(&attributes, PTHREAD_CREATE_DETACHED);
	pthread_t thread;
	const int created = pthread_create(&thread, &attributes, look_up, l);
	pthread_attr_destroy(&attributes);
	if (created != 0) {
		pthread_mutex_lock(&lock);
		running--;
		pthread_mutex_unlock(&lock);
		free(l);
		snprintf(error, error_bytes, "can't start a thread for it");
		return -1;
	}
	l->id = resolver->next_id++;
	if (resolver->next_id <= 0)
		resolver->next_id = 1;
	l->next = resolver->lookups;
	resolver->lookups = l;
	return l->id;
}

int lm_resolve_poll(lm_resolver *resolver, int id, char *address, size_t address_bytes, char *error, size_t error_bytes)
{
	for (lookup *l = resolver->lookups; l; l = l->next) {
		if (l->id != id)
			continue;
		pthread_mutex_lock(&lock);
		const int done = l->done;
		if (done) {
			snprintf(address, address_bytes, "%s", l->address);
			snprintf(error, error_bytes, "%s", l->error);
		}
		pthread_mutex_unlock(&lock);
		return done;
	}
	return -1;
}

void lm_resolve_forget(lm_resolver *resolver, int id)
{
	for (lookup **link = &resolver->lookups; *link; link = &(*link)->next) {
		lookup *l = *link;
		if (l->id != id)
			continue;
		*link = l->next;
		pthread_mutex_lock(&lock);
		release(l);
		pthread_mutex_unlock(&lock);
		return;
	}
}
