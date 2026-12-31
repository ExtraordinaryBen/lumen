#ifndef LM_FOLDERS_H
#define LM_FOLDERS_H

#include "lm_app.h"

/* Folders on screen: the Game folders page (Menu > Games > Game folders) and the Music folders page (Music > Music
 * folders), a folder browser that adds to them, any number at once, and lumen.ini rewritten with them, then the games,
 * or the albums, looked for again. Other kinds, such as emulators' folders, can have folders of their own the same way. */

/* The Game folders page. */
void lm_folders_open(lm_app *app);
/* The Music folders page. */
void lm_folders_open_music(lm_app *app);
/* An item of these pages chosen: 1 when it was one of theirs. */
int lm_folders_activate(lm_app *app, lm_page *page, const lm_item *item);
/* X in the browser: marks or unmarks the selected folder. */
void lm_folders_mark(lm_app *app, lm_page *page);
/* Start in the browser: a menu to add the folder open, or those marked. 1 when it was the browser's. */
int lm_folders_menu(lm_app *app, lm_page *page);
/* B in the browser: up a folder, or the browser closed at the drives. 1 when it was the browser's. */
int lm_folders_back(lm_app *app, lm_page *page);
void lm_folders_free(lm_app *app);

#endif
