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
	/* The FTP server (docs/FTP.md), for copying files to and from the console's drives over the LAN: "off" or "on". */
	LM_SET_FTP,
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
/* The Menu, which Start opens from the games: an area a row (Games, Music, Game Share, Files, Plugins, Settings,
 * System), then Exit. Games, Game Share, Plugins and Settings are pages of their own here, each with its settings and
 * the plugins' entries for it (lumen.menu's area); Music, Files and System are their own modules' pages. */
void lm_settings_open(struct lm_app *app);
/* The Menu and its areas' pages filled again, those open, after the plugins' entries, a setting or a count changes. */
void lm_settings_refresh(struct lm_app *app);
/* The plugins' menu entries for an area (an lm_area), added to page; how many. */
size_t lm_settings_add_entries(struct lm_app *app, struct lm_page *page, int area);
/* Once a frame: the FTP server's row on the Settings page brought up to date, and a notification for each login. */
void lm_settings_poll(struct lm_app *app);
/* An item of these pages chosen: 1 when it was one of theirs. */
int lm_settings_activate(struct lm_app *app, struct lm_page *page, const struct lm_item *item);

#endif
