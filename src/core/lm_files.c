#include "lm_files.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#include "lm_editor.h"
#include "lm_fileops.h"
#include "lm_platform.h"

/* What the actions page offers, as its items' args. */
typedef enum lm_file_action {
	FILE_OPEN,
	FILE_EDIT,
	FILE_START,
	FILE_COPY,
	FILE_MOVE,
	FILE_RENAME,
	FILE_DELETE,
} lm_file_action;

typedef struct entry {
	char name[LM_NAME_BYTES * 2];
	int dir;
	uint64_t size;
} entry;

typedef struct lm_files {
	int page_id;
	/* Where it is; empty for the drives. */
	char path[LM_PATH_BYTES];
	entry *entries;
	size_t entry_count;
	/* Marked, as full paths. */
	char (*marks)[LM_PATH_BYTES];
	size_t mark_count;
	/* What the actions page acts on: the marks, or the one entry. */
	char (*targets)[LM_PATH_BYTES];
	size_t target_count;
	/* Copied or cut, for "Paste here". */
	char (*clipboard)[LM_PATH_BYTES];
	size_t clipboard_count;
	int clipboard_move;
	/* A copy, move or delete running, and its page. */
	lm_fileop *op;
	lm_fileop_kind op_kind;
	int op_page_id;
} lm_files;

static int same_path(const char *a, const char *b)
{
	return strcmp(lm_platform_name, "xbox360") == 0 ? strcasecmp(a, b) == 0 : strcmp(a, b) == 0;
}

/* Folders first, then files, each by name. */
static int by_kind_then_name(const void *a, const void *b)
{
	const entry *left = a, *right = b;
	if (left->dir != right->dir)
		return right->dir - left->dir;
	return strcasecmp(left->name, right->name);
}

static void size_text(uint64_t bytes, char *out, size_t out_bytes)
{
	const uint64_t kb = 1024, mb = kb * 1024, gb = mb * 1024;
	if (bytes >= gb)
		snprintf(out, out_bytes, "%.1f GB", (double)bytes / (double)gb);
	else if (bytes >= mb)
		snprintf(out, out_bytes, "%.1f MB", (double)bytes / (double)mb);
	else if (bytes >= kb)
		snprintf(out, out_bytes, "%u KB", (unsigned)((bytes + kb / 2) / kb));
	else
		snprintf(out, out_bytes, "%u bytes", (unsigned)bytes);
}

static void entry_path(const lm_files *f, size_t index, char *out, size_t out_bytes)
{
	if (f->path[0] == '\0')
		snprintf(out, out_bytes, "%s", f->entries[index].name);
	else if (lm_path_join(out, out_bytes, f->path, f->entries[index].name) != 0)
		out[0] = '\0';
}

static int is_marked(const lm_files *f, const char *path, size_t *at)
{
	for (size_t i = 0; i < f->mark_count; i++) {
		if (same_path(f->marks[i], path)) {
			if (at)
				*at = i;
			return 1;
		}
	}
	return 0;
}

static int add_path(char (**list)[LM_PATH_BYTES], size_t *count, const char *path)
{
	char(*more)[LM_PATH_BYTES] = realloc(*list, (*count + 1) * sizeof *more);
	if (more == NULL)
		return -1;
	*list = more;
	snprintf(more[(*count)++], LM_PATH_BYTES, "%s", path);
	return 0;
}

static void clear_paths(char (**list)[LM_PATH_BYTES], size_t *count)
{
	free(*list);
	*list = NULL;
	*count = 0;
}

/* The entries where it is, or the drives. */
static void list_entries(lm_app *app, lm_files *f)
{
	free(f->entries);
	f->entries = NULL;
	f->entry_count = 0;
	if (f->path[0] == '\0') {
		const int on_console = strcmp(lm_platform_name, "xbox360") == 0;
		const size_t count = lm_drive_count + (on_console ? 0 : 1);
		f->entries = calloc(count, sizeof *f->entries);
		for (size_t i = 0; f->entries && i < count; i++) {
			const char *drive = i < lm_drive_count ? lm_drives[i] : app->base;
			DIR *dir = opendir(drive);
			if (dir == NULL)
				continue;
			closedir(dir);
			entry *e = &f->entries[f->entry_count++];
			snprintf(e->name, sizeof e->name, "%s", drive);
			e->dir = 1;
		}
		return;
	}
	DIR *dir = opendir(f->path);
	if (dir == NULL)
		return;
	size_t capacity = 0;
	struct dirent *d;
	while ((d = readdir(dir)) != NULL) {
		if (strcmp(d->d_name, ".") == 0 || strcmp(d->d_name, "..") == 0)
			continue;
		char full[LM_PATH_BYTES];
		struct stat info;
		if (lm_path_join(full, sizeof full, f->path, d->d_name) != 0 || stat(full, &info) != 0)
			continue;
		if (f->entry_count == capacity) {
			const size_t grown = capacity ? capacity * 2 : 64;
			entry *more = realloc(f->entries, grown * sizeof *more);
			if (more == NULL)
				break;
			f->entries = more;
			capacity = grown;
		}
		entry *e = &f->entries[f->entry_count++];
		snprintf(e->name, sizeof e->name, "%s", d->d_name);
		e->dir = S_ISDIR(info.st_mode);
		e->size = (uint64_t)info.st_size;
	}
	closedir(dir);
	if (f->entry_count > 1)
		qsort(f->entries, f->entry_count, sizeof *f->entries, by_kind_then_name);
}

/* The files page filled for where it is. select NULL keeps the entry that was selected, by its name, as rows above
 * it may come or go (Paste here), else the selection where it was; otherwise the entry select names is selected, or
 * the first entry when it names none (""). */
static void fill_files(lm_files *f, lm_page *page, const char *select)
{
	const size_t keep = page->selected;
	size_t chosen = (size_t)-1;
	char kept_name[LM_LABEL_BYTES] = "";
	if (select == NULL && keep < page->count && page->items[keep].action == LM_ACT_FILE) {
		snprintf(kept_name, sizeof kept_name, "%s", page->items[keep].label);
		select = kept_name;
	}
	lm_page_clear(page);
	char label[LM_LABEL_BYTES], detail[LM_LABEL_BYTES];
	if (f->path[0] && f->clipboard_count) {
		snprintf(label, sizeof label, "Paste %u item%s here", (unsigned)f->clipboard_count, f->clipboard_count == 1 ? "" : "s");
		lm_page_add(page, label, f->clipboard_move ? "move" : "copy", LM_ACT_FILE_PASTE, 0);
	}
	if (f->path[0])
		lm_page_add(page, "New folder", "", LM_ACT_FILE_NEW_FOLDER, 0);
	const size_t first = page->count;
	for (size_t i = 0; i < f->entry_count; i++) {
		const entry *e = &f->entries[i];
		char full[LM_PATH_BYTES];
		entry_path(f, i, full, sizeof full);
		if (e->dir)
			snprintf(detail, sizeof detail, "folder");
		else
			size_text(e->size, detail, sizeof detail);
		if (is_marked(f, full, NULL))
			snprintf(detail + strlen(detail), sizeof detail - strlen(detail), " \xC2\xB7 marked");
		lm_page_add(page, e->name, detail, LM_ACT_FILE, (int)i);
		if (select && select[0] && strcmp(e->name, select) == 0)
			chosen = page->count - 1;
	}
	if (chosen != (size_t)-1)
		page->selected = chosen;
	else if (select == NULL || kept_name[0])
		page->selected = keep;
	else
		page->selected = first < page->count ? first : 0;
	if (page->selected >= page->count)
		page->selected = page->count ? page->count - 1 : 0;
	snprintf(page->empty, sizeof page->empty, "Nothing here. B goes up.");
}

static lm_page *files_page(lm_app *app)
{
	return app->files ? lm_app_find_page(app, app->files->page_id) : NULL;
}

void lm_files_refresh(lm_app *app)
{
	lm_page *page = files_page(app);
	if (page == NULL)
		return;
	list_entries(app, app->files);
	fill_files(app->files, page, NULL);
}

static void files_free(lm_app *app)
{
	lm_files *f = app->files;
	if (f == NULL)
		return;
	if (f->op) {
		lm_fileop_cancel(f->op);
		lm_fileop_free(f->op);
	}
	free(f->entries);
	free(f->marks);
	free(f->targets);
	free(f->clipboard);
	free(f);
	app->files = NULL;
}

void lm_files_open(lm_app *app)
{
	if (app->files) {
		/* Already open, lower down: its page brought back up isn't possible, so it starts again. */
		lm_app_close_page(app, app->files->page_id);
		files_free(app);
	}
	app->files = calloc(1, sizeof *app->files);
	if (app->files == NULL)
		return;
	lm_page *page = lm_app_push_page(app, "Files", 0);
	if (page == NULL) {
		files_free(app);
		return;
	}
	page->kind = LM_PAGE_FILES;
	app->files->page_id = page->id;
	list_entries(app, app->files);
	fill_files(app->files, page, "");
}

static void go_to(lm_app *app, lm_page *page, const char *path, const char *select)
{
	lm_files *f = app->files;
	snprintf(f->path, sizeof f->path, "%s", path);
	list_entries(app, f);
	fill_files(f, page, select ? select : "");
}

void lm_files_open_at(lm_app *app, const char *path)
{
	lm_files_open(app);
	lm_page *page = app->files ? lm_app_find_page(app, app->files->page_id) : NULL;
	if (page)
		go_to(app, page, path, "");
}

/* Whether a file opens in the editor: not too big, and with no zero bytes in its first 4 KB. */
static int looks_like_text(const char *path, uint64_t size)
{
	if (size > LM_EDITOR_MAX_BYTES)
		return 0;
	FILE *file = fopen(path, "rb");
	if (file == NULL)
		return 0;
	unsigned char head[4096];
	const size_t got = fread(head, 1, sizeof head, file);
	fclose(file);
	return memchr(head, 0, got) == NULL;
}

static int ends_with(const char *name, const char *suffix)
{
	const size_t length = strlen(name), suffix_length = strlen(suffix);
	return length >= suffix_length && strcasecmp(name + length - suffix_length, suffix) == 0;
}

/* The actions page for the marks, or the entry at index. */
static void open_actions(lm_app *app, int index)
{
	lm_files *f = app->files;
	clear_paths(&f->targets, &f->target_count);
	char title[LM_TITLE_BYTES];
	int dir = 0, text = 0, start = 0;
	if (f->mark_count) {
		for (size_t i = 0; i < f->mark_count; i++)
			add_path(&f->targets, &f->target_count, f->marks[i]);
		snprintf(title, sizeof title, "%u marked", (unsigned)f->mark_count);
	} else {
		if (index < 0 || (size_t)index >= f->entry_count || f->path[0] == '\0')
			return;
		const entry *e = &f->entries[index];
		char full[LM_PATH_BYTES];
		entry_path(f, (size_t)index, full, sizeof full);
		add_path(&f->targets, &f->target_count, full);
		snprintf(title, sizeof title, "%s", e->name);
		dir = e->dir;
		text = !dir && looks_like_text(full, e->size);
		start = !dir && ends_with(e->name, ".xex");
	}
	if (f->target_count == 0)
		return;
	lm_page *page = lm_app_push_page(app, title, 0);
	if (page == NULL)
		return;
	if (dir)
		lm_page_add(page, "Open", "", LM_ACT_FILE_DO, FILE_OPEN);
	if (text)
		lm_page_add(page, "Open as text", "", LM_ACT_FILE_DO, FILE_EDIT);
	if (start)
		lm_page_add(page, "Start it", "", LM_ACT_FILE_DO, FILE_START);
	lm_page_add(page, "Copy", "then Paste here in another folder", LM_ACT_FILE_DO, FILE_COPY);
	lm_page_add(page, "Move", "then Paste here in another folder", LM_ACT_FILE_DO, FILE_MOVE);
	if (f->target_count == 1)
		lm_page_add(page, "Rename", "", LM_ACT_FILE_DO, FILE_RENAME);
	lm_page_add(page, "Delete", "", LM_ACT_FILE_DO, FILE_DELETE);
}

static const char *name_of(const char *path)
{
	const char *slash = strrchr(path, lm_sep);
	return slash && slash[1] ? slash + 1 : path;
}

/* A name for a file or folder that FATX takes: not empty, at most 42 characters, without \ / : * ? " < > |. */
static int name_ok(const char *name)
{
	return name[0] && strlen(name) <= 42 && strpbrk(name, "\\/:*?\"<>|") == NULL && strcmp(name, ".") != 0 &&
		strcmp(name, "..") != 0;
}

static void renamed(lm_app *app, const char *text, int arg, const char *path)
{
	(void)arg;
	if (text == NULL || app->files == NULL)
		return;
	if (!name_ok(text)) {
		lm_app_notify(app, "That name won't do: 42 characters at most, none of \\ / : * ? \" < > |");
		return;
	}
	char parent[LM_PATH_BYTES], to[LM_PATH_BYTES];
	struct stat info;
	if (lm_path_parent(path, parent, sizeof parent, NULL, 0) != 0 || lm_path_join(to, sizeof to, parent, text) != 0)
		return;
	if (strcmp(path, to) != 0 && stat(to, &info) == 0) {
		lm_app_notify(app, "There's one of that name already");
		return;
	}
	if (rename(path, to) != 0) {
		lm_app_notify(app, "Couldn't rename it");
		return;
	}
	size_t at = 0;
	if (is_marked(app->files, path, &at))
		snprintf(app->files->marks[at], LM_PATH_BYTES, "%s", to);
	lm_page *page = files_page(app);
	if (page) {
		list_entries(app, app->files);
		fill_files(app->files, page, text);
	}
}

static void folder_named(lm_app *app, const char *text, int arg, const char *path)
{
	(void)arg;
	if (text == NULL || app->files == NULL)
		return;
	char full[LM_PATH_BYTES];
	if (!name_ok(text) || lm_path_join(full, sizeof full, path, text) != 0) {
		lm_app_notify(app, "That name won't do: 42 characters at most, none of \\ / : * ? \" < > |");
		return;
	}
	if (mkdir(full, 0755) != 0) {
		lm_app_notify(app, "Couldn't make the folder");
		return;
	}
	lm_page *page = files_page(app);
	if (page) {
		list_entries(app, app->files);
		fill_files(app->files, page, text);
	}
}

/* A copy, move or delete started, with its page. */
static void start_op(lm_app *app, lm_fileop_kind kind, char (*sources)[LM_PATH_BYTES], size_t count, const char *destination)
{
	lm_files *f = app->files;
	if (f->op) {
		lm_app_notify(app, "Wait for the one running to finish");
		return;
	}
	char error[160];
	f->op = lm_fileop_start(kind, (const char(*)[LM_PATH_BYTES])sources, count, destination, error, sizeof error);
	if (f->op == NULL) {
		lm_app_notify(app, error);
		return;
	}
	f->op_kind = kind;
	static const char *const titles[] = { "Copying", "Moving", "Deleting" };
	lm_page *page = lm_app_push_page(app, titles[kind], 0);
	if (page == NULL)
		return;
	page->kind = LM_PAGE_PROGRESS;
	f->op_page_id = page->id;
	lm_files_frame(app);
}

static void file_action(lm_app *app, lm_page *page, int action)
{
	lm_files *f = app->files;
	if (f == NULL || f->target_count == 0)
		return;
	char target[LM_PATH_BYTES];
	snprintf(target, sizeof target, "%s", f->targets[0]);
	const int page_id = page->id;
	switch (action) {
	case FILE_OPEN: {
		lm_app_close_page(app, page_id);
		lm_page *files = files_page(app);
		if (files)
			go_to(app, files, target, NULL);
		break;
	}
	case FILE_EDIT:
		lm_app_close_page(app, page_id);
		lm_editor_open(app, target);
		break;
	case FILE_START: {
		lm_app_close_page(app, page_id);
		char error[LM_LABEL_BYTES];
		if (lm_app_launch(app, target, error, sizeof error) != 0)
			lm_app_notify(app, error);
		break;
	}
	case FILE_COPY:
	case FILE_MOVE: {
		clear_paths(&f->clipboard, &f->clipboard_count);
		for (size_t i = 0; i < f->target_count; i++)
			add_path(&f->clipboard, &f->clipboard_count, f->targets[i]);
		f->clipboard_move = action == FILE_MOVE;
		clear_paths(&f->marks, &f->mark_count);
		lm_app_close_page(app, page_id);
		char text[LM_LABEL_BYTES];
		snprintf(text, sizeof text, "%u to %s: open a folder and choose Paste here", (unsigned)f->clipboard_count,
			f->clipboard_move ? "move" : "copy");
		lm_app_notify(app, text);
		lm_files_refresh(app);
		break;
	}
	case FILE_RENAME:
		lm_app_close_page(app, page_id);
		lm_app_ask_text(app, "Rename", name_of(target), 43, renamed, 0, target);
		break;
	case FILE_DELETE: {
		lm_app_close_page(app, page_id);
		char label[LM_LABEL_BYTES];
		if (f->target_count == 1)
			snprintf(label, sizeof label, "Delete %s", name_of(target));
		else
			snprintf(label, sizeof label, "Delete %u items", (unsigned)f->target_count);
		lm_page *confirm = lm_app_push_page(app, "Delete", 0);
		if (confirm == NULL)
			break;
		lm_page_add(confirm, label, "it can't be undone", LM_ACT_FILE_DELETE, 0);
		lm_page_add(confirm, "Keep it", "", LM_ACT_CLOSE, 0);
		confirm->selected = 1;
		break;
	}
	}
}

int lm_files_activate(lm_app *app, lm_page *page, const lm_item *item)
{
	lm_files *f = app->files;
	switch (item->action) {
	case LM_ACT_FILES:
		lm_files_open(app);
		return 1;
	case LM_ACT_FILE: {
		if (f == NULL || item->arg < 0 || (size_t)item->arg >= f->entry_count)
			return 1;
		const entry *e = &f->entries[item->arg];
		if (e->dir) {
			char full[LM_PATH_BYTES];
			entry_path(f, (size_t)item->arg, full, sizeof full);
			go_to(app, page, full, NULL);
		} else if (lm_photos_is_image(e->name)) {
			/* A picture is looked at; Y offers its other actions. */
			char full[LM_PATH_BYTES];
			entry_path(f, (size_t)item->arg, full, sizeof full);
			lm_photos_view_file(app, full);
		} else {
			/* The marks are for Y; A on a file is about that file. */
			const size_t marks = f->mark_count;
			f->mark_count = 0;
			open_actions(app, item->arg);
			f->mark_count = marks;
		}
		return 1;
	}
	case LM_ACT_FILE_PASTE:
		if (f && f->clipboard_count) {
			start_op(app, f->clipboard_move ? LM_FILEOP_MOVE : LM_FILEOP_COPY, f->clipboard, f->clipboard_count, f->path);
			if (f->op)
				clear_paths(&f->clipboard, &f->clipboard_count);
		}
		return 1;
	case LM_ACT_FILE_NEW_FOLDER:
		if (f && f->path[0])
			lm_app_ask_text(app, "New folder", "New folder", 43, folder_named, 0, f->path);
		return 1;
	case LM_ACT_FILE_DO:
		file_action(app, page, item->arg);
		return 1;
	case LM_ACT_FILE_DELETE:
		lm_app_close_page(app, page->id);
		if (f && f->target_count) {
			start_op(app, LM_FILEOP_DELETE, f->targets, f->target_count, NULL);
			if (f->op)
				clear_paths(&f->marks, &f->mark_count);
		}
		return 1;
	default:
		return 0;
	}
}

int lm_files_mark(lm_app *app, lm_page *page)
{
	lm_files *f = app->files;
	if (page->kind != LM_PAGE_FILES || f == NULL)
		return 0;
	if (f->path[0] == '\0' || page->count == 0 || page->items[page->selected].action != LM_ACT_FILE)
		return 1;
	const int index = page->items[page->selected].arg;
	char full[LM_PATH_BYTES];
	entry_path(f, (size_t)index, full, sizeof full);
	size_t at = 0;
	if (is_marked(f, full, &at)) {
		memmove(f->marks[at], f->marks[at + 1], (f->mark_count - at - 1) * sizeof f->marks[0]);
		f->mark_count--;
	} else {
		add_path(&f->marks, &f->mark_count, full);
	}
	fill_files(f, page, f->entries[index].name);
	return 1;
}

int lm_files_actions(lm_app *app, lm_page *page)
{
	lm_files *f = app->files;
	if (page->kind != LM_PAGE_FILES || f == NULL)
		return 0;
	const lm_item *item = page->count ? &page->items[page->selected] : NULL;
	open_actions(app, item && item->action == LM_ACT_FILE ? item->arg : -1);
	return 1;
}

int lm_files_back(lm_app *app, lm_page *page)
{
	lm_files *f = app->files;
	if (f == NULL)
		return 0;
	if (page->kind == LM_PAGE_PROGRESS) {
		if (f->op)
			lm_fileop_cancel(f->op);
		return 1;
	}
	if (page->kind != LM_PAGE_FILES)
		return 0;
	if (f->path[0] == '\0') {
		lm_app_close_page(app, page->id);
		files_free(app);
		return 1;
	}
	char parent[LM_PATH_BYTES], name[LM_PATH_BYTES];
	if (same_path(f->path, app->base) || lm_path_parent(f->path, parent, sizeof parent, name, sizeof name) != 0) {
		snprintf(name, sizeof name, "%s", f->path);
		parent[0] = '\0';
	}
	go_to(app, page, parent, name);
	return 1;
}

void lm_files_frame(lm_app *app)
{
	lm_files *f = app->files;
	if (f == NULL || f->op == NULL)
		return;
	lm_fileop_progress p;
	lm_fileop_progress_get(f->op, &p);
	lm_page *page = lm_app_find_page(app, f->op_page_id);
	if (!p.done) {
		if (page == NULL)
			return;
		char files_text[64], bytes_text[96], done_text[32], total_text[32];
		if (p.counting) {
			snprintf(files_text, sizeof files_text, "%u found so far", (unsigned)p.files_total);
			snprintf(bytes_text, sizeof bytes_text, "...");
		} else {
			snprintf(files_text, sizeof files_text, "%u of %u", (unsigned)p.files_done, (unsigned)p.files_total);
			size_text(p.bytes_done, done_text, sizeof done_text);
			size_text(p.bytes_total, total_text, sizeof total_text);
			snprintf(bytes_text, sizeof bytes_text, "%s of %s", done_text, total_text);
		}
		lm_page_clear(page);
		lm_page_add(page, p.counting ? "Counting files" : "Files", files_text, LM_ACT_NONE, 0);
		if (f->op_kind != LM_FILEOP_DELETE)
			lm_page_add(page, "Size", bytes_text, LM_ACT_NONE, 0);
		lm_page_add(page, "Now", p.current, LM_ACT_NONE, 0);
		snprintf(page->empty, sizeof page->empty, " ");
		return;
	}
	lm_fileop_free(f->op);
	f->op = NULL;
	if (page)
		lm_app_close_page(app, page->id);
	static const char *const done_words[] = { "Copied", "Moved", "Deleted" };
	char text[LM_LABEL_BYTES + 64];
	if (p.error[0])
		snprintf(text, sizeof text, "Stopped: %s", p.error);
	else if (p.cancelled)
		snprintf(text, sizeof text, "Cancelled after %u of %u files", (unsigned)p.files_done, (unsigned)p.files_total);
	else
		snprintf(text, sizeof text, "%s %u file%s", done_words[f->op_kind], (unsigned)p.files_done, p.files_done == 1 ? "" : "s");
	lm_log("files: %s", text);
	lm_app_notify(app, text);
	lm_files_refresh(app);
}

void lm_files_free(lm_app *app)
{
	files_free(app);
}
