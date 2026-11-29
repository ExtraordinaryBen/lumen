#ifndef LM_EDITOR_H
#define LM_EDITOR_H

#include "lm_app.h"

/* The text editor: a text file as a list of its lines. A edits a line through the on-screen keyboard, Y offers
 * inserting a line above or below it or deleting it, X saves, and B closes, asking first when there are changes. The
 * file's line endings, LF or CRLF, and whether it ends in one, are kept. */

enum {
	/* The biggest file it opens. */
	LM_EDITOR_MAX_BYTES = 256 * 1024,
	/* The longest line it edits, which the keyboard has to hold. */
	LM_EDITOR_LINE_BYTES = 1000,
};

/* Opens path in the editor; a notification says why when it can't. */
void lm_editor_open(lm_app *app, const char *path);
/* An item of the editor's pages chosen: 1 when it was one of theirs. */
int lm_editor_activate(lm_app *app, lm_page *page, const lm_item *item);
/* X, Y and B on the editor's page: 1 when it was theirs. */
int lm_editor_save_key(lm_app *app, lm_page *page);
int lm_editor_line_actions(lm_app *app, lm_page *page);
int lm_editor_back(lm_app *app, lm_page *page);
void lm_editor_free(lm_app *app);

#endif
