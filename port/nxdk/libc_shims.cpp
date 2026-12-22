// Replacements for libc functions that nxdk leaves unimplemented or incomplete. MIT licensed.
// Besides the string-to-number functions below, nxdk's pdclib has assert(0) stubs for much of <math.h> (lround, lrint,
// log2, exp2, scalbn, cbrt, fma ...); the ones UI code reaches are replaced here with the same results.
// nxdk's strtod/strtof/strtold are `assert(0)` stubs (lib/xboxrt/libc_extensions/stdlib_ext_.c) and
// its sscanf has no %f. RmlUi parses every number in RCSS through these.
// The Xbox link uses -force:multiple so these win over the nxdk definitions.
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <math.h>

static bool is_space(char c) { return c == ' ' || (c >= '\t' && c <= '\r'); }
static bool is_digit(char c) { return c >= '0' && c <= '9'; }

// Decimal strings only (sign, digits, fraction, exponent); no hex, inf or nan.
// Accurate to a few ulp, which is plenty for layout values.
extern "C" double strtod(const char* s, char** end)
{
    const char* p = s;
    while (is_space(*p)) p++;
    bool neg = false;
    if (*p == '-') { neg = true; p++; }
    else if (*p == '+') p++;

    double v = 0;
    int digits = 0, exp10 = 0;
    for (; is_digit(*p); p++, digits++) v = v * 10 + (*p - '0');
    if (*p == '.') {
        for (p++; is_digit(*p); p++, digits++, exp10--) v = v * 10 + (*p - '0');
    }
    if (!digits) {
        if (end) *end = (char*)s;
        return 0;
    }
    if (*p == 'e' || *p == 'E') {
        const char* q = p + 1;
        bool eneg = false;
        if (*q == '-') { eneg = true; q++; }
        else if (*q == '+') q++;
        if (is_digit(*q)) {
            int e = 0;
            for (; is_digit(*q); q++) if (e < 10000) e = e * 10 + (*q - '0');
            exp10 += eneg ? -e : e;
            p = q;
        }
    }
    double scale = 1, base = 10;
    for (int n = exp10 < 0 ? -exp10 : exp10; n; n >>= 1, base *= base)
        if (n & 1) scale *= base;
    v = exp10 < 0 ? v / scale : v * scale;
    if (end) *end = (char*)p;
    return neg ? -v : v;
}

extern "C" float strtof(const char* s, char** end) { return (float)strtod(s, end); }
extern "C" long double strtold(const char* s, char** end) { return strtod(s, end); }
extern "C" double atof(const char* s) { return strtod(s, nullptr); }


// Minimal scanf: whitespace and literal matching, %% %n %d %i %u %x %f %e %g %s %c %[set],
// with h/l/ll length modifiers and * suppression. Field widths apply to %s, %c and %[ only.
// Returns EOF if the input ends before the first conversion, as the C standard requires.
extern "C" int vsscanf(const char* str, const char* fmt, va_list ap)
{
    const char* s = str;
    int assigned = 0;
    for (const char* f = fmt; *f;) {
        if (is_space(*f)) {
            while (is_space(*s)) s++;
            f++;
            continue;
        }
        if (*f != '%') {
            if (*s != *f) break;
            s++, f++;
            continue;
        }
        f++;
        if (*f == '%') {
            if (*s != '%') break;
            s++, f++;
            continue;
        }
        bool suppress = false;
        if (*f == '*') suppress = true, f++;
        int width = 0;
        while (is_digit(*f)) width = width * 10 + (*f++ - '0');
        int longs = 0;
        bool is_short = false;
        for (;; f++) {
            if (*f == 'l' || *f == 'L' || *f == 'j' || *f == 'z' || *f == 't') longs++;
            else if (*f == 'h') is_short = true;
            else break;
        }
        const char c = *f++;
        if (!c) break;
        if (c == 'n') {
            if (!suppress) *va_arg(ap, int*) = (int)(s - str);
            continue;
        }
        if (c != 'c' && c != '[') while (is_space(*s)) s++;
        if (!*s) return assigned ? assigned : EOF;

        char* end = nullptr;
        switch (c) {
        case 'd': case 'i': case 'u': case 'x': case 'X': case 'o': {
            const int base = c == 'x' || c == 'X' ? 16 : c == 'o' ? 8 : c == 'i' ? 0 : 10;
            const bool sign = c == 'd' || c == 'i';
            long long sv = 0;
            unsigned long long uv = 0;
            if (sign) sv = strtoll(s, &end, base);
            else uv = strtoull(s, &end, base);
            if (end == s) return assigned;
            if (!suppress) {
                if (longs >= 2) { if (sign) *va_arg(ap, long long*) = sv; else *va_arg(ap, unsigned long long*) = uv; }
                else if (longs == 1) { if (sign) *va_arg(ap, long*) = (long)sv; else *va_arg(ap, unsigned long*) = (unsigned long)uv; }
                else if (is_short) { if (sign) *va_arg(ap, short*) = (short)sv; else *va_arg(ap, unsigned short*) = (unsigned short)uv; }
                else { if (sign) *va_arg(ap, int*) = (int)sv; else *va_arg(ap, unsigned*) = (unsigned)uv; }
                assigned++;
            }
            s = end;
            break;
        }
        case 'f': case 'e': case 'E': case 'g': case 'G': {
            const double v = strtod(s, &end);
            if (end == s) return assigned;
            if (!suppress) {
                if (longs) *va_arg(ap, double*) = v;
                else *va_arg(ap, float*) = (float)v;
                assigned++;
            }
            s = end;
            break;
        }
        case 's': {
            char* out = suppress ? nullptr : va_arg(ap, char*);
            int n = 0;
            while (*s && !is_space(*s) && (!width || n < width)) {
                if (out) out[n] = *s;
                s++, n++;
            }
            if (!n) return assigned;
            if (out) { out[n] = 0; assigned++; }
            break;
        }
        case 'c': {
            char* out = suppress ? nullptr : va_arg(ap, char*);
            for (int n = width ? width : 1; n; n--) {
                if (!*s) return assigned;
                if (out) *out++ = *s;
                s++;
            }
            if (!suppress) assigned++;
            break;
        }
        case '[': {
            bool negate = false;
            if (*f == '^') negate = true, f++;
            const char* set = f;
            if (*f == ']') f++; // a leading ] is a literal member
            while (*f && *f != ']') f++;
            const char* set_end = f;
            if (*f == ']') f++;
            char* out = suppress ? nullptr : va_arg(ap, char*);
            int n = 0;
            while (*s && (!width || n < width)) {
                bool in = false;
                for (const char* p = set; p < set_end && !in; p++) {
                    if (p + 2 < set_end && p[1] == '-') { in = *s >= p[0] && *s <= p[2]; p += 2; }
                    else in = *s == *p;
                }
                if (in == negate) break;
                if (out) out[n] = *s;
                s++, n++;
            }
            if (!n) return assigned;
            if (out) { out[n] = 0; assigned++; }
            break;
        }
        default:
            return assigned;
        }
    }
    return assigned;
}

extern "C" int sscanf(const char* str, const char* fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    const int r = vsscanf(str, fmt, ap);
    va_end(ap);
    return r;
}

// ---- <math.h> ----
// Rounding to nearest, halves away from zero (lround) or to even (lrint, which follows the default rounding mode).
extern "C" long lround(double x) { return (long)(x < 0 ? ceil(x - 0.5) : floor(x + 0.5)); }
extern "C" long lroundf(float x) { return lround((double)x); }
extern "C" long long llround(double x) { return (long long)(x < 0 ? ceil(x - 0.5) : floor(x + 0.5)); }
extern "C" long long llroundf(float x) { return llround((double)x); }

static double round_even(double x)
{
    const double f = floor(x), d = x - f;
    if (d < 0.5) return f;
    if (d > 0.5) return f + 1;
    return fmod(f, 2.0) == 0.0 ? f : f + 1;
}
extern "C" long lrint(double x) { return (long)round_even(x); }
extern "C" long lrintf(float x) { return (long)round_even((double)x); }
extern "C" long long llrint(double x) { return (long long)round_even(x); }
extern "C" long long llrintf(float x) { return (long long)round_even((double)x); }

extern "C" double log2(double x) { return log(x) / 0.69314718055994530942; }
extern "C" float log2f(float x) { return (float)log2((double)x); }
extern "C" double exp2(double x) { return pow(2.0, x); }
extern "C" float exp2f(float x) { return (float)exp2((double)x); }
extern "C" double scalbn(double x, int n) { return ldexp(x, n); }
extern "C" float scalbnf(float x, int n) { return (float)ldexp((double)x, n); }
extern "C" double cbrt(double x) { return x < 0 ? -pow(-x, 1.0 / 3.0) : pow(x, 1.0 / 3.0); }
extern "C" float cbrtf(float x) { return (float)cbrt((double)x); }
extern "C" double fma(double x, double y, double z) { return x * y + z; }
extern "C" float fmaf(float x, float y, float z) { return (float)((double)x * y + z); }
extern "C" double fdim(double x, double y) { return x > y ? x - y : 0.0; }
extern "C" float fdimf(float x, float y) { return x > y ? x - y : 0.0f; }
