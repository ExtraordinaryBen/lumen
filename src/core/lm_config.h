#ifndef LM_CONFIG_H
#define LM_CONFIG_H

#include <stddef.h>

/* Writing lumen.ini: a key's lines replaced, every other line, comments included, left as it was. */

/* base/lumen.ini written again with key's lines in place of the first of them and the rest of them gone: one
 * "key = value" line per value, or "key =" alone for none. A key it hasn't yet goes at the end, under comment when
 * there is one. Written beside it, then renamed over it. 0 on success. */
int lm_config_write(const char *base, const char *key, const char *const *values, size_t count, const char *comment);

#endif
