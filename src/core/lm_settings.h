#ifndef LM_SETTINGS_H
#define LM_SETTINGS_H

#include <stddef.h>

/* Lumen's settings: each a choice among a few values, set on the Settings page and kept in lumen.ini as
 * "<key> = <value>". A setting lumen.ini hasn't, or has with a value it doesn't know, is its default. */

typedef enum lm_setting_id {
	/* How the games page starts: "list" or "covers". */
	LM_SET_GAMES_VIEW,
	/* "24h" or "12h". */
	LM_SET_CLOCK,
	/* Whether the games are scanned at each start rather than taken from lumen.db: "no" or "yes". */
	LM_SET_SCAN_AT_START,
	/* Game Share, sharing and downloading games with the LAN's other consoles while Lumen runs: "off" or "on". */
	LM_SET_GAMESHARE,
	/* Covers and names fetched online by the bundled plugins (covers, cdinfo): "yes" or "no". */
	LM_SET_ONLINE,
	/* What the main screen starts on: "favorites" (every game while there are none), "all", or every game of one kind
	 * on this console: "god", "arcade", "xbox" or "folder". */
	LM_SET_MAIN_SCREEN,
	LM_SETTING_COUNT,
} lm_setting_id;

struct lm_app;
struct lm_page;
struct lm_item;

/* A setting's value as lumen.ini has it ("yes"), by its key; NULL for a key that isn't one. */
const char *lm_settings_value(const int settings[LM_SETTING_COUNT], const char *key);
/* The settings at their defaults. */
void lm_settings_init(int settings[LM_SETTING_COUNT]);
/* A lumen.ini line's key and value: 1 when key is a setting's, set from value. */
int lm_settings_read(int settings[LM_SETTING_COUNT], const char *key, const char *value);
/* The Settings page, which Start opens from the games: the plugins' entries, Files, Plugins, System, scanning the
 * games and their folders, the settings themselves, Theme, Music, and Exit. */
void lm_settings_open(struct lm_app *app);
/* The Settings page filled again, if it's open, after the plugins' entries or the counts on it change. */
void lm_settings_refresh(struct lm_app *app);
/* An item of the Settings page chosen: 1 when it was one of its. */
int lm_settings_activate(struct lm_app *app, struct lm_page *page, const struct lm_item *item);

#endif
