#include "lm_dialog.h"

#include <stdio.h>
#include <string.h>

#include "lm_app.h"
#include "lm_lua.h"

int lm_dialog_open(lm_app *app)
{
	/* Ids never come again, so an old handle can't touch a new dialog. */
	static int next_id = 1;
	lm_dialog *dialog = &app->dialog;
	if (dialog->id)
		return 0;
	const uint32_t version = dialog->version;
	memset(dialog, 0, sizeof *dialog);
	dialog->id = next_id++;
	dialog->progress = -1;
	dialog->button_count = 1;
	snprintf(dialog->buttons[0], sizeof dialog->buttons[0], "OK");
	snprintf(dialog->back, sizeof dialog->back, "cancel");
	dialog->version = version + 1;
	return dialog->id;
}

static int ask(lm_app *app, const char *title, const char *text, const char *const *buttons, int count, int selected,
	lm_dialog_done done, int arg, int menu)
{
	const int id = lm_dialog_open(app);
	if (id == 0)
		return 0;
	lm_dialog *dialog = &app->dialog;
	const int most = menu ? LM_DIALOG_OPTIONS : LM_DIALOG_BUTTONS;
	snprintf(dialog->title, sizeof dialog->title, "%s", title);
	snprintf(dialog->text, sizeof dialog->text, "%s", text);
	dialog->button_count = count < most ? count : most;
	for (int i = 0; i < dialog->button_count; i++)
		snprintf(dialog->buttons[i], sizeof dialog->buttons[i], "%s", buttons[i]);
	dialog->selected = selected;
	dialog->menu = menu;
	dialog->done = done;
	dialog->arg = arg;
	return id;
}

int lm_dialog_ask(lm_app *app, const char *title, const char *text, const char *const *buttons, int count, int selected,
	lm_dialog_done done, int arg)
{
	return ask(app, title, text, buttons, count, selected, done, arg, 0);
}

int lm_dialog_menu(lm_app *app, const char *title, const char *const *options, int count, int selected,
	lm_dialog_done done, int arg)
{
	return ask(app, title, "", options, count, selected, done, arg, 1);
}

lm_dialog *lm_dialog_find(lm_app *app, int id)
{
	return id && app->dialog.id == id ? &app->dialog : NULL;
}

void lm_dialog_close(lm_app *app, int id)
{
	lm_dialog *dialog = lm_dialog_find(app, id);
	if (dialog) {
		dialog->id = 0;
		dialog->version++;
	}
}

/* Closed with answer: 1 for the first button, 0 for none. */
static void answered(lm_app *app, int answer)
{
	const int id = app->dialog.id, arg = app->dialog.arg;
	const lm_dialog_done done = app->dialog.done;
	lm_dialog_close(app, id);
	if (done)
		done(app, answer, arg);
	else if (app->lua)
		lm_lua_dialog(app->lua, id, answer);
}

void lm_dialog_press(lm_app *app, uint32_t pressed)
{
	lm_dialog *dialog = &app->dialog;
	const int across = ((pressed & LM_IN_RIGHT) != 0) - ((pressed & LM_IN_LEFT) != 0);
	const int down = ((pressed & LM_IN_DOWN) != 0) - ((pressed & LM_IN_UP) != 0);
	const int step = dialog->menu ? down : across;
	if (!dialog->menu)
		dialog->scroll += down;
	int to = dialog->selected + step;
	/* A menu goes round at its ends, as a list does. */
	if (dialog->menu)
		to = (to + dialog->button_count) % dialog->button_count;
	if (step && to >= 0 && to < dialog->button_count) {
		dialog->selected = to;
		dialog->version++;
	}
	if (pressed & LM_IN_A)
		answered(app, dialog->selected + 1);
	else if (pressed & LM_IN_B)
		answered(app, 0);
}
