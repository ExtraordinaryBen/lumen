#ifndef LM_DIALOG_H
#define LM_DIALOG_H

#include <stdint.h>

/* The dialog: a box over the page with a title, words, perhaps a picture and a progress bar, and one to four buttons;
 * or a menu, whose buttons are a column of up to LM_DIALOG_OPTIONS. While it's open the buttons go to it: left and right
 * choose (up and down in a menu), A presses, B is no answer. There's one at a time, Lumen's own, whose done is told the
 * answer, or a plugin's (lumen.dialog), told through lm_lua_dialog. docs/HIG.md says when to use which, and how. */

struct lm_app;

enum {
	LM_DIALOG_BUTTONS = 4,
	/* A menu's. */
	LM_DIALOG_OPTIONS = 12,
	LM_DIALOG_TEXT_BYTES = 1536,
	LM_DIALOG_BUTTON_BYTES = 48,
	/* A bar's full length. */
	LM_DIALOG_FULL = 1000,
};

/* Told the answer once the dialog has closed, so it can open another: the button's place, from 1, or 0 for B; arg as
 * lm_dialog_ask was given it. */
typedef void (*lm_dialog_done)(struct lm_app *app, int answer, int arg);

typedef struct lm_dialog {
	/* 0 while none is open. */
	int id;
	char title[128];
	char text[LM_DIALOG_TEXT_BYTES];
	/* An image file by full path, "" for none. */
	char picture[512];
	/* The bar, 0 to LM_DIALOG_FULL; -1 for none. */
	int progress;
	/* What's beside the bar: "3.1 MB of 21 MB". */
	char status[128];
	char buttons[LM_DIALOG_OPTIONS][LM_DIALOG_BUTTON_BYTES];
	/* The buttons are a menu, one under another. */
	int menu;
	/* What B does, for the hints: "cancel" unless said otherwise. */
	char back[16];
	/* Lumen's own dialog's; NULL for a plugin's. */
	lm_dialog_done done;
	int arg;
	int button_count;
	int selected;
	/* Presses of down, less those of up, since the UI last looked: it scrolls words that don't fit, and puts it to 0. */
	int scroll;
	/* Goes up with every change, for the UI. */
	uint32_t version;
} lm_dialog;

/* Opens an empty dialog, with an OK button, to be filled in: its id, or 0 when one is open already. */
int lm_dialog_open(struct lm_app *app);
/* Opens one of Lumen's own, with its buttons and the one selected (from 0): its id, or 0 when one is open already, and then
 * done is never called. */
int lm_dialog_ask(struct lm_app *app, const char *title, const char *text, const char *const *buttons, int count,
	int selected, lm_dialog_done done, int arg);
/* The same as a menu, without words: up to LM_DIALOG_OPTIONS options. */
int lm_dialog_menu(struct lm_app *app, const char *title, const char *const *options, int count, int selected,
	lm_dialog_done done, int arg);
/* The dialog, when id is the one open, else NULL. Whoever changes it raises its version. */
lm_dialog *lm_dialog_find(struct lm_app *app, int id);
/* Puts it away without an answer, when id is the one open. */
void lm_dialog_close(struct lm_app *app, int id);
/* The buttons pressed while it's open. */
void lm_dialog_press(struct lm_app *app, uint32_t pressed);

#endif
