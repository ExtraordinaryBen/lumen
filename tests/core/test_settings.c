#include <stdio.h>
#include <string.h>

#include "lm_settings.h"

static int failures;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)

int main(void)
{
	int settings[LM_SETTING_COUNT];
	lm_settings_init(settings);
	CHECK(settings[LM_SET_GAMES_VIEW] == 0);
	CHECK(strcmp(lm_settings_value(settings, "games_view"), "list") == 0);
	CHECK(strcmp(lm_settings_value(settings, "clock"), "24h") == 0);
	CHECK(lm_settings_value(settings, "nope") == NULL);

	CHECK(lm_settings_read(settings, "clock", "12h") == 1);
	CHECK(strcmp(lm_settings_value(settings, "clock"), "12h") == 0);

	CHECK(lm_settings_read(settings, "main_screen", "arcade") == 1);
	CHECK(strcmp(lm_settings_value(settings, "main_screen"), "arcade") == 0);

	CHECK(lm_settings_read(settings, "unknown", "x") == 0);

	CHECK(lm_settings_read(settings, "games_view", "bogus") == 1);
	CHECK(strcmp(lm_settings_value(settings, "games_view"), "list") == 0);

	printf(failures ? "%d FAILED\n" : "all settings tests passed\n", failures);
	return failures != 0;
}
