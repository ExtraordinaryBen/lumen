#include "lgs_http.h"

#include "lgs_port.h"
#include <string.h>

static int lgs_lower(int c)
{
    return c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : c;
}

/* Case-insensitive match of `name` at the start of a header line, followed by ':'. */
static const char *lgs_header_value(const char *line, const char *end, const char *name)
{
    size_t n = strlen(name);
    size_t i;

    if ((size_t)(end - line) <= n || line[n] != ':') {
        return NULL;
    }
    for (i = 0; i < n; i++) {
        if (lgs_lower((unsigned char)line[i]) != name[i]) {
            return NULL;
        }
    }
    line += n + 1u;
    while (line < end && (*line == ' ' || *line == '\t')) {
        line++;
    }
    return line;
}

int lgs_http_parse(const char *buf, size_t len, lgs_http_req *req)
{
    const char *head_end = NULL;
    const char *line;
    const char *eol;
    const char *sp1;
    const char *sp2;
    const char *q;
    size_t head_len;
    size_t body_len = 0;
    size_t i;
    size_t n;

    for (i = 3; i < len && i < LGS_HTTP_MAX_HEAD; i++) {
        if (memcmp(buf + i - 3u, "\r\n\r\n", 4u) == 0) {
            head_end = buf + i + 1u;
            break;
        }
    }
    if (head_end == NULL) {
        return len >= LGS_HTTP_MAX_HEAD ? -1 : 0;
    }
    head_len = (size_t)(head_end - buf);

    /* request line: METHOD SP target SP HTTP/1.x */
    eol = memchr(buf, '\r', head_len);
    sp1 = memchr(buf, ' ', (size_t)(eol - buf));
    if (sp1 == NULL) {
        return -1;
    }
    sp2 = memchr(sp1 + 1, ' ', (size_t)(eol - sp1 - 1));
    if (sp2 == NULL || (size_t)(sp1 - buf) >= sizeof(req->method) || sp1 == buf ||
        sp1[1] != '/' || (size_t)(eol - sp2 - 1) != 8u || memcmp(sp2 + 1, "HTTP/1.", 7u) != 0) {
        return -1;
    }
    memcpy(req->method, buf, (size_t)(sp1 - buf));
    req->method[sp1 - buf] = '\0';
    q = memchr(sp1 + 1, '?', (size_t)(sp2 - sp1 - 1));
    n = (size_t)((q != NULL ? q : sp2) - (sp1 + 1));
    if (n >= sizeof(req->path)) {
        return -1;
    }
    memcpy(req->path, sp1 + 1, n);
    req->path[n] = '\0';
    n = q != NULL ? (size_t)(sp2 - q - 1) : 0u;
    if (n >= 1024u) {
        return -1;
    }
    if (n > 0u) {
        memcpy(req->params, q + 1, n);
    }
    req->params[n] = '\0';

    for (line = eol + 2; line < head_end - 2; line = eol + 2) {
        const char *v;
        eol = memchr(line, '\r', (size_t)(head_end - line));
        if (eol == NULL) {
            return -1;
        }
        if (lgs_header_value(line, eol, "transfer-encoding") != NULL) {
            return -1;
        }
        v = lgs_header_value(line, eol, "content-length");
        if (v != NULL) {
            body_len = 0;
            if (v == eol) {
                return -1;
            }
            for (; v < eol; v++) {
                if (*v < '0' || *v > '9' || body_len > LGS_HTTP_MAX_BODY) {
                    return -1;
                }
                body_len = body_len * 10u + (size_t)(*v - '0');
            }
            if (body_len > LGS_HTTP_MAX_BODY) {
                return -1;
            }
        }
    }
    if (len < head_len + body_len) {
        return 0;
    }
    if (body_len > 0u) {
        size_t plen = strlen(req->params);
        if (plen > 0u) {
            req->params[plen++] = '&';
        }
        memcpy(req->params + plen, head_end, body_len);
        req->params[plen + body_len] = '\0';
        if (strlen(req->params) != plen + body_len) {
            return -1;
        }
    }
    return 1;
}

static int lgs_hexval(int c)
{
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    c = lgs_lower(c);
    return c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
}

int lgs_http_param(const char *params, const char *key, char *out, size_t cap)
{
    size_t klen = strlen(key);
    const char *p = params;

    while (*p != '\0') {
        const char *end = strchr(p, '&');
        if (end == NULL) {
            end = p + strlen(p);
        }
        if ((size_t)(end - p) >= klen && memcmp(p, key, klen) == 0 &&
            (p + klen == end || p[klen] == '=')) {
            const char *v = p + klen + (p + klen == end ? 0u : 1u);
            size_t n = 0;
            while (v < end) {
                int c = (unsigned char)*v;
                if (c == '+') {
                    c = ' ';
                    v++;
                } else if (c == '%') {
                    int hi;
                    int lo;
                    if (end - v < 3) {
                        return -1;
                    }
                    hi = lgs_hexval((unsigned char)v[1]);
                    lo = lgs_hexval((unsigned char)v[2]);
                    if (hi < 0 || lo < 0) {
                        return -1;
                    }
                    c = hi * 16 + lo;
                    v += 3;
                } else {
                    v++;
                }
                if (n + 1u >= cap) {
                    return -1;
                }
                out[n++] = (char)c;
            }
            out[n] = '\0';
            return 0;
        }
        p = *end == '&' ? end + 1 : end;
    }
    return -1;
}

const char *lgs_http_reason(int status)
{
    switch (status) {
    case 200: return "OK";
    case 400: return "Bad Request";
    case 404: return "Not Found";
    case 405: return "Method Not Allowed";
    case 409: return "Conflict";
    case 500: return "Internal Server Error";
    case 503: return "Service Unavailable";
    default: return "Error";
    }
}

size_t lgs_http_head(char *out, size_t cap, int status, const char *content_type,
                     size_t body_len)
{
    int n = lgs_snprintf(out, cap,
                     "HTTP/1.1 %d %s\r\n"
                     "Content-Type: %s\r\n"
                     "Content-Length: %lu\r\n"
                     "Cache-Control: no-store\r\n"
                     "Connection: close\r\n"
                     "\r\n",
                     status, lgs_http_reason(status), content_type, (unsigned long)body_len);
    return n < 0 || (size_t)n >= cap ? 0u : (size_t)n;
}
