#ifndef LM_FILES_H
#define LM_FILES_H

#include "lm_app.h"

/* The file manager (Files, in Settings): the drives, then folders and their files. A opens a folder or offers a
 * file's actions, Y offers the actions for what's selected or marked, X marks, B goes up. Copy and Move put files on
 * a clipboard that "Paste here" empties into the folder open; copying, moving and deleting run on a thread of their
 * own (lm_fileops.c) behind a page showing how far they've got, B cancelling. Text files open in the editor
 * (lm_editor.c). */

void lm_files_open(lm_app *app);
/* Files, open at the folder path. */
void lm_files_open_at(lm_app *app, const char *path);
/* An item of these pages chosen: 1 when it was one of theirs. */
int lm_files_activate(lm_app *app, lm_page *page, const lm_item *item);
/* X, Y and B on these pages: 1 when it was theirs. */
int lm_files_mark(lm_app *app, lm_page *page);
int lm_files_actions(lm_app *app, lm_page *page);
int lm_files_back(lm_app *app, lm_page *page);
/* Once a frame: a copy, move or delete's progress shown, and the files page filled again when it's done. */
void lm_files_frame(lm_app *app);
/* The files page filled again, as after a file was saved. */
void lm_files_refresh(lm_app *app);
void lm_files_free(lm_app *app);

#endif
