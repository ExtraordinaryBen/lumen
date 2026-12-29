#ifndef LM_DIALOG_H
#define LM_DIALOG_H

#include <stdint.h>

/* The dialog: a box over the page with a title, words, perhaps a picture and a progress bar, and one to four buttons.
 * While it's open the buttons go to it: left and right choose, A presses, B is no answer. There's one at a time, a
 * plugin's (lumen.dialog), which is told the answer (lm_lua_dialog). */

struct lm_app;

enum {
	LM_DIALOG_BUTTONS = 4,
	LM_DIALOG_TEXT_BYTES = 1536,
	LM_DIALOG_BUTTON_BYTES = 48,
	/* A bar's full length. */
	LM_DIALOG_FULL = 1000,
};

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
	char buttons[LM_DIALOG_BUTTONS][LM_DIALOG_BUTTON_BYTES];
	int button_count;
	int selected;
	/* Presses of down, less those of up, since the UI last looked: it scrolls words that don't fit, and puts it to 0. */
	int scroll;
	/* Goes up with every change, for the UI. */
	uint32_t version;
} lm_dialog;

/* Opens an empty dialog, with an OK button, to be filled in: its id, or 0 when one is open already. */
int lm_dialog_open(struct lm_app *app);
/* The dialog, when id is the one open, else NULL. Whoever changes it raises its version. */
lm_dialog *lm_dialog_find(struct lm_app *app, int id);
/* Puts it away without an answer, when id is the one open. */
void lm_dialog_close(struct lm_app *app, int id);
/* The buttons pressed while it's open. */
void lm_dialog_press(struct lm_app *app, uint32_t pressed);

#endif
