#include "ags_port.h"

#include <string.h>

typedef struct {
    char *out;
    size_t cap;
    size_t len;
} ags_fmt_buf;

static void ags_fmt_put(ags_fmt_buf *b, char c)
{
    if (b->len + 1u < b->cap) {
        b->out[b->len] = c;
    }
    b->len++;
}

static void ags_fmt_pad(ags_fmt_buf *b, char c, size_t n)
{
    while (n-- > 0u) {
        ags_fmt_put(b, c);
    }
}

static void ags_fmt_num(ags_fmt_buf *b, unsigned long long v, int negative, unsigned base,
                        int upper, size_t width, char pad)
{
    const char *digits = upper ? "0123456789ABCDEF" : "0123456789abcdef";
    char tmp[24];
    size_t n = 0;
    size_t len;

    do {
        tmp[n++] = digits[v % base];
        v /= base;
    } while (v != 0u);
    len = n + (negative ? 1u : 0u);
    if (negative && pad == '0') {
        ags_fmt_put(b, '-');
    }
    if (width > len) {
        ags_fmt_pad(b, pad, width - len);
    }
    if (negative && pad != '0') {
        ags_fmt_put(b, '-');
    }
    while (n > 0u) {
        ags_fmt_put(b, tmp[--n]);
    }
}

int ags_vsnprintf(char *out, size_t cap, const char *fmt, va_list ap)
{
    ags_fmt_buf b;
    const char *p;

    b.out = out;
    b.cap = cap;
    b.len = 0;
    for (p = fmt; *p != '\0'; p++) {
        char pad = ' ';
        size_t width = 0;
        int lng = 0;
        int size_t_arg = 0;

        if (*p != '%') {
            ags_fmt_put(&b, *p);
            continue;
        }
        p++;
        if (*p == '0') {
            pad = '0';
            p++;
        }
        while (*p >= '0' && *p <= '9') {
            width = width * 10u + (size_t)(*p - '0');
            p++;
        }
        while (*p == 'l') {
            lng++;
            p++;
        }
        if (*p == 'z') {
            size_t_arg = 1;
            p++;
        }
        switch (*p) {
        case 'd': {
            long long v = size_t_arg ? (long long)va_arg(ap, size_t) :
                          lng >= 2 ? va_arg(ap, long long) :
                          lng == 1 ? (long long)va_arg(ap, long) : (long long)va_arg(ap, int);
            unsigned long long mag = v < 0 ? 0ull - (unsigned long long)v : (unsigned long long)v;
            ags_fmt_num(&b, mag, v < 0, 10u, 0, width, pad);
            break;
        }
        case 'u':
        case 'x':
        case 'X': {
            unsigned long long v = size_t_arg ? (unsigned long long)va_arg(ap, size_t) :
                                   lng >= 2 ? va_arg(ap, unsigned long long) :
                                   lng == 1 ? (unsigned long long)va_arg(ap, unsigned long) :
                                   (unsigned long long)va_arg(ap, unsigned int);
            ags_fmt_num(&b, v, 0, *p == 'u' ? 10u : 16u, *p == 'X', width, pad);
            break;
        }
        case 's': {
            const char *s = va_arg(ap, const char *);
            size_t n;
            if (s == NULL) {
                s = "(null)";
            }
            n = strlen(s);
            if (width > n) {
                ags_fmt_pad(&b, ' ', width - n);
            }
            while (*s != '\0') {
                ags_fmt_put(&b, *s++);
            }
            break;
        }
        case 'c':
            ags_fmt_put(&b, (char)va_arg(ap, int));
            break;
        case '%':
            ags_fmt_put(&b, '%');
            break;
        default:
            /* unsupported conversion: emit it literally so the mistake is visible */
            ags_fmt_put(&b, '%');
            if (*p == '\0') {
                p--;
            } else {
                ags_fmt_put(&b, *p);
            }
            break;
        }
    }
    if (cap > 0u) {
        out[b.len < cap ? b.len : cap - 1u] = '\0';
    }
    return (int)b.len;
}

int ags_snprintf(char *out, size_t cap, const char *fmt, ...)
{
    va_list ap;
    int n;

    va_start(ap, fmt);
    n = ags_vsnprintf(out, cap, fmt, ap);
    va_end(ap);
    return n;
}
