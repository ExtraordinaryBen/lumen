#include "ags_json.h"

#include "ags_port.h"
#include <string.h>

void ags_json_init(ags_json *j)
{
    memset(j, 0, sizeof(*j));
}

void ags_json_free(ags_json *j)
{
    ags_free(j->buf);
    memset(j, 0, sizeof(*j));
}

static void ags_json_raw(ags_json *j, const char *s, size_t n)
{
    if (j->failed) {
        return;
    }
    if (j->len + n + 1u > j->cap) {
        size_t cap = j->cap == 0u ? 1024u : j->cap;
        char *buf;
        while (j->len + n + 1u > cap) {
            cap *= 2u;
        }
        buf = (char *)ags_realloc(j->buf, cap);
        if (buf == NULL) {
            j->failed = 1;
            return;
        }
        j->buf = buf;
        j->cap = cap;
    }
    memcpy(j->buf + j->len, s, n);
    j->len += n;
    j->buf[j->len] = '\0';
}

static void ags_json_sep(ags_json *j)
{
    if (j->need_comma) {
        ags_json_raw(j, ",", 1u);
    }
}

void ags_json_obj_begin(ags_json *j)
{
    ags_json_sep(j);
    ags_json_raw(j, "{", 1u);
    j->need_comma = 0;
}

void ags_json_obj_end(ags_json *j)
{
    ags_json_raw(j, "}", 1u);
    j->need_comma = 1;
}

void ags_json_arr_begin(ags_json *j)
{
    ags_json_sep(j);
    ags_json_raw(j, "[", 1u);
    j->need_comma = 0;
}

void ags_json_arr_end(ags_json *j)
{
    ags_json_raw(j, "]", 1u);
    j->need_comma = 1;
}

/* Bytes outside printable ASCII are written as \u00XX (read as Latin-1), so titles from
 * untrusted peers always produce valid JSON whatever their encoding. */
static void ags_json_quoted(ags_json *j, const char *s, size_t n)
{
    static const char hex[] = "0123456789abcdef";
    size_t i;

    ags_json_raw(j, "\"", 1u);
    for (i = 0; i < n; i++) {
        unsigned char c = (unsigned char)s[i];
        if (c == '"' || c == '\\') {
            char esc[2];
            esc[0] = '\\';
            esc[1] = (char)c;
            ags_json_raw(j, esc, 2u);
        } else if (c < 0x20u || c > 0x7eu) {
            char esc[6];
            esc[0] = '\\';
            esc[1] = 'u';
            esc[2] = '0';
            esc[3] = '0';
            esc[4] = hex[c >> 4];
            esc[5] = hex[c & 0x0fu];
            ags_json_raw(j, esc, 6u);
        } else {
            ags_json_raw(j, (const char *)&s[i], 1u);
        }
    }
    ags_json_raw(j, "\"", 1u);
}

void ags_json_key(ags_json *j, const char *key)
{
    ags_json_sep(j);
    ags_json_quoted(j, key, strlen(key));
    ags_json_raw(j, ":", 1u);
    j->need_comma = 0;
}

void ags_json_strn(ags_json *j, const char *value, size_t len)
{
    ags_json_sep(j);
    ags_json_quoted(j, value, len);
    j->need_comma = 1;
}

void ags_json_str(ags_json *j, const char *value)
{
    ags_json_strn(j, value, strlen(value));
}

void ags_json_u64(ags_json *j, uint64_t value)
{
    char tmp[21];
    size_t n = sizeof(tmp);

    do {
        tmp[--n] = (char)('0' + (int)(value % 10u));
        value /= 10u;
    } while (value != 0u);
    ags_json_sep(j);
    ags_json_raw(j, tmp + n, sizeof(tmp) - n);
    j->need_comma = 1;
}

void ags_json_bool(ags_json *j, int value)
{
    ags_json_sep(j);
    ags_json_raw(j, value ? "true" : "false", value ? 4u : 5u);
    j->need_comma = 1;
}

void ags_json_null(ags_json *j)
{
    ags_json_sep(j);
    ags_json_raw(j, "null", 4u);
    j->need_comma = 1;
}
