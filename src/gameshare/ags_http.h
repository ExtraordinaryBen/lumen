#ifndef AGS_HTTP_H
#define AGS_HTTP_H

#include <stddef.h>

#define AGS_HTTP_PORT 49702
#define AGS_HTTP_MAX_HEAD 4096u
#define AGS_HTTP_MAX_BODY 1024u
#define AGS_HTTP_MAX_REQUEST (AGS_HTTP_MAX_HEAD + AGS_HTTP_MAX_BODY)

/* Minimal HTTP/1.x request: one request per connection, no chunked bodies. Parameters
 * are the query string followed by a form-encoded body, if any, joined with '&'. */
typedef struct {
    char method[8];
    char path[128];
    char params[1024 + AGS_HTTP_MAX_BODY + 2u];
} ags_http_req;

/* 1 = complete request parsed, 0 = need more bytes, -1 = malformed or too large. */
int ags_http_parse(const char *buf, size_t len, ags_http_req *req);
/* Finds `key` in an a=1&b=2 string and URL-decodes its value. 0 = found. */
int ags_http_param(const char *params, const char *key, char *out, size_t cap);
const char *ags_http_reason(int status);
/* Writes a response head with Content-Length and Connection: close. 0 if it does not fit. */
size_t ags_http_head(char *out, size_t cap, int status, const char *content_type,
                     size_t body_len);

#endif
