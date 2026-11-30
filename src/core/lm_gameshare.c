#include "lm_gameshare.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#include "../gameshare/ags_isvr.h"
#include "../gameshare/ags_node.h"
#include "lm_platform.h"

enum {
	/* The node waits this long at most for its sockets each step, so a stop is seen within it. */
	STEP_MS = 100,
	/* Between tries at opening the node's ports, and at finding the console's address. */
	RETRY_MS = 10000,
	ADDRESS_EVERY_MS = 500,
};

struct lm_gameshare {
	ags_node_config config;
	pthread_t thread;
	pthread_mutex_t lock;
	pthread_cond_t wake;
	/* Under lock. */
	int stop;
	int running;
	int busy;
	char state[64];
};

/* ags_plat.h's, for the node: its lines in Lumen's log. Notifications are the gameshare plugin's, so the node's are
 * only logged. */
void ags_plat_log(const char *line)
{
	lm_log("gameshare: %s", line);
}

void ags_plat_notify(const char *text)
{
	lm_log("gameshare: %s", text);
}

void lm_gameshare_config_init(lm_gameshare_config *config)
{
	memset(config, 0, sizeof *config);
	config->port = LM_GAMESHARE_PORT;
	config->netdisc = 1;
	config->netdisc_port = AGS_ISVR_PORT;
}

/* "a.b.c.d", or "a.b.c.d:port" when port isn't NULL; 0 when it is one. */
static int parse_address(const char *text, uint32_t *address, uint16_t *port)
{
	unsigned a, b, c, d, p = 0;
	char end;
	const int n = sscanf(text, "%u.%u.%u.%u:%u%c", &a, &b, &c, &d, &p, &end);
	if ((n != 4 && (n != 5 || port == NULL)) || a > 255 || b > 255 || c > 255 || d > 255 || p > 65535)
		return -1;
	if (n == 4 && strspn(text, "0123456789.") != strlen(text))
		return -1;
	*address = (uint32_t)a << 24 | (uint32_t)b << 16 | (uint32_t)c << 8 | d;
	if (port)
		*port = (uint16_t)p;
	return 0;
}

int lm_gameshare_read(lm_gameshare_config *config, const char *key, const char *value)
{
	if (strcmp(key, "gameshare_name") == 0) {
		snprintf(config->name, sizeof config->name, "%s", value);
	} else if (strcmp(key, "gameshare_folder") == 0) {
		snprintf(config->folder, sizeof config->folder, "%s", value);
	} else if (strcmp(key, "gameshare_port") == 0) {
		const long port = strtol(value, NULL, 10);
		if (port > 0 && port < 65534)
			config->port = (uint16_t)port;
		else
			lm_log("config: gameshare_port = %s isn't a port; using %d", value, LM_GAMESHARE_PORT);
	} else if (strcmp(key, "gameshare_broadcast") == 0) {
		if (parse_address(value, &config->broadcast, NULL) != 0)
			lm_log("config: gameshare_broadcast = %s isn't an address", value);
	} else if (strcmp(key, "gameshare_netdisc") == 0) {
		if (strcmp(value, "yes") == 0 || strcmp(value, "no") == 0)
			config->netdisc = strcmp(value, "yes") == 0;
		else
			lm_log("config: gameshare_netdisc = %s isn't yes or no; using yes", value);
	} else if (strcmp(key, "gameshare_netdisc_port") == 0) {
		const long port = strtol(value, NULL, 10);
		if (port > 0 && port < 65536)
			config->netdisc_port = (uint16_t)port;
		else
			lm_log("config: gameshare_netdisc_port = %s isn't a port; using %d", value, AGS_ISVR_PORT);
	} else if (strcmp(key, "gameshare_peer") == 0) {
		if (config->peer_count == LM_GAMESHARE_MAX_PEERS)
			lm_log("config: too many gameshare_peer lines, %s left out", value);
		else if (parse_address(value, &config->peers[config->peer_count], &config->peer_ports[config->peer_count]) != 0)
			lm_log("config: gameshare_peer = %s isn't an address, or an address and a port", value);
		else
			config->peer_count++;
	} else {
		return 0;
	}
	return 1;
}

static void set_state(lm_gameshare *share, int running, const char *state)
{
	pthread_mutex_lock(&share->lock);
	share->running = running;
	snprintf(share->state, sizeof share->state, "%s", state);
	pthread_mutex_unlock(&share->lock);
}

/* Waits ms, or less when told to stop; 1 when told to stop. */
static int wait_or_stop(lm_gameshare *share, unsigned ms)
{
	struct timespec until;
	clock_gettime(CLOCK_REALTIME, &until);
	until.tv_sec += (time_t)(ms / 1000);
	until.tv_nsec += (long)(ms % 1000) * 1000000L;
	if (until.tv_nsec >= 1000000000L) {
		until.tv_sec++;
		until.tv_nsec -= 1000000000L;
	}
	pthread_mutex_lock(&share->lock);
	while (!share->stop && pthread_cond_timedwait(&share->wake, &share->lock, &until) == 0) {
	}
	const int stop = share->stop;
	pthread_mutex_unlock(&share->lock);
	return stop;
}

static int stopping(lm_gameshare *share)
{
	pthread_mutex_lock(&share->lock);
	const int stop = share->stop;
	pthread_mutex_unlock(&share->lock);
	return stop;
}

static void *run(void *arg)
{
	lm_gameshare *share = arg;
	/* The console's network comes up after Lumen starts; a PC's is up, or loopback will do. */
	char address[64] = "";
	while (lm_address(address, sizeof address) != 0) {
		if (strcmp(lm_platform_name, "xbox360") != 0) {
			address[0] = '\0';
			break;
		}
		set_state(share, 0, "waiting for the network");
		if (wait_or_stop(share, ADDRESS_EVERY_MS))
			return NULL;
	}
	pthread_mutex_lock(&share->lock);
	if (share->config.name[0] == '\0') {
		const char *last = strrchr(address, '.');
		if (last)
			snprintf(share->config.name, sizeof share->config.name, "Xbox 360 (%s)", last + 1);
		else
			snprintf(share->config.name, sizeof share->config.name, "Xbox 360");
	}
	pthread_mutex_unlock(&share->lock);
	lm_log("gameshare: sharing %s as %s", share->config.share, share->config.name);
	while (!stopping(share)) {
		ags_node *node = ags_node_create(&share->config);
		if (node == NULL) {
			set_state(share, 0, "its ports wouldn't open; trying again");
			if (wait_or_stop(share, RETRY_MS))
				break;
			continue;
		}
		set_state(share, 1, "running");
		while (!stopping(share)) {
			ags_node_step(node, STEP_MS);
			const int busy = ags_node_busy(node);
			pthread_mutex_lock(&share->lock);
			share->busy = busy;
			pthread_mutex_unlock(&share->lock);
		}
		ags_node_destroy(node);
	}
	set_state(share, 0, "stopped");
	return NULL;
}

lm_gameshare *lm_gameshare_start(const lm_gameshare_config *config, const char *default_folder)
{
	lm_gameshare *share = calloc(1, sizeof *share);
	if (share == NULL)
		return NULL;
	ags_node_config *node = &share->config;
	ags_node_config_defaults(node);
	snprintf(node->name, sizeof node->name, "%s", config->name);
	snprintf(node->share, sizeof node->share, "%s", config->folder[0] ? config->folder : default_folder);
	node->udp_port = config->port;
	node->tcp_port = (uint16_t)(config->port + 1);
	node->http_port = (uint16_t)(config->port + 2);
	if (config->broadcast)
		node->broadcast = config->broadcast;
	node->isvr_port = config->netdisc ? config->netdisc_port : 0;
	for (size_t i = 0; i < config->peer_count && i < AGS_NODE_MAX_SEEDS; i++) {
		node->seeds[i].ipv4 = config->peers[i];
		node->seeds[i].port = config->peer_ports[i] ? config->peer_ports[i] : config->port;
		node->seed_count++;
	}
	/* The folder made if it isn't there; its parent has to be. */
	mkdir(node->share, 0755);
	snprintf(share->state, sizeof share->state, "starting");
	pthread_mutex_init(&share->lock, NULL);
	pthread_cond_init(&share->wake, NULL);
	if (pthread_create(&share->thread, NULL, run, share) != 0) {
		lm_log("gameshare: its thread didn't start");
		pthread_cond_destroy(&share->wake);
		pthread_mutex_destroy(&share->lock);
		free(share);
		return NULL;
	}
	return share;
}

void lm_gameshare_stop(lm_gameshare *share)
{
	if (share == NULL)
		return;
	pthread_mutex_lock(&share->lock);
	share->stop = 1;
	pthread_cond_signal(&share->wake);
	pthread_mutex_unlock(&share->lock);
	pthread_join(share->thread, NULL);
	pthread_cond_destroy(&share->wake);
	pthread_mutex_destroy(&share->lock);
	lm_log("gameshare: stopped");
	free(share);
}

int lm_gameshare_busy(lm_gameshare *share)
{
	if (share == NULL)
		return 0;
	pthread_mutex_lock(&share->lock);
	const int busy = share->busy;
	pthread_mutex_unlock(&share->lock);
	return busy;
}

void lm_gameshare_status_get(lm_gameshare *share, lm_gameshare_status *status)
{
	memset(status, 0, sizeof *status);
	pthread_mutex_lock(&share->lock);
	status->running = share->running;
	snprintf(status->state, sizeof status->state, "%s", share->state);
	snprintf(status->name, sizeof status->name, "%s", share->config.name);
	pthread_mutex_unlock(&share->lock);
	snprintf(status->folder, sizeof status->folder, "%s", share->config.share);
	snprintf(status->api, sizeof status->api, "http://127.0.0.1:%u", (unsigned)share->config.http_port);
}
