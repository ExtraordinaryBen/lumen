#ifndef LM_HTTP_H
#define LM_HTTP_H

#include <stddef.h>
#include <stdint.h>

/* HTTP and HTTPS for plugins (lumen.http), on libcurl's multi interface on a thread of its own, so neither a request
 * nor a TLS handshake ever holds up a frame. Certificates are checked against cacert.pem in Lumen's
 * folder. A response's body comes back in memory, or goes to a file through <file>.part, renamed into place once all
 * of it has come. */

typedef struct lm_http lm_http;

enum {
	/* Requests running at once, across every plugin. */
	LM_HTTP_MAX_REQUESTS = 16,
};

typedef struct lm_http_options {
	/* "GET" when NULL. */
	const char *method;
	/* Sent as the request's body when not NULL. */
	const char *body;
	size_t body_bytes;
	/* "Name: value" lines. */
	const char *const *headers;
	size_t header_count;
	/* Where the body goes; in memory when NULL. */
	const char *to;
	/* The whole request's limit; 0 for the default, 30 s. */
	long timeout_ms;
	/* The most of a body kept in memory; 0 for the default, 16 MB. */
	size_t max_bytes;
	/* Whether redirects are followed, up to 10. */
	int follow;
} lm_http_options;

typedef struct lm_http_result {
	/* NULL when a response came, whatever its status; else why there was none. */
	const char *error;
	long status;
	/* The body when kept in memory, nul-terminated; NULL when it went to a file. */
	const char *body;
	size_t body_bytes;
	/* The last response's header lines, as they came. */
	const char *headers;
	/* The URL after redirects. */
	const char *url;
} lm_http_result;

/* cainfo is the CA bundle's path; NULL with why in error when curl couldn't start. */
lm_http *lm_http_open(const char *cainfo, const char *user_agent, char *error, size_t error_bytes);
void lm_http_close(lm_http *http);
/* Starts a request: its id, above 0, or -1 with why in error. */
int lm_http_start(lm_http *http, const char *url, const lm_http_options *options, char *error, size_t error_bytes);
/* 1 when the request is done, with result filled until lm_http_forget; 0 while it runs; -1 for an id it doesn't
 * know. */
int lm_http_poll(lm_http *http, int id, lm_http_result *result);
/* How much of the body has come, and its whole size, 0 while that isn't known. */
void lm_http_progress(lm_http *http, int id, uint64_t *got, uint64_t *total);
/* Ends the request, if it's running, and frees it. */
void lm_http_forget(lm_http *http, int id);

#endif
