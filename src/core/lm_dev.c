#include "lm_dev.h"

#include <arpa/inet.h>
#include <ctype.h>
#include <netinet/in.h>
#include <poll.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>

#include "lm_app.h"
#include "lm_platform.h"

enum {
	DEFAULT_PORT = 7372,
	TOKEN_BYTES = 64,
	HEAD_BYTES = 8192,
	/* The longest a request waits on its client, and how often the thread looks to see whether it's to stop. */
	CLIENT_TIMEOUT_S = 15,
	STOP_POLL_MS = 200,
	/* The biggest file it takes. */
	MAX_BODY = 64 * 1024 * 1024,
	CHUNK_BYTES = 64 * 1024,
};

struct lm_dev {
	char base[LM_PATH_BYTES];
	char token[TOKEN_BYTES];
	int listener;
	pthread_t thread;
	pthread_mutex_t lock;
	/* Under lock. */
	int stop;
	int restart;
	/* The plugins to be loaded again, with POST /reload. */
	int reload;
};

static int stopping(lm_dev *dev)
{
	pthread_mutex_lock(&dev->lock);
	const int stop = dev->stop;
	pthread_mutex_unlock(&dev->lock);
	return stop;
}

static void reply(int fd, int status, const char *text)
{
	const char *reason = status == 200 ? "OK" : status == 400 ? "Bad Request" : status == 403 ? "Forbidden" :
		status == 404 ? "Not Found" : status == 413 ? "Payload Too Large" : "Internal Server Error";
	char head[256];
	const int length = snprintf(head, sizeof head,
		"HTTP/1.1 %d %s\r\nContent-Type: text/plain\r\nContent-Length: %zu\r\nConnection: close\r\n\r\n", status, reason,
		strlen(text));
	if (length > 0)
		(void)send(fd, head, (size_t)length, 0);
	(void)send(fd, text, strlen(text), 0);
}

/* A path a request may write: relative, of letters, digits and ". _ - /", without an empty, "." or ".." part. */
static int path_allowed(const char *path)
{
	if (!path[0] || path[0] == '/')
		return 0;
	for (const char *p = path; *p; p++)
		if (!isalnum((unsigned char)*p) && !strchr("._-/", *p))
			return 0;
	for (const char *part = path; *part;) {
		const char *end = strchr(part, '/');
		const size_t length = end ? (size_t)(end - part) : strlen(part);
		if (length == 0 || (length == 1 && part[0] == '.') || (length == 2 && part[0] == '.' && part[1] == '.'))
			return 0;
		part += length + (end ? 1 : 0);
	}
	return 1;
}

/* path under base, its '/' as the platform's separator, its folders made. 0 on success. */
static int place(const lm_dev *dev, const char *path, char *out, size_t out_bytes)
{
	char rel[LM_PATH_BYTES];
	if (snprintf(rel, sizeof rel, "%s", path) >= (int)sizeof rel)
		return -1;
	for (char *p = rel; *p; p++) {
		if (*p != '/')
			continue;
		*p = '\0';
		char folder[LM_PATH_BYTES];
		if (lm_path_join(folder, sizeof folder, dev->base, rel) != 0)
			return -1;
		mkdir(folder, 0755);
		*p = lm_sep;
	}
	return lm_path_join(out, out_bytes, dev->base, rel);
}

/* A PUT's body, length bytes, some of them in the head's buffer already, into path. */
static int receive_file(lm_dev *dev, int fd, const char *path, const char *already, size_t already_bytes, size_t length)
{
	/* lumen.xex is running, and a file that's open can't be replaced: it goes in beside it, for a restart to take. */
	const char *name = strcmp(path, "lumen.xex") == 0 ? "lumen-update.xex" : path;
	char final[LM_PATH_BYTES], part[LM_PATH_BYTES + 8];
	if (place(dev, name, final, sizeof final) != 0) {
		reply(fd, 400, "path too long\n");
		return -1;
	}
	snprintf(part, sizeof part, "%s.part", final);
	FILE *file = fopen(part, "wb");
	if (file == NULL) {
		reply(fd, 500, "can't write the file\n");
		return -1;
	}
	size_t got = already_bytes < length ? already_bytes : length;
	int ok = fwrite(already, 1, got, file) == got;
	char *chunk = malloc(CHUNK_BYTES);
	ok = ok && chunk != NULL;
	while (ok && got < length) {
		const size_t want = length - got < CHUNK_BYTES ? length - got : CHUNK_BYTES;
		const ssize_t n = recv(fd, chunk, want, 0);
		ok = n > 0 && fwrite(chunk, 1, (size_t)n, file) == (size_t)n;
		if (n > 0)
			got += (size_t)n;
	}
	free(chunk);
	ok = fclose(file) == 0 && ok;
	if (!ok) {
		remove(part);
		reply(fd, 500, "the file didn't come whole\n");
		return -1;
	}
	remove(final);
	if (rename(part, final) != 0) {
		remove(part);
		reply(fd, 500, "can't put the file in place\n");
		return -1;
	}
	lm_log("dev: %s, %zu bytes", final, length);
	reply(fd, 200, "ok\n");
	return 0;
}

/* One request: its head read, its token checked, and what it asks done. */
static void serve(lm_dev *dev, int fd)
{
	struct timeval timeout = { CLIENT_TIMEOUT_S, 0 };
	setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof timeout);
	setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof timeout);
	char *head = malloc(HEAD_BYTES + 1);
	if (head == NULL)
		return;
	head[0] = '\0';
	size_t got = 0;
	char *end = NULL;
	while (got < HEAD_BYTES && (end = strstr(head, "\r\n\r\n")) == NULL) {
		const ssize_t n = recv(fd, head + got, HEAD_BYTES - got, 0);
		if (n <= 0)
			break;
		got += (size_t)n;
		head[got] = '\0';
	}
	if (got == 0 || end == NULL) {
		if (got)
			reply(fd, 400, "no request\n");
		free(head);
		return;
	}
	head[got] = '\0';
	*end = '\0';
	const char *body = end + 4;
	const size_t body_bytes = got - (size_t)(body - head);
	char method[8], target[LM_PATH_BYTES];
	if (sscanf(head, "%7s %511s", method, target) != 2 || target[0] != '/') {
		reply(fd, 400, "bad request line\n");
		free(head);
		return;
	}
	char *query = strchr(target, '?');
	const char *token = "";
	if (query) {
		*query++ = '\0';
		token = strncmp(query, "token=", 6) == 0 ? query + 6 : "";
	}
	if (strcmp(token, dev->token) != 0) {
		lm_log("dev: %s %s refused: the token isn't dev.txt's", method, target);
		reply(fd, 403, "the token isn't dev.txt's\n");
	} else if (strcmp(method, "GET") == 0 && strcmp(target, "/") == 0) {
		reply(fd, 200, "Lumen " LM_VERSION "\n");
	} else if (strcmp(method, "POST") == 0 && strcmp(target, "/restart") == 0) {
		reply(fd, 200, "restarting\n");
		pthread_mutex_lock(&dev->lock);
		dev->restart = 1;
		pthread_mutex_unlock(&dev->lock);
		lm_log("dev: a restart was asked for");
	} else if (strcmp(method, "POST") == 0 && strcmp(target, "/reload") == 0) {
		reply(fd, 200, "reloading the plugins\n");
		pthread_mutex_lock(&dev->lock);
		dev->reload = 1;
		pthread_mutex_unlock(&dev->lock);
		lm_log("dev: a reload of the plugins was asked for");
	} else if (strcmp(method, "PUT") == 0) {
		const char *length_text = NULL;
		for (char *line = strstr(head, "\r\n"); line; line = strstr(line + 2, "\r\n"))
			if (strncasecmp(line + 2, "Content-Length:", 15) == 0)
				length_text = line + 17;
		const long long length = length_text ? atoll(length_text) : -1;
		if (!path_allowed(target + 1)) {
			lm_log("dev: PUT %s refused: not a path in Lumen's folder", target);
			reply(fd, 400, "not a path in Lumen's folder\n");
		} else if (length < 0) {
			reply(fd, 400, "no Content-Length\n");
		} else if (length > MAX_BODY) {
			reply(fd, 413, "too big\n");
		} else {
			receive_file(dev, fd, target + 1, body, body_bytes, (size_t)length);
		}
	} else {
		reply(fd, 404, "GET /, PUT /<path>, POST /restart or POST /reload\n");
	}
	free(head);
}

static void *run(void *arg)
{
	lm_dev *dev = arg;
	while (!stopping(dev)) {
		struct pollfd ready = { dev->listener, POLLIN, 0 };
		if (poll(&ready, 1, STOP_POLL_MS) <= 0 || !(ready.revents & POLLIN))
			continue;
		const int fd = accept(dev->listener, NULL, NULL);
		if (fd < 0)
			continue;
		serve(dev, fd);
		close(fd);
	}
	return NULL;
}

lm_dev *lm_dev_start(const char *base)
{
	char path[LM_PATH_BYTES];
	if (lm_path_join(path, sizeof path, base, "dev.txt") != 0)
		return NULL;
	FILE *file = fopen(path, "r");
	if (file == NULL)
		return NULL;
	char token[TOKEN_BYTES] = "";
	int port = DEFAULT_PORT;
	const int read = fscanf(file, "%63s %d", token, &port);
	fclose(file);
	if (read < 1 || !token[0] || port <= 0 || port > 65535) {
		lm_log("dev: %s needs a token, and a port after it if not %d; no server", path, DEFAULT_PORT);
		return NULL;
	}
	lm_dev *dev = calloc(1, sizeof *dev);
	if (dev == NULL)
		return NULL;
	snprintf(dev->base, sizeof dev->base, "%s", base);
	snprintf(dev->token, sizeof dev->token, "%s", token);
	/* On every address: the console can't bind its own (xsdk docs/GUIDE.md, "Loopback"). */
	dev->listener = socket(AF_INET, SOCK_STREAM, 0);
	const int one = 1;
	struct sockaddr_in addr;
	memset(&addr, 0, sizeof addr);
	addr.sin_family = AF_INET;
	addr.sin_port = htons((uint16_t)port);
	addr.sin_addr.s_addr = htonl(INADDR_ANY);
	if (dev->listener >= 0)
		setsockopt(dev->listener, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
	if (dev->listener < 0 || bind(dev->listener, (struct sockaddr *)&addr, sizeof addr) != 0 ||
		listen(dev->listener, 4) != 0) {
		lm_log("dev: can't listen on tcp %d; no server", port);
		if (dev->listener >= 0)
			close(dev->listener);
		free(dev);
		return NULL;
	}
	pthread_mutex_init(&dev->lock, NULL);
	if (pthread_create(&dev->thread, NULL, run, dev) != 0) {
		lm_log("dev: its thread didn't start");
		close(dev->listener);
		pthread_mutex_destroy(&dev->lock);
		free(dev);
		return NULL;
	}
	lm_log("dev: taking builds on tcp %d (dev.txt)", port);
	return dev;
}

int lm_dev_restart_wanted(lm_dev *dev)
{
	if (dev == NULL)
		return 0;
	pthread_mutex_lock(&dev->lock);
	const int restart = dev->restart;
	dev->restart = 0;
	pthread_mutex_unlock(&dev->lock);
	return restart;
}

void lm_dev_stop(lm_dev *dev)
{
	if (dev == NULL)
		return;
	pthread_mutex_lock(&dev->lock);
	dev->stop = 1;
	pthread_mutex_unlock(&dev->lock);
	pthread_join(dev->thread, NULL);
	close(dev->listener);
	pthread_mutex_destroy(&dev->lock);
	free(dev);
}

int lm_dev_reload_wanted(lm_dev *dev)
{
	if (dev == NULL)
		return 0;
	pthread_mutex_lock(&dev->lock);
	const int reload = dev->reload;
	dev->reload = 0;
	pthread_mutex_unlock(&dev->lock);
	return reload;
}
