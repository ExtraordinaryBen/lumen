#ifndef LM_SYSTEM_H
#define LM_SYSTEM_H

/* The System page (Settings > System): Lumen's version, the console's kernel, memory, temperatures where the SMC can
 * be read, the network, the disc drive, each drive's free space, Lumen's folder and database, and the game folders. */

struct lm_app;
struct lm_page;
struct lm_item;

void lm_system_open(struct lm_app *app);
/* The count of game folders on the System and Settings pages, after they change. */
void lm_system_refresh(struct lm_app *app);
/* An item of the System page chosen: 1 when it was its. */
int lm_system_activate(struct lm_app *app, struct lm_page *page, const struct lm_item *item);

#endif
