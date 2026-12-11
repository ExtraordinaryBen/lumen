#ifndef LM_GAMES_H
#define LM_GAMES_H

/* The games: the main screen, the favorites, every game or those of a category (LB and RB), as a list or covers, and
 * a game's page (Y); and the
 * library behind it, from lumen.db at start and scanned again in the background, with the game in the disc drive.
 * Game Share's part of the main screen, the download and On the network, is lm_netgames.c's. */

struct lm_app;
struct lm_page;
struct lm_disc_info;
struct lm_item;

/* lumen.db opened, and the games from it at once, scanned again in the background when the settings or the folders
 * say to; scanned before the games show when lumen.db has none. */
void lm_games_load(struct lm_app *app);
/* The background scan's games taken once it's done. */
void lm_games_poll(struct lm_app *app);
/* The games scanned again now, saved, shown and the plugins told; with a notification of how many when notify. */
void lm_games_scan(struct lm_app *app, int notify);
/* The library changed: every games page filled again, Game Share's names, and the Settings page's counts. */
void lm_games_changed(struct lm_app *app);
/* The games page filled for the category chosen, the game selected kept when it can be. */
void lm_games_fill(struct lm_app *app, struct lm_page *page);
/* The main screen set to what Settings' Main screen shows says: the favorites (every game while there are none), every
 * game, or every game of one kind on this console; with refill, every games page filled again, from its first game. */
void lm_games_start(struct lm_app *app, int refill);
/* What a category is called: a game kind's label, "Folder games", "On the network", "Favorites" or "All games". */
const char *lm_games_category_name(int category);
/* The buttons the games page takes, on it: LB and RB through the categories, X a favorite, Y a game's page. Returns
 * those it used (lm_input bits). */
int lm_games_press(struct lm_app *app, struct lm_page *page, unsigned pressed);
/* An item of a game's page chosen: 1 when it was one of its. */
int lm_games_activate(struct lm_app *app, struct lm_page *page, const struct lm_item *item);
/* What's in the disc drive changed: its game put in the library, or taken out, and a notification. */
void lm_games_disc_changed(struct lm_app *app, const struct lm_disc_info *info);

#endif
