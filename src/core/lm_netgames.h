#ifndef LM_NETGAMES_H
#define LM_NETGAMES_H

#include <stddef.h>

/* Game Share on the main screen: the download, as a row or card on the games, in the header and on its own page; and
 * On the network, the category of the games other consoles share, each with a page to download it from. Game Share's
 * node itself is lm_gameshare.c's. */

struct lm_app;
struct lm_page;
struct lm_item;
struct lm_download;

/* The download's row, on a games page. */
void lm_netgames_add_download(struct lm_app *app, struct lm_page *page);
/* The games page as On the network. */
void lm_netgames_fill(struct lm_app *app, struct lm_page *page);
/* Game Share looked at again, each frame: the download and the games on the network, the pages showing them filled
 * again when they change, a finished download scanned in, and covers other consoles sent. */
void lm_netgames_poll(struct lm_app *app);
/* Game Share's downloads still to do kept in lumen.db, for its next start to carry on with. */
void lm_netgames_keep_downloads(struct lm_app *app, const struct lm_download *downloads, size_t count);
/* An item of the download's or a network game's chosen: 1 when it was one of theirs. */
int lm_netgames_activate(struct lm_app *app, struct lm_page *page, const struct lm_item *item);

#endif
