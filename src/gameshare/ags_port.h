#ifndef AGS_PORT_H
#define AGS_PORT_H

#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>

/* Memory and formatting for Game Share's node. It formats with its own ags_vsnprintf, a
 * small subset that behaves the same on the console and on a PC. */

#include <stdlib.h>
#define ags_malloc malloc
#define ags_calloc calloc
#define ags_realloc realloc
#define ags_free free

/* snprintf subset: %s %c %d %u %x %X with l, ll and z modifiers, '0' flag, a width, and
 * %%. Always NUL-terminates when cap > 0 and returns the length the full output needs. */
int ags_vsnprintf(char *out, size_t cap, const char *fmt, va_list ap);
int ags_snprintf(char *out, size_t cap, const char *fmt, ...)
    __attribute__((format(printf, 3, 4)));

#endif
