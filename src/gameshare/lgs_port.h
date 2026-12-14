#ifndef LGS_PORT_H
#define LGS_PORT_H

#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>

/* Memory and formatting for Game Share's node. It formats with its own lgs_vsnprintf, a
 * small subset that behaves the same on the console and on a PC. */

#include <stdlib.h>
#define lgs_malloc malloc
#define lgs_calloc calloc
#define lgs_realloc realloc
#define lgs_free free

/* snprintf subset: %s %c %d %u %x %X with l, ll and z modifiers, '0' flag, a width, and
 * %%. Always NUL-terminates when cap > 0 and returns the length the full output needs. */
int lgs_vsnprintf(char *out, size_t cap, const char *fmt, va_list ap);
int lgs_snprintf(char *out, size_t cap, const char *fmt, ...)
    __attribute__((format(printf, 3, 4)));

#endif
