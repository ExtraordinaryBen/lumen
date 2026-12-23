#ifndef LM_CLOCK_H
#define LM_CLOCK_H

#include <stdint.h>

#include "lm_platform.h"

/* What the time zone comes to at a time, in minutes east of UTC: its winter offset, and summer time's while its rule
 * says so and it's kept. The change is reckoned in the year's own local time, either side of the equator. */
int lm_zone_offset_at(const lm_time_zone *zone, int64_t unix_seconds);

/* Why a zone can't be one the consoles store, or NULL when it can. */
const char *lm_zone_wrong(const lm_time_zone *zone);

#endif
