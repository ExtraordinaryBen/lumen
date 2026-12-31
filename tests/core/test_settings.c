#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "lm_app.h"
#include "lm_platform.h"
#include "lm_settings.h"

/* As on the original Xbox, whose main screen has fewer kinds of game to show. */
const char lm_platform_name[] = "xbox";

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

	/* A on "Main screen shows" goes between the favorites and every game, and out of a kind lumen.ini names. */
	lm_app *app = calloc(1, sizeof *app);
	lm_item item = { 0 };
	item.action = LM_ACT_SETTING;
	item.arg = LM_SET_MAIN_SCREEN;
	CHECK(app && lm_settings_activate(app, NULL, &item) == 1 && app->settings[LM_SET_MAIN_SCREEN] == 1);
	CHECK(app && lm_settings_activate(app, NULL, &item) == 1 && app->settings[LM_SET_MAIN_SCREEN] == 0);
	if (app)
		app->settings[LM_SET_MAIN_SCREEN] = 5;
	CHECK(app && lm_settings_activate(app, NULL, &item) == 1 && app->settings[LM_SET_MAIN_SCREEN] < 2);
	free(app);

	printf(failures ? "%d FAILED\n" : "all settings tests passed\n", failures);
	return failures != 0;
}
