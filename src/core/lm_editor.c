#include "lm_editor.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "lm_files.h"
#include "lm_platform.h"

/* What a line's actions page offers, as its items' args. */
typedef enum lm_edit_action {
	EDIT_INSERT_ABOVE,
	EDIT_INSERT_BELOW,
	EDIT_DELETE,
} lm_edit_action;

typedef struct lm_editor {
	int page_id;
	char path[LM_PATH_BYTES];
	char **lines;
	size_t count;
	size_t capacity;
	/* As the file had them. */
	int crlf;
	int final_newline;
	int modified;
	/* The line a line's actions page is for. */
	size_t line;
} lm_editor;

static const char *name_of(const char *path)
{
	const char *slash = strrchr(path, lm_sep);
	return slash && slash[1] ? slash + 1 : path;
}

static void editor_free(lm_app *app)
{
	lm_editor *e = app->editor;
	if (e == NULL)
		return;
	for (size_t i = 0; i < e->count; i++)
		free(e->lines[i]);
	free(e->lines);
	free(e);
	app->editor = NULL;
}

/* A copy of text inserted as line at; 0 when it was. */
static int insert_line(lm_editor *e, size_t at, const char *text, size_t length)
{
	if (e->count == e->capacity) {
		const size_t capacity = e->capacity ? e->capacity * 2 : 64;
		char **more = realloc(e->lines, capacity * sizeof *more);
		if (more == NULL)
			return -1;
		e->lines = more;
		e->capacity = capacity;
	}
	char *copy = malloc(length + 1);
	if (copy == NULL)
		return -1;
	memcpy(copy, text, length);
	copy[length] = '\0';
	memmove(&e->lines[at + 1], &e->lines[at], (e->count - at) * sizeof *e->lines);
	e->lines[at] = copy;
	e->count++;
	return 0;
}

static void delete_line(lm_editor *e, size_t at)
{
	if (at >= e->count)
		return;
	free(e->lines[at]);
	memmove(&e->lines[at], &e->lines[at + 1], (e->count - at - 1) * sizeof *e->lines);
	e->count--;
}

/* A line as shown: tabs as four spaces, cut to fit. */
static void shown(const char *line, char *out, size_t out_bytes)
{
	size_t n = 0;
	for (const char *p = line; *p && n + 5 < out_bytes; p++) {
		if (*p == '\t') {
			memcpy(out + n, "    ", 4);
			n += 4;
		} else if ((unsigned char)*p >= 0x20) {
			out[n++] = *p;
		}
	}
	out[n] = '\0';
}

static void fill_editor(lm_editor *e, lm_page *page)
{
	const size_t keep = page->selected;
	lm_page_clear(page);
	snprintf(page->title, sizeof page->title, "%s%s", name_of(e->path), e->modified ? " *" : "");
	char text[LM_LABEL_BYTES], number[16];
	for (size_t i = 0; i < e->count; i++) {
		shown(e->lines[i], text, sizeof text);
		snprintf(number, sizeof number, "%u", (unsigned)(i + 1));
		lm_page_add(page, text, number, LM_ACT_EDIT_LINE, (int)i);
	}
	page->selected = keep < page->count ? keep : (page->count ? page->count - 1 : 0);
	snprintf(page->empty, sizeof page->empty, "An empty file. Y adds a line.");
	lm_page_changed(page);
}

static lm_page *editor_page(lm_app *app)
{
	return app->editor ? lm_app_find_page(app, app->editor->page_id) : NULL;
}

void lm_editor_open(lm_app *app, const char *path)
{
	FILE *file = fopen(path, "rb");
	if (file == NULL) {
		lm_app_notify(app, "Can't open it");
		return;
	}
	char *data = malloc(LM_EDITOR_MAX_BYTES + 1);
	const size_t got = data ? fread(data, 1, LM_EDITOR_MAX_BYTES + 1, file) : 0;
	fclose(file);
	if (data == NULL || got > LM_EDITOR_MAX_BYTES || memchr(data, 0, got)) {
		lm_app_notify(app, data == NULL ? "Out of memory" : got > LM_EDITOR_MAX_BYTES ? "Too big to edit here (256 KB at most)" : "Not a text file");
		free(data);
		return;
	}
	editor_free(app);
	lm_editor *e = calloc(1, sizeof *e);
	if (e == NULL) {
		free(data);
		return;
	}
	app->editor = e;
	snprintf(e->path, sizeof e->path, "%s", path);
	e->final_newline = got > 0 && data[got - 1] == '\n';
	size_t start = 0;
	for (size_t i = 0; i <= got; i++) {
		if (i < got && data[i] != '\n')
			continue;
		if (i == got && (start == got))
			break;
		size_t end = i;
		if (end > start && data[end - 1] == '\r') {
			end--;
			e->crlf = 1;
		}
		insert_line(e, e->count, data + start, end - start);
		start = i + 1;
	}
	free(data);
	lm_page *page = lm_app_push_page(app, name_of(path), 0);
	if (page == NULL) {
		editor_free(app);
		return;
	}
	page->kind = LM_PAGE_EDITOR;
	e->page_id = page->id;
	fill_editor(e, page);
	lm_log("editor: %s, %u lines", path, (unsigned)e->count);
}

/* Written beside the file, then renamed over it; 0 on success. */
static int save(lm_app *app)
{
	lm_editor *e = app->editor;
	char temp[LM_PATH_BYTES + 8];
	snprintf(temp, sizeof temp, "%s.new", e->path);
	FILE *out = fopen(temp, "wb");
	if (out == NULL) {
		lm_app_notify(app, "Can't write it here");
		return -1;
	}
	const char *eol = e->crlf ? "\r\n" : "\n";
	for (size_t i = 0; i < e->count; i++) {
		fputs(e->lines[i], out);
		if (i + 1 < e->count || e->final_newline)
			fputs(eol, out);
	}
	if (fclose(out) != 0) {
		remove(temp);
		lm_app_notify(app, "Couldn't save it");
		return -1;
	}
	/* FATX won't rename over a file. */
	remove(e->path);
	if (rename(temp, e->path) != 0) {
		lm_app_notify(app, "Couldn't save it");
		return -1;
	}
	e->modified = 0;
	lm_log("editor: %s saved, %u lines", e->path, (unsigned)e->count);
	lm_app_notify(app, "Saved");
	lm_files_refresh(app);
	return 0;
}

static void line_typed(lm_app *app, const char *text, int arg, const char *path)
{
	(void)path;
	lm_editor *e = app->editor;
	if (text == NULL || e == NULL || arg < 0 || (size_t)arg >= e->count)
		return;
	if (strcmp(e->lines[arg], text) == 0)
		return;
	char *copy = malloc(strlen(text) + 1);
	if (copy == NULL)
		return;
	strcpy(copy, text);
	free(e->lines[arg]);
	e->lines[arg] = copy;
	e->modified = 1;
	lm_page *page = editor_page(app);
	if (page)
		fill_editor(e, page);
}

/* A new line typed: arg is where it goes. */
static void new_line_typed(lm_app *app, const char *text, int arg, const char *path)
{
	(void)path;
	lm_editor *e = app->editor;
	if (text == NULL || e == NULL || arg < 0 || (size_t)arg > e->count)
		return;
	if (insert_line(e, (size_t)arg, text, strlen(text)) != 0)
		return;
	e->modified = 1;
	lm_page *page = editor_page(app);
	if (page) {
		page->selected = (size_t)arg;
		fill_editor(e, page);
	}
}

int lm_editor_activate(lm_app *app, lm_page *page, const lm_item *item)
{
	lm_editor *e = app->editor;
	switch (item->action) {
	case LM_ACT_EDIT_LINE: {
		if (e == NULL || item->arg < 0 || (size_t)item->arg >= e->count)
			return 1;
		if (strlen(e->lines[item->arg]) > LM_EDITOR_LINE_BYTES) {
			lm_app_notify(app, "That line is too long to edit here");
			return 1;
		}
		char title[32];
		snprintf(title, sizeof title, "Line %d", item->arg + 1);
		lm_app_ask_text(app, title, e->lines[item->arg], LM_EDITOR_LINE_BYTES + 1, line_typed, item->arg, NULL);
		return 1;
	}
	case LM_ACT_EDIT_DO: {
		lm_app_close_page(app, page->id);
		if (e == NULL)
			return 1;
		if (item->arg == EDIT_DELETE) {
			delete_line(e, e->line);
			e->modified = 1;
			lm_page *editor = editor_page(app);
			if (editor)
				fill_editor(e, editor);
		} else {
			const size_t at = item->arg == EDIT_INSERT_ABOVE ? e->line : (e->count ? e->line + 1 : 0);
			lm_app_ask_text(app, "New line", "", LM_EDITOR_LINE_BYTES + 1, new_line_typed, (int)at, NULL);
		}
		return 1;
	}
	case LM_ACT_EDIT_SAVE_CLOSE:
		lm_app_close_page(app, page->id);
		if (e && save(app) == 0) {
			lm_app_close_page(app, e->page_id);
			editor_free(app);
		}
		return 1;
	case LM_ACT_EDIT_DISCARD:
		lm_app_close_page(app, page->id);
		if (e) {
			lm_app_close_page(app, e->page_id);
			editor_free(app);
		}
		return 1;
	default:
		return 0;
	}
}

int lm_editor_save_key(lm_app *app, lm_page *page)
{
	if (page->kind != LM_PAGE_EDITOR || app->editor == NULL)
		return 0;
	if (save(app) == 0)
		fill_editor(app->editor, page);
	return 1;
}

int lm_editor_line_actions(lm_app *app, lm_page *page)
{
	lm_editor *e = app->editor;
	if (page->kind != LM_PAGE_EDITOR || e == NULL)
		return 0;
	e->line = page->count ? page->selected : 0;
	char title[LM_TITLE_BYTES];
	snprintf(title, sizeof title, e->count ? "Line %u" : "Empty file", (unsigned)(e->line + 1));
	lm_page *menu = lm_app_push_page(app, title, 0);
	if (menu == NULL)
		return 1;
	if (e->count) {
		lm_page_add(menu, "Insert a line above", "", LM_ACT_EDIT_DO, EDIT_INSERT_ABOVE);
		lm_page_add(menu, "Insert a line below", "", LM_ACT_EDIT_DO, EDIT_INSERT_BELOW);
		lm_page_add(menu, "Delete this line", "", LM_ACT_EDIT_DO, EDIT_DELETE);
	} else {
		lm_page_add(menu, "Add a line", "", LM_ACT_EDIT_DO, EDIT_INSERT_BELOW);
	}
	return 1;
}

int lm_editor_back(lm_app *app, lm_page *page)
{
	lm_editor *e = app->editor;
	if (page->kind != LM_PAGE_EDITOR || e == NULL)
		return 0;
	if (!e->modified) {
		lm_app_close_page(app, page->id);
		editor_free(app);
		return 1;
	}
	char label[LM_LABEL_BYTES];
	snprintf(label, sizeof label, "Save %s", name_of(e->path));
	lm_page *ask = lm_app_push_page(app, "Unsaved changes", 0);
	if (ask == NULL)
		return 1;
	lm_page_add(ask, label, "", LM_ACT_EDIT_SAVE_CLOSE, 0);
	lm_page_add(ask, "Close without saving", "", LM_ACT_EDIT_DISCARD, 0);
	lm_page_add(ask, "Keep editing", "", LM_ACT_CLOSE, 0);
	return 1;
}

void lm_editor_free(lm_app *app)
{
	editor_free(app);
}
