#include "lgs_port.h"

#include <string.h>

typedef struct {
    char *out;
    size_t cap;
    size_t len;
} lgs_fmt_buf;

static void lgs_fmt_put(lgs_fmt_buf *b, char c)
{
    if (b->len + 1u < b->cap) {
        b->out[b->len] = c;
    }
    b->len++;
}

static void lgs_fmt_pad(lgs_fmt_buf *b, char c, size_t n)
{
    while (n-- > 0u) {
        lgs_fmt_put(b, c);
    }
}

static void lgs_fmt_num(lgs_fmt_buf *b, unsigned long long v, int negative, unsigned base,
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
        lgs_fmt_put(b, '-');
    }
    if (width > len) {
        lgs_fmt_pad(b, pad, width - len);
    }
    if (negative && pad != '0') {
        lgs_fmt_put(b, '-');
    }
    while (n > 0u) {
        lgs_fmt_put(b, tmp[--n]);
    }
}

int lgs_vsnprintf(char *out, size_t cap, const char *fmt, va_list ap)
{
    lgs_fmt_buf b;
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
            lgs_fmt_put(&b, *p);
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
            lgs_fmt_num(&b, mag, v < 0, 10u, 0, width, pad);
            break;
        }
        case 'u':
        case 'x':
        case 'X': {
            unsigned long long v = size_t_arg ? (unsigned long long)va_arg(ap, size_t) :
                                   lng >= 2 ? va_arg(ap, unsigned long long) :
                                   lng == 1 ? (unsigned long long)va_arg(ap, unsigned long) :
                                   (unsigned long long)va_arg(ap, unsigned int);
            lgs_fmt_num(&b, v, 0, *p == 'u' ? 10u : 16u, *p == 'X', width, pad);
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
                lgs_fmt_pad(&b, ' ', width - n);
            }
            while (*s != '\0') {
                lgs_fmt_put(&b, *s++);
            }
            break;
        }
        case 'c':
            lgs_fmt_put(&b, (char)va_arg(ap, int));
            break;
        case '%':
            lgs_fmt_put(&b, '%');
            break;
        default:
            /* unsupported conversion: emit it literally so the mistake is visible */
            lgs_fmt_put(&b, '%');
            if (*p == '\0') {
                p--;
            } else {
                lgs_fmt_put(&b, *p);
            }
            break;
        }
    }
    if (cap > 0u) {
        out[b.len < cap ? b.len : cap - 1u] = '\0';
    }
    return (int)b.len;
}

int lgs_snprintf(char *out, size_t cap, const char *fmt, ...)
{
    va_list ap;
    int n;

    va_start(ap, fmt);
    n = lgs_vsnprintf(out, cap, fmt, ap);
    va_end(ap);
    return n;
}
