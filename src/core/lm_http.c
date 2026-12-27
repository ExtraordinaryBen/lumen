#include "lm_http.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <curl/curl.h>

/* Every curl call is on the requests' thread: it makes each request's handle, runs them, and cleans each up once it's
 * done or given up on. The caller's thread only queues requests, reads those done, and frees those curl has let go
 * of. A request is the caller's while queued or done, and the thread's while running. */

enum {
	DEFAULT_TIMEOUT_MS = 30000,
	CONNECT_TIMEOUT_MS = 15000,
	DEFAULT_MAX_BYTES = 16 * 1024 * 1024,
	MAX_REDIRECTS = 10,
	/* How long the thread waits on its sockets before looking for new requests: curl for xsdk has no socket pair, so
	 * curl_multi_wakeup isn't there to cut a wait short. */
	POLL_MS = 20,
	/* A download to a file may take long, so it ends by going quiet: this many seconds without a byte. */
	STALL_SECONDS = 30,
};

typedef struct buffer {
	char *data;
	size_t bytes;
	size_t capacity;
} buffer;

typedef enum stage {
	QUEUED,
	RUNNING,
	DONE,
} stage;

typedef struct request {
	int id;
	stage stage;
	/* Given up on while running: the thread frees it. */
	int forgotten;
	/* What to ask, copied at the start. */
	char *url;
	char *method;
	char **headers;
	size_t header_count;
	char *post;
	size_t post_bytes;
	int has_post;
	long timeout_ms;
	int follow;
	size_t max_bytes;
	/* The thread's while running. */
	CURL *easy;
	struct curl_slist *header_list;
	buffer body;
	buffer head;
	int too_big;
	/* How far the body is, and the whole of it when the server said: under the lock, as the caller reads them. */
	uint64_t got, total;
	pthread_mutex_t *lock;
	/* A body going to a file: to, written as part until it's all there. Opened at the start, so a file that can't be
	 * written fails then. */
	FILE *file;
	char *to;
	char *part;
	/* Once done. */
	char error[CURL_ERROR_SIZE];
	long status;
	char *final_url;
	struct request *next;
} request;

struct lm_http {
	char *cainfo;
	char *user_agent;
	pthread_t thread;
	int thread_started;
	pthread_mutex_t lock;
	pthread_cond_t wake;
	int stopping;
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
	curl_off_t total = -1;
	curl_easy_getinfo(r->easy, CURLINFO_CONTENT_LENGTH_DOWNLOAD_T, &total);
	pthread_mutex_lock(r->lock);
	r->got += bytes;
	r->total = total > 0 ? (uint64_t)total : 0;
	pthread_mutex_unlock(r->lock);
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

/* Frees what isn't curl's; the thread has cleaned up r's handle and header list. */
static void free_request(request *r)
{
	if (r->file) {
		fclose(r->file);
		remove(r->part);
	}
	for (size_t i = 0; i < r->header_count; i++)
		free(r->headers[i]);
	free(r->headers);
	free(r->url);
	free(r->method);
	free(r->post);
	free(r->body.data);
	free(r->head.data);
	free(r->to);
	free(r->part);
	free(r->final_url);
	free(r);
}

/* On the thread: r's handle made and set up from what it asks; 0 when it was. */
static int make_handle(lm_http *http, request *r)
{
	r->easy = curl_easy_init();
	if (r->easy == NULL)
		return -1;
	for (size_t i = 0; i < r->header_count; i++) {
		struct curl_slist *more = curl_slist_append(r->header_list, r->headers[i]);
		if (more == NULL)
			return -1;
		r->header_list = more;
	}
	CURL *easy = r->easy;
	curl_easy_setopt(easy, CURLOPT_URL, r->url);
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
	curl_easy_setopt(easy, CURLOPT_TIMEOUT_MS, r->timeout_ms > 0 ? r->timeout_ms : (long)DEFAULT_TIMEOUT_MS);
	curl_easy_setopt(easy, CURLOPT_CONNECTTIMEOUT_MS, (long)CONNECT_TIMEOUT_MS);
	curl_easy_setopt(easy, CURLOPT_FOLLOWLOCATION, r->follow ? 1L : 0L);
	curl_easy_setopt(easy, CURLOPT_MAXREDIRS, (long)MAX_REDIRECTS);
	if (r->header_list)
		curl_easy_setopt(easy, CURLOPT_HTTPHEADER, r->header_list);
	if (r->file) {
		curl_easy_setopt(easy, CURLOPT_LOW_SPEED_LIMIT, 1L);
		curl_easy_setopt(easy, CURLOPT_LOW_SPEED_TIME, (long)STALL_SECONDS);
	}
	const char *method = r->method ? r->method : "GET";
	if (strcmp(method, "HEAD") == 0)
		curl_easy_setopt(easy, CURLOPT_NOBODY, 1L);
	else if (strcmp(method, "GET") != 0)
		curl_easy_setopt(easy, CURLOPT_CUSTOMREQUEST, method);
	if (r->has_post) {
		curl_easy_setopt(easy, CURLOPT_POSTFIELDS, r->post);
		curl_easy_setopt(easy, CURLOPT_POSTFIELDSIZE_LARGE, (curl_off_t)r->post_bytes);
	}
	return 0;
}

/* On the thread: what curl says about r once it's finished, its file renamed into place when all of it came, and its
 * handle cleaned up. */
static void finish(CURLM *multi, request *r, CURLcode code)
{
	if (r->easy) {
		curl_easy_getinfo(r->easy, CURLINFO_RESPONSE_CODE, &r->status);
		char *url = NULL;
		curl_easy_getinfo(r->easy, CURLINFO_EFFECTIVE_URL, &url);
		r->final_url = strdup(url ? url : "");
		curl_multi_remove_handle(multi, r->easy);
		curl_easy_cleanup(r->easy);
		r->easy = NULL;
	}
	curl_slist_free_all(r->header_list);
	r->header_list = NULL;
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

static void *run(void *arg)
{
	lm_http *http = arg;
	CURLM *multi = curl_multi_init();
	pthread_mutex_lock(&http->lock);
	for (;;) {
		/* Queued requests started, and those given up on dropped. */
		int running = 0;
		for (request **link = &http->requests; *link;) {
			request *r = *link;
			if (r->stage == QUEUED) {
				if (multi && make_handle(http, r) == 0 && curl_multi_add_handle(multi, r->easy) == CURLM_OK) {
					r->stage = RUNNING;
				} else {
					snprintf(r->error, sizeof r->error, "curl wouldn't take the request");
					finish(multi, r, CURLE_FAILED_INIT);
					r->stage = DONE;
				}
			}
			if (r->stage == RUNNING && r->forgotten) {
				*link = r->next;
				finish(multi, r, CURLE_ABORTED_BY_CALLBACK);
				free_request(r);
				continue;
			}
			running += r->stage == RUNNING;
			link = &r->next;
		}
		if (http->stopping)
			break;
		if (running == 0) {
			pthread_cond_wait(&http->wake, &http->lock);
			continue;
		}
		pthread_mutex_unlock(&http->lock);
		/* Off the lock: the caller only touches requests that are queued or done. */
		curl_multi_poll(multi, NULL, 0, POLL_MS, NULL);
		int still = 0;
		curl_multi_perform(multi, &still);
		pthread_mutex_lock(&http->lock);
		CURLMsg *message;
		int left;
		while ((message = curl_multi_info_read(multi, &left)) != NULL) {
			if (message->msg != CURLMSG_DONE)
				continue;
			for (request *r = http->requests; r; r = r->next) {
				if (r->easy == message->easy_handle && r->stage == RUNNING) {
					finish(multi, r, message->data.result);
					r->stage = DONE;
					break;
				}
			}
		}
	}
	/* Stopping: every request still running ended here, as only this thread may clean up their handles. */
	for (request *r = http->requests; r; r = r->next) {
		if (r->stage == RUNNING) {
			finish(multi, r, CURLE_ABORTED_BY_CALLBACK);
			r->stage = DONE;
		}
	}
	pthread_mutex_unlock(&http->lock);
	if (multi)
		curl_multi_cleanup(multi);
	return NULL;
}

lm_http *lm_http_open(const char *cainfo, const char *user_agent, char *error, size_t error_bytes)
{
	if (curl_global_init(CURL_GLOBAL_DEFAULT) != CURLE_OK) {
		snprintf(error, error_bytes, "curl_global_init failed");
		return NULL;
	}
	lm_http *http = calloc(1, sizeof *http);
	if (http == NULL || (http->cainfo = strdup(cainfo)) == NULL || (http->user_agent = strdup(user_agent)) == NULL) {
		snprintf(error, error_bytes, "out of memory");
		lm_http_close(http);
		return NULL;
	}
	http->next_id = 1;
	pthread_mutex_init(&http->lock, NULL);
	pthread_cond_init(&http->wake, NULL);
	if (pthread_create(&http->thread, NULL, run, http) != 0) {
		snprintf(error, error_bytes, "can't start the requests' thread");
		lm_http_close(http);
		return NULL;
	}
	http->thread_started = 1;
	return http;
}

void lm_http_close(lm_http *http)
{
	if (http) {
		if (http->thread_started) {
			pthread_mutex_lock(&http->lock);
			http->stopping = 1;
			pthread_cond_signal(&http->wake);
			pthread_mutex_unlock(&http->lock);
			pthread_join(http->thread, NULL);
			pthread_cond_destroy(&http->wake);
			pthread_mutex_destroy(&http->lock);
		}
		while (http->requests) {
			request *r = http->requests;
			http->requests = r->next;
			free_request(r);
		}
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
	if (r == NULL)
		goto out_of_memory;
	r->max_bytes = options->max_bytes ? options->max_bytes : DEFAULT_MAX_BYTES;
	r->timeout_ms = options->timeout_ms;
	r->follow = options->follow;
	r->lock = &http->lock;
	if ((r->url = strdup(url)) == NULL || (options->method && (r->method = strdup(options->method)) == NULL))
		goto out_of_memory;
	if (options->header_count) {
		r->headers = calloc(options->header_count, sizeof *r->headers);
		if (r->headers == NULL)
			goto out_of_memory;
		for (; r->header_count < options->header_count; r->header_count++)
			if ((r->headers[r->header_count] = strdup(options->headers[r->header_count])) == NULL)
				goto out_of_memory;
	}
	if (options->body) {
		r->has_post = 1;
		r->post_bytes = options->body_bytes;
		r->post = malloc(options->body_bytes ? options->body_bytes : 1);
		if (r->post == NULL)
			goto out_of_memory;
		memcpy(r->post, options->body, options->body_bytes);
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
			free_request(r);
			return -1;
		}
	}
	pthread_mutex_lock(&http->lock);
	r->id = http->next_id++;
	if (http->next_id <= 0)
		http->next_id = 1;
	r->stage = QUEUED;
	r->next = http->requests;
	http->requests = r;
	http->count++;
	pthread_cond_signal(&http->wake);
	pthread_mutex_unlock(&http->lock);
	return r->id;

out_of_memory:
	snprintf(error, error_bytes, "out of memory");
	if (r)
		free_request(r);
	return -1;
}

int lm_http_poll(lm_http *http, int id, lm_http_result *result)
{
	pthread_mutex_lock(&http->lock);
	request *r = http->requests;
	while (r && r->id != id)
		r = r->next;
	int state = r == NULL ? -1 : r->stage == DONE ? 1 : 0;
	if (state == 1) {
		memset(result, 0, sizeof *result);
		result->error = r->error[0] ? r->error : NULL;
		result->status = r->status;
		if (r->to == NULL) {
			result->body = r->body.data ? r->body.data : "";
			result->body_bytes = r->body.bytes;
		}
		result->headers = r->head.data ? r->head.data : "";
		result->url = r->final_url ? r->final_url : "";
	}
	pthread_mutex_unlock(&http->lock);
	return state;
}

void lm_http_progress(lm_http *http, int id, uint64_t *got, uint64_t *total)
{
	*got = *total = 0;
	pthread_mutex_lock(&http->lock);
	for (request *r = http->requests; r; r = r->next)
		if (r->id == id)
			*got = r->got, *total = r->total;
	pthread_mutex_unlock(&http->lock);
}

void lm_http_forget(lm_http *http, int id)
{
	pthread_mutex_lock(&http->lock);
	for (request **link = &http->requests; *link; link = &(*link)->next) {
		request *r = *link;
		if (r->id != id)
			continue;
		http->count--;
		if (r->stage == RUNNING) {
			/* The thread's: it ends and frees it. */
			r->forgotten = 1;
			r->id = 0;
		} else {
			*link = r->next;
			free_request(r);
		}
		break;
	}
	pthread_mutex_unlock(&http->lock);
}
