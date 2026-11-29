#include "lm_http.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <curl/curl.h>

enum {
	DEFAULT_TIMEOUT_MS = 30000,
	CONNECT_TIMEOUT_MS = 15000,
	DEFAULT_MAX_BYTES = 16 * 1024 * 1024,
	MAX_REDIRECTS = 10,
};

typedef struct buffer {
	char *data;
	size_t bytes;
	size_t capacity;
} buffer;

typedef struct request {
	int id;
	CURL *easy;
	struct curl_slist *headers;
	char *post;
	buffer body;
	buffer head;
	size_t max_bytes;
	int too_big;
	/* A body going to a file: to, written as part until it's all there. */
	FILE *file;
	char *to;
	char *part;
	int done;
	char error[CURL_ERROR_SIZE];
	long status;
	struct request *next;
} request;

struct lm_http {
	CURLM *multi;
	char *cainfo;
	char *user_agent;
	request *requests;
	size_t count;
	int next_id;
};

/* Appends bytes, keeping a nul after them; 0 when they fit. */
static int append(buffer *b, const char *data, size_t bytes)
{
	if (b->bytes + bytes + 1 > b->capacity) {
		size_t capacity = b->capacity ? b->capacity : 4096;
		while (capacity < b->bytes + bytes + 1)
			capacity *= 2;
		char *grown = realloc(b->data, capacity);
		if (grown == NULL)
			return -1;
		b->data = grown;
		b->capacity = capacity;
	}
	memcpy(b->data + b->bytes, data, bytes);
	b->bytes += bytes;
	b->data[b->bytes] = '\0';
	return 0;
}

static size_t on_body(char *data, size_t size, size_t count, void *user)
{
	request *r = user;
	const size_t bytes = size * count;
	if (r->file)
		return fwrite(data, 1, bytes, r->file);
	if (r->body.bytes + bytes > r->max_bytes) {
		r->too_big = 1;
		return CURL_WRITEFUNC_ERROR;
	}
	return append(&r->body, data, bytes) == 0 ? bytes : CURL_WRITEFUNC_ERROR;
}

static size_t on_header(char *data, size_t size, size_t count, void *user)
{
	request *r = user;
	const size_t bytes = size * count;
	/* A redirect's response starts again: only the last one's headers are kept. */
	if (bytes >= 5 && memcmp(data, "HTTP/", 5) == 0)
		r->head.bytes = 0;
	return append(&r->head, data, bytes) == 0 ? bytes : 0;
}

static void free_request(lm_http *http, request *r)
{
	if (r->easy) {
		curl_multi_remove_handle(http->multi, r->easy);
		curl_easy_cleanup(r->easy);
	}
	if (r->file) {
		fclose(r->file);
		remove(r->part);
	}
	curl_slist_free_all(r->headers);
	free(r->post);
	free(r->body.data);
	free(r->head.data);
	free(r->to);
	free(r->part);
	free(r);
}

lm_http *lm_http_open(const char *cainfo, const char *user_agent, char *error, size_t error_bytes)
{
	if (curl_global_init(CURL_GLOBAL_DEFAULT) != CURLE_OK) {
		snprintf(error, error_bytes, "curl_global_init failed");
		return NULL;
	}
	lm_http *http = calloc(1, sizeof *http);
	if (http)
		http->multi = curl_multi_init();
	if (http)
		http->cainfo = strdup(cainfo);
	if (http)
		http->user_agent = strdup(user_agent);
	if (http == NULL || http->multi == NULL || http->cainfo == NULL || http->user_agent == NULL) {
		snprintf(error, error_bytes, "out of memory");
		lm_http_close(http);
		return NULL;
	}
	http->next_id = 1;
	return http;
}

void lm_http_close(lm_http *http)
{
	if (http) {
		while (http->requests) {
			request *r = http->requests;
			http->requests = r->next;
			free_request(http, r);
		}
		if (http->multi)
			curl_multi_cleanup(http->multi);
		free(http->cainfo);
		free(http->user_agent);
		free(http);
	}
	curl_global_cleanup();
}

int lm_http_start(lm_http *http, const char *url, const lm_http_options *options, char *error, size_t error_bytes)
{
	if (http->count >= LM_HTTP_MAX_REQUESTS) {
		snprintf(error, error_bytes, "too many requests at once (%d)", LM_HTTP_MAX_REQUESTS);
		return -1;
	}
	request *r = calloc(1, sizeof *r);
	if (r == NULL || (r->easy = curl_easy_init()) == NULL) {
		snprintf(error, error_bytes, "out of memory");
		free(r);
		return -1;
	}
	r->max_bytes = options->max_bytes ? options->max_bytes : DEFAULT_MAX_BYTES;
	for (size_t i = 0; i < options->header_count; i++) {
		struct curl_slist *more = curl_slist_append(r->headers, options->headers[i]);
		if (more == NULL)
			goto out_of_memory;
		r->headers = more;
	}
	if (options->to) {
		const size_t length = strlen(options->to);
		r->to = strdup(options->to);
		r->part = malloc(length + sizeof ".part");
		if (r->to == NULL || r->part == NULL)
			goto out_of_memory;
		memcpy(r->part, options->to, length);
		memcpy(r->part + length, ".part", sizeof ".part");
		r->file = fopen(r->part, "wb");
		if (r->file == NULL) {
			snprintf(error, error_bytes, "can't write %s", r->part);
			free_request(http, r);
			return -1;
		}
	}

	CURL *easy = r->easy;
	curl_easy_setopt(easy, CURLOPT_URL, url);
	curl_easy_setopt(easy, CURLOPT_PROTOCOLS_STR, "http,https");
	curl_easy_setopt(easy, CURLOPT_REDIR_PROTOCOLS_STR, "http,https");
	curl_easy_setopt(easy, CURLOPT_CAINFO, http->cainfo);
	curl_easy_setopt(easy, CURLOPT_USERAGENT, http->user_agent);
	curl_easy_setopt(easy, CURLOPT_NOSIGNAL, 1L);
	curl_easy_setopt(easy, CURLOPT_ERRORBUFFER, r->error);
	curl_easy_setopt(easy, CURLOPT_WRITEFUNCTION, on_body);
	curl_easy_setopt(easy, CURLOPT_WRITEDATA, r);
	curl_easy_setopt(easy, CURLOPT_HEADERFUNCTION, on_header);
	curl_easy_setopt(easy, CURLOPT_HEADERDATA, r);
	curl_easy_setopt(easy, CURLOPT_TIMEOUT_MS, options->timeout_ms > 0 ? options->timeout_ms : (long)DEFAULT_TIMEOUT_MS);
	curl_easy_setopt(easy, CURLOPT_CONNECTTIMEOUT_MS, (long)CONNECT_TIMEOUT_MS);
	curl_easy_setopt(easy, CURLOPT_FOLLOWLOCATION, options->follow ? 1L : 0L);
	curl_easy_setopt(easy, CURLOPT_MAXREDIRS, (long)MAX_REDIRECTS);
	if (r->headers)
		curl_easy_setopt(easy, CURLOPT_HTTPHEADER, r->headers);
	const char *method = options->method ? options->method : "GET";
	if (strcmp(method, "HEAD") == 0) {
		curl_easy_setopt(easy, CURLOPT_NOBODY, 1L);
	} else if (strcmp(method, "GET") != 0) {
		curl_easy_setopt(easy, CURLOPT_CUSTOMREQUEST, method);
	}
	if (options->body) {
		r->post = malloc(options->body_bytes ? options->body_bytes : 1);
		if (r->post == NULL)
			goto out_of_memory;
		memcpy(r->post, options->body, options->body_bytes);
		curl_easy_setopt(easy, CURLOPT_POSTFIELDS, r->post);
		curl_easy_setopt(easy, CURLOPT_POSTFIELDSIZE_LARGE, (curl_off_t)options->body_bytes);
	}
	if (curl_multi_add_handle(http->multi, easy) != CURLM_OK) {
		snprintf(error, error_bytes, "curl wouldn't take the request");
		free_request(http, r);
		return -1;
	}
	r->id = http->next_id++;
	if (http->next_id <= 0)
		http->next_id = 1;
	r->next = http->requests;
	http->requests = r;
	http->count++;
	return r->id;

out_of_memory:
	snprintf(error, error_bytes, "out of memory");
	free_request(http, r);
	return -1;
}

static request *find(lm_http *http, int id)
{
	for (request *r = http->requests; r; r = r->next)
		if (r->id == id)
			return r;
	return NULL;
}

/* A request curl has finished: its status, and its file renamed into place when all of it came. */
static void finish(request *r, CURLcode code)
{
	r->done = 1;
	curl_easy_getinfo(r->easy, CURLINFO_RESPONSE_CODE, &r->status);
	if (code == CURLE_OK)
		r->error[0] = '\0';
	else if (r->too_big)
		snprintf(r->error, sizeof r->error, "the body is over %zu bytes", r->max_bytes);
	else if (r->error[0] == '\0')
		snprintf(r->error, sizeof r->error, "%s", curl_easy_strerror(code));
	/* Mbed TLS's messages end in a newline. */
	for (size_t length = strlen(r->error); length > 0 && (r->error[length - 1] == '\n' || r->error[length - 1] == ' ');)
		r->error[--length] = '\0';
	if (r->file == NULL)
		return;
	const int written = fclose(r->file) == 0;
	r->file = NULL;
	if (code == CURLE_OK && r->status >= 200 && r->status < 300 && written) {
		/* FATX won't rename over a file. */
		remove(r->to);
		if (rename(r->part, r->to) != 0)
			snprintf(r->error, sizeof r->error, "can't rename %s to %s", r->part, r->to);
	} else {
		if (code == CURLE_OK && !written)
			snprintf(r->error, sizeof r->error, "can't write %s", r->part);
		remove(r->part);
	}
}

void lm_http_perform(lm_http *http)
{
	if (http->count == 0)
		return;
	int running = 0;
	curl_multi_perform(http->multi, &running);
	CURLMsg *message;
	int left;
	while ((message = curl_multi_info_read(http->multi, &left)) != NULL) {
		if (message->msg != CURLMSG_DONE)
			continue;
		for (request *r = http->requests; r; r = r->next)
			if (r->easy == message->easy_handle && !r->done)
				finish(r, message->data.result);
	}
}

int lm_http_poll(lm_http *http, int id, lm_http_result *result)
{
	request *r = find(http, id);
	if (r == NULL)
		return -1;
	if (!r->done)
		return 0;
	memset(result, 0, sizeof *result);
	result->error = r->error[0] ? r->error : NULL;
	result->status = r->status;
	if (r->to == NULL) {
		result->body = r->body.data ? r->body.data : "";
		result->body_bytes = r->body.bytes;
	}
	result->headers = r->head.data ? r->head.data : "";
	char *url = NULL;
	curl_easy_getinfo(r->easy, CURLINFO_EFFECTIVE_URL, &url);
	result->url = url ? url : "";
	return 1;
}

void lm_http_forget(lm_http *http, int id)
{
	for (request **link = &http->requests; *link; link = &(*link)->next) {
		request *r = *link;
		if (r->id != id)
			continue;
		*link = r->next;
		http->count--;
		free_request(http, r);
		return;
	}
}
