#include "lm_clock.h"

#include <string.h>

/* Days since 1970 of a date, and the year of a day (Howard Hinnant's days_from_civil and civil_from_days). */
static int64_t days_of(int64_t year, int month, int day)
{
	year -= month <= 2;
	const int64_t era = (year >= 0 ? year : year - 399) / 400;
	const int64_t yoe = year - era * 400;
	const int64_t doy = (153 * (month + (month > 2 ? -3 : 9)) + 2) / 5 + day - 1;
	return era * 146097 + yoe * 365 + yoe / 4 - yoe / 100 + doy - 719468;
}

static int64_t year_of(int64_t days)
{
	const int64_t z = days + 719468;
	const int64_t era = (z >= 0 ? z : z - 146096) / 146097;
	const int64_t doe = z - era * 146097;
	const int64_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
	const int64_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
	return yoe + era * 400 + (doy >= 306);
}

/* When the rule falls in a year, in seconds of local time since 1970. */
static int64_t rule_at(const lm_zone_rule *rule, int64_t year)
{
	const int64_t first = days_of(year, rule->month, 1);
	const int64_t next = rule->month == 12 ? days_of(year + 1, 1, 1) : days_of(year, rule->month + 1, 1);
	/* 1970-01-01 was a Thursday, day 4. */
	const int first_day = (int)(((first + 4) % 7 + 7) % 7);
	int64_t day = first + (rule->day - first_day + 7) % 7 + (rule->week - 1) * 7;
	while (day >= next)
		day -= 7;
	return day * 86400 + rule->hour * 3600;
}

int lm_zone_offset_at(const lm_time_zone *zone, int64_t unix_seconds)
{
	if (!zone->summer_on || zone->summer_starts.month == 0 || zone->summer_ends.month == 0)
		return zone->offset;
	const int64_t winter = unix_seconds + zone->offset * 60;
	const int64_t year = year_of((winter >= 0 ? winter : winter - 86399) / 86400);
	const int64_t starts = rule_at(&zone->summer_starts, year);
	/* It ends by the summer clock. */
	const int64_t ends = rule_at(&zone->summer_ends, year) - zone->summer_shift * 60;
	const int summer = starts < ends ? winter >= starts && winter < ends : winter >= starts || winter < ends;
	return zone->offset + (summer ? zone->summer_shift : 0);
}

static int rule_wrong(const lm_zone_rule *rule)
{
	return rule->month < 1 || rule->month > 12 || rule->week < 1 || rule->week > 5 || rule->day > 6 || rule->hour > 23;
}

const char *lm_zone_wrong(const lm_time_zone *zone)
{
	if (zone->offset < -12 * 60 || zone->offset > 14 * 60)
		return "its offset isn't between -720 and 840 minutes";
	if (zone->name[0] == '\0' || strlen(zone->name) > 4 || strlen(zone->summer_name) > 4)
		return "its names aren't 1 to 4 characters";
	if (zone->summer_starts.month == 0 && zone->summer_ends.month == 0)
		return NULL;
	if (rule_wrong(&zone->summer_starts) || rule_wrong(&zone->summer_ends) ||
		zone->summer_starts.month == zone->summer_ends.month)
		return "its summer time's start and end aren't { month, week, day, hour } in different months";
	if (zone->summer_shift < 1 || zone->summer_shift > 120)
		return "its summer time adds other than 1 to 120 minutes";
	return NULL;
}
