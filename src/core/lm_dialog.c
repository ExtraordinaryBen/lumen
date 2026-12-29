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
	dialog->version = version + 1;
	return dialog->id;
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
	const int id = app->dialog.id;
	lm_dialog_close(app, id);
	if (app->lua)
		lm_lua_dialog(app->lua, id, answer);
}

void lm_dialog_press(lm_app *app, uint32_t pressed)
{
	lm_dialog *dialog = &app->dialog;
	const int step = ((pressed & LM_IN_RIGHT) != 0) - ((pressed & LM_IN_LEFT) != 0);
	if (pressed & (LM_IN_UP | LM_IN_DOWN))
		dialog->scroll += pressed & LM_IN_DOWN ? 1 : -1;
	const int to = dialog->selected + step;
	if (step && to >= 0 && to < dialog->button_count) {
		dialog->selected = to;
		dialog->version++;
	}
	if (pressed & LM_IN_A)
		answered(app, dialog->selected + 1);
	else if (pressed & LM_IN_B)
		answered(app, 0);
}
