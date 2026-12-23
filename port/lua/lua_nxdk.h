/* Force-included into Lua's own files on the original Xbox. os.date and os.time use port/nxdk/posix.c's conversions:
 * nxdk's gmtime and localtime give nonsense for today's dates, and its mktime only ever fails. */
#include <time.h>
#define l_gmtime(t, r) gmtime_r(t, r)
#define l_localtime(t, r) localtime_r(t, r)
#define mktime lm_mktime
