#ifndef LM_FILES_H
#define LM_FILES_H

#include "lm_app.h"

/* The file manager (Files, in the Menu): the drives, then folders and their files. A opens what's selected (a folder, a
 * picture in the viewer, a text file in lm_editor.c), X marks, B goes up. Y has a menu for what's selected or marked, and
 * Start one for the folder, where what was copied or cut is pasted. Copying, moving and deleting run on a thread of their
 * own (lm_fileops.c), their progress in a dialog that can be put away, Files being closed too. */

void lm_files_open(lm_app *app);
/* Files, open at the folder path. */
void lm_files_open_at(lm_app *app, const char *path);
/* An item of its page chosen: 1 when it was one of its own. */
int lm_files_activate(lm_app *app, lm_page *page, const lm_item *item);
/* X, Y, Start and B on its page: 1 when it was its own. */
int lm_files_mark(lm_app *app, lm_page *page);
int lm_files_actions(lm_app *app, lm_page *page);
/* A path as a page's title has it: a long one without its middle. */
void lm_files_short_path(const char *path, char *out, size_t out_bytes);
/* Start's menu. */
int lm_files_menu(lm_app *app, lm_page *page);
int lm_files_back(lm_app *app, lm_page *page);
/* A copy, move or delete is running, so Lumen mustn't end. */
int lm_files_busy(const lm_app *app);
/* Once a frame: a copy, move or delete's progress shown, and the files page filled again when it's done. */
void lm_files_frame(lm_app *app);
/* The files page filled again, as after a file was saved. */
void lm_files_refresh(lm_app *app);
void lm_files_free(lm_app *app);

#endif
