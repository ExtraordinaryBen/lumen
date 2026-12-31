#include "lm_files.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <time.h>

#include "lm_clock.h"
#include "lm_editor.h"
#include "lm_fileops.h"
#include "lm_platform.h"

enum {
	/* A copy, move or delete done sooner than this shows no dialog, only what came of it. */
	OP_DIALOG_MS = 400,
	/* The speed is reckoned from this long in. */
	OP_SPEED_MS = 2000,
	/* The longest path the header shows whole. */
	TITLE_PATH_CHARS = 38,
	/* FATX's longest name. */
	NAME_CHARS = 42,
};

/* What the menus offer: Y's for an entry or the marked ones, then Start's for the folder. */
typedef enum lm_file_action {
	FILE_OPEN,
	FILE_VIEW,
	FILE_EDIT,
	FILE_START,
	FILE_COPY,
	FILE_MOVE,
	FILE_RENAME,
	FILE_DELETE,
	FILE_DETAILS,
	FOLDER_PASTE,
	FOLDER_FORGET,
	FOLDER_NEW,
	FOLDER_MARK_ALL,
	FOLDER_UNMARK_ALL,
	FOLDER_SORT,
	FOLDER_PROGRESS,
} lm_file_action;

typedef enum lm_sort {
	SORT_NAME,
	SORT_SIZE,
	SORT_DATE,
} lm_sort;

typedef struct entry {
	char name[LM_NAME_BYTES * 2];
	int dir;
	uint64_t size;
	int64_t changed;
	/* A drive's free space, of its size. */
	char room[64];
} entry;

/* Kept once Files has been opened, so what's being copied carries on, and what's to be pasted stays, while it's closed. */
typedef struct lm_files {
	/* 0 while it's closed. */
	int page_id;
	/* Where it is; empty for the drives. */
	char path[LM_PATH_BYTES];
	entry *entries;
	size_t entry_count;
	lm_sort sort;
	/* The drive's free space, "" when not known. */
	char free_text[32];
	/* Marked, as full paths. */
	char (*marks)[LM_PATH_BYTES];
	size_t mark_count;
	/* What the menu acts on: the marks, or the one entry. */
	char (*targets)[LM_PATH_BYTES];
	size_t target_count;
	/* The menu's actions, in its order. */
	lm_file_action offered[LM_DIALOG_OPTIONS];
	int offered_count;
	/* Copied or cut, to be pasted. */
	char (*clipboard)[LM_PATH_BYTES];
	size_t clipboard_count;
	int clipboard_move;
	/* A copy, move or delete running: what it's called, when it began, its dialog (0 while hidden or not yet shown),
	 * whether it has been shown, and the bytes done as its speed began to be reckoned. */
	lm_fileop *op;
	lm_fileop_kind op_kind;
	char op_title[LM_LABEL_BYTES];
	char op_where[LM_PATH_BYTES + 8];
	uint64_t op_start_ms;
	int op_dialog;
	int op_shown;
	uint64_t op_speed_ms;
	uint64_t op_speed_bytes;
	/* The Details dialog: what's being added up, and its words before the size. */
	lm_fileop *measure;
	int details_dialog;
	char details[LM_PATH_BYTES + 256];
} lm_files;

/* For by_order, as qsort passes nothing along; only the main thread sorts. */
static lm_sort sorting;

/* Folders first, then files, each by name; or the biggest or newest first. */
static int by_order(const void *a, const void *b)
{
	const entry *left = a, *right = b;
	if (left->dir != right->dir)
		return right->dir - left->dir;
	if (sorting == SORT_SIZE && left->size != right->size && !left->dir)
		return left->size < right->size ? 1 : -1;
	if (sorting == SORT_DATE && left->changed != right->changed)
		return left->changed < right->changed ? 1 : -1;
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

/* A time as "2026-12-30 14:05", or by the 12-hour clock when that's set; "" when the drive has none. */
static void date_text(const lm_app *app, int64_t unix_seconds, char *out, size_t out_bytes)
{
	out[0] = '\0';
	if (unix_seconds <= 0)
		return;
	lm_time_zone zone;
	time_t local = (time_t)unix_seconds;
	if (lm_time_zone_get(&zone) == 0)
		local += lm_zone_offset_at(&zone, unix_seconds) * 60;
	struct tm t;
	if (gmtime_r(&local, &t) == NULL)
		return;
	const int length = snprintf(out, out_bytes, "%04d-%02d-%02d ", t.tm_year + 1900, t.tm_mon + 1, t.tm_mday);
	if (length < 0 || (size_t)length >= out_bytes)
		return;
	if (app->settings[LM_SET_CLOCK] == 1)
		snprintf(out + length, out_bytes - (size_t)length, "%d:%02d %s", t.tm_hour % 12 ? t.tm_hour % 12 : 12, t.tm_min,
			t.tm_hour < 12 ? "AM" : "PM");
	else
		snprintf(out + length, out_bytes - (size_t)length, "%02d:%02d", t.tm_hour, t.tm_min);
}

/* A drive's free space, and its size when total is given; 0 when known. */
static int drive_room(const char *path, char *free_text, size_t free_bytes, char *total_text, size_t total_bytes)
{
	struct statvfs info;
	free_text[0] = '\0';
	if (statvfs(path, &info) != 0 || info.f_blocks == 0)
		return -1;
	const uint64_t unit = info.f_frsize ? info.f_frsize : info.f_bsize;
	lm_size_text((uint64_t)info.f_bavail * unit, free_text, free_bytes);
	if (total_text)
		lm_size_text((uint64_t)info.f_blocks * unit, total_text, total_bytes);
	return 0;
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
		if (lm_fileop_same_path(f->marks[i], path)) {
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
		f->free_text[0] = '\0';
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
			char free_text[24], total_text[24];
			if (drive_room(drive, free_text, sizeof free_text, total_text, sizeof total_text) == 0)
				snprintf(e->room, sizeof e->room, "%s free of %s", free_text, total_text);
		}
		return;
	}
	drive_room(f->path, f->free_text, sizeof f->free_text, NULL, 0);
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
		e->changed = (int64_t)info.st_mtime;
		e->room[0] = '\0';
	}
	closedir(dir);
	sorting = f->sort;
	if (f->entry_count > 1)
		qsort(f->entries, f->entry_count, sizeof *f->entries, by_order);
}

static int ends_with(const char *name, const char *suffix)
{
	const size_t length = strlen(name), suffix_length = strlen(suffix);
	return length >= suffix_length && strcasecmp(name + length - suffix_length, suffix) == 0;
}

static int ends_with_any(const char *name, const char *const *suffixes)
{
	for (; *suffixes; suffixes++)
		if (ends_with(name, *suffixes))
			return 1;
	return 0;
}

/* A program this console starts. */
static int is_program(const char *name)
{
	return ends_with(name, strcmp(lm_platform_name, "xbox") == 0 ? ".xbe" : ".xex");
}

/* What an entry is, by its name: its contents aren't read for this. */
static lm_icon icon_of(const entry *e)
{
	static const char *const music[] = { ".mp3", ".flac", ".ogg", ".wav", NULL };
	static const char *const archives[] = { ".zip", ".7z", ".rar", ".iso", NULL };
	static const char *const texts[] = { ".txt", ".ini", ".lua", ".md", ".json", ".log", ".xml", ".cfg", ".rcss", ".rml",
		".cue", ".nfo", NULL };
	return e->dir ? LM_ICON_FOLDER : lm_photos_is_image(e->name) ? LM_ICON_PICTURE : is_program(e->name) ? LM_ICON_PROGRAM :
		ends_with_any(e->name, music) ? LM_ICON_MUSIC : ends_with_any(e->name, archives) ? LM_ICON_ARCHIVE :
		ends_with_any(e->name, texts) ? LM_ICON_TEXT : LM_ICON_FILE;
}

/* A path for the header, a long one without its middle: "hdd:\\...\\Games\\Halo 3". The folder open is its end, which is what
 * matters most. */
void lm_files_short_path(const char *path, char *out, size_t out_bytes)
{
	const size_t length = strlen(path);
	if (length <= TITLE_PATH_CHARS) {
		snprintf(out, out_bytes, "%s", path);
		return;
	}
	const char *first = strchr(path + 1, lm_sep);
	const int root = first && first - path < 8 ? (int)(first - path) + 1 : 0;
	/* From the first separator that leaves few enough, or the last name whole, cut to fit. */
	const char *tail = strrchr(path, lm_sep);
	for (const char *p = path + root; (p = strchr(p, lm_sep)) != NULL; p++) {
		if (strlen(p) + (size_t)root <= TITLE_PATH_CHARS) {
			tail = p;
			break;
		}
	}
	snprintf(out, out_bytes, "%.*s...%s", root, path, tail ? tail : path + length - TITLE_PATH_CHARS);
}

/* The page's title and its status: how many are marked or to be pasted, else how many there are; then the free space. */
static void fill_status(const lm_files *f, lm_page *page)
{
	if (f->path[0])
		lm_files_short_path(f->path, page->title, sizeof page->title);
	else
		snprintf(page->title, sizeof page->title, "Files");
	char what[40];
	if (f->mark_count)
		snprintf(what, sizeof what, "%u marked", (unsigned)f->mark_count);
	else if (f->clipboard_count)
		snprintf(what, sizeof what, "%u to %s", (unsigned)f->clipboard_count, f->clipboard_move ? "move" : "copy");
	else
		snprintf(what, sizeof what, "%u item%s", (unsigned)f->entry_count, f->entry_count == 1 ? "" : "s");
	if (f->path[0] == '\0' && f->mark_count == 0 && f->clipboard_count == 0)
		page->status[0] = '\0';
	else
		snprintf(page->status, sizeof page->status, "%s%s%s%s", what, f->free_text[0] ? " \xC2\xB7 " : "", f->free_text,
			f->free_text[0] ? " free" : "");
	lm_page_changed(page);
}

/* The files page filled for where it is. select NULL keeps the entry that was selected, by its name, else the selection
 * where it was; otherwise the entry select names is selected, or the first entry when it names none (""). */
static void fill_files(lm_app *app, lm_page *page, const char *select)
{
	lm_files *f = app->files;
	const size_t keep = page->selected;
	size_t chosen = (size_t)-1;
	char kept_name[LM_LABEL_BYTES] = "";
	const int keeping = select == NULL;
	if (keeping && keep < page->count) {
		snprintf(kept_name, sizeof kept_name, "%s", page->items[keep].label);
		select = kept_name;
	}
	lm_page_clear(page);
	page->at_drives = f->path[0] == '\0';
	char detail[LM_LABEL_BYTES];
	for (size_t i = 0; i < f->entry_count; i++) {
		const entry *e = &f->entries[i];
		char full[LM_PATH_BYTES];
		entry_path(f, i, full, sizeof full);
		const int marked = f->path[0] && is_marked(f, full, NULL);
		if (f->sort == SORT_DATE && f->path[0])
			date_text(app, e->changed, detail, sizeof detail);
		else if (e->dir)
			snprintf(detail, sizeof detail, "%s", f->path[0] ? "folder" : e->room);
		else
			size_text(e->size, detail, sizeof detail);
		if (marked)
			snprintf(detail + strlen(detail), sizeof detail - strlen(detail), " \xC2\xB7 marked");
		lm_item *item = lm_page_add(page, e->name, detail, LM_ACT_FILE, (int)i);
		if (item)
			item->icon = marked ? LM_ICON_MARK : f->path[0] ? icon_of(e) : LM_ICON_DRIVE;
		if (select && select[0] && strcmp(e->name, select) == 0)
			chosen = page->count - 1;
	}
	page->selected = chosen != (size_t)-1 ? chosen : keeping ? keep : 0;
	lm_page_clamp(page);
	snprintf(page->empty, sizeof page->empty, "Nothing here. Start has New folder, B goes up.");
	fill_status(f, page);
}

static lm_page *files_page(lm_app *app)
{
	return app->files && app->files->page_id ? lm_app_find_page(app, app->files->page_id) : NULL;
}

void lm_files_refresh(lm_app *app)
{
	lm_page *page = files_page(app);
	if (page == NULL)
		return;
	list_entries(app, app->files);
	fill_files(app, page, NULL);
}

int lm_files_busy(const lm_app *app)
{
	return app->files && app->files->op;
}

/* Files' page gone: what's running or to be pasted stays. */
static void files_closed(lm_files *f)
{
	free(f->entries);
	f->entries = NULL;
	f->entry_count = 0;
	f->path[0] = '\0';
	f->page_id = 0;
	clear_paths(&f->marks, &f->mark_count);
}

static void files_free(lm_app *app)
{
	lm_files *f = app->files;
	if (f == NULL)
		return;
	if (f->op)
		lm_fileop_cancel(f->op);
	lm_fileop_free(f->op);
	if (f->measure)
		lm_fileop_cancel(f->measure);
	lm_fileop_free(f->measure);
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
		if (app->files->page_id)
			lm_app_close_page(app, app->files->page_id);
		files_closed(app->files);
	} else if ((app->files = calloc(1, sizeof *app->files)) == NULL) {
		return;
	}
	lm_page *page = lm_app_push_page(app, "Files", 0);
	if (page == NULL)
		return;
	page->kind = LM_PAGE_FILES;
	app->files->page_id = page->id;
	list_entries(app, app->files);
	fill_files(app, page, "");
}

static void go_to(lm_app *app, lm_page *page, const char *path, const char *select)
{
	lm_files *f = app->files;
	snprintf(f->path, sizeof f->path, "%s", path);
	list_entries(app, f);
	fill_files(app, page, select ? select : "");
}

void lm_files_open_at(lm_app *app, const char *path)
{
	lm_files_open(app);
	lm_page *page = files_page(app);
	if (page)
		go_to(app, page, path, "");
}

/* Whether a file opens in the editor: not too big, and with no zero bytes in its first 4 KB. */
static int looks_like_text(const char *path, uint64_t size)
{
	struct stat info;
	/* On a PC, not a pipe or a device either: reading one could wait for ever. */
	if (size > LM_EDITOR_MAX_BYTES || stat(path, &info) != 0 || !S_ISREG(info.st_mode))
		return 0;
	FILE *file = fopen(path, "rb");
	if (file == NULL)
		return 0;
	unsigned char head[4096];
	const size_t got = fread(head, 1, sizeof head, file);
	fclose(file);
	return memchr(head, 0, got) == NULL;
}

static const char *name_of(const char *path)
{
	const char *slash = strrchr(path, lm_sep);
	return slash && slash[1] ? slash + 1 : path;
}

/* What's told of a name that won't do. */
static const char BAD_NAME[] = "That name won't do: 42 characters at most, none of \\ / : * ? \" < > |";

/* A name for a file or folder that FATX takes: not empty, at most 42 characters, without \ / : * ? " < > |. */
static int name_ok(const char *name)
{
	return name[0] && strlen(name) <= NAME_CHARS && strpbrk(name, "\\/:*?\"<>|") == NULL && strcmp(name, ".") != 0 &&
		strcmp(name, "..") != 0;
}

static void renamed(lm_app *app, const char *text, int arg, const char *path)
{
	(void)arg;
	if (text == NULL || app->files == NULL)
		return;
	if (!name_ok(text)) {
		lm_app_notify(app, BAD_NAME);
		return;
	}
	char parent[LM_PATH_BYTES], to[LM_PATH_BYTES];
	struct stat info;
	if (lm_path_parent(path, parent, sizeof parent, NULL, 0) != 0 || lm_path_join(to, sizeof to, parent, text) != 0)
		return;
	if (!lm_fileop_same_path(path, to) && stat(to, &info) == 0) {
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
		fill_files(app, page, text);
	}
}

static void folder_named(lm_app *app, const char *text, int arg, const char *path)
{
	(void)arg;
	if (text == NULL || app->files == NULL)
		return;
	char full[LM_PATH_BYTES];
	if (!name_ok(text) || lm_path_join(full, sizeof full, path, text) != 0) {
		lm_app_notify(app, BAD_NAME);
		return;
	}
	if (mkdir(full, 0755) != 0) {
		lm_app_notify(app, "Couldn't make the folder");
		return;
	}
	lm_page *page = files_page(app);
	if (page) {
		list_entries(app, app->files);
		fill_files(app, page, text);
	}
}

/* "Halo 3", or "4 items". */
static void things(const char *first, size_t count, char *out, size_t out_bytes)
{
	if (count == 1)
		snprintf(out, out_bytes, "%s", name_of(first));
	else
		snprintf(out, out_bytes, "%u items", (unsigned)count);
}

/* A copy, move or delete started. Its dialog comes from lm_files_frame, if it takes long enough to want one. */
static void start_op(lm_app *app, lm_fileop_kind kind, char (*sources)[LM_PATH_BYTES], size_t count, const char *destination,
	lm_fileop_clash clash)
{
	lm_files *f = app->files;
	char error[160], what[LM_LABEL_BYTES - 16];
	f->op = lm_fileop_start(kind, (const char(*)[LM_PATH_BYTES])sources, count, destination, clash, error, sizeof error);
	if (f->op == NULL) {
		lm_app_notify(app, error);
		return;
	}
	static const char *const doing[] = { "Copying", "Moving", "Deleting" };
	things(sources[0], count, what, sizeof what);
	snprintf(f->op_title, sizeof f->op_title, "%s %s", doing[kind], what);
	snprintf(f->op_where, sizeof f->op_where, "%s%s", destination ? "To " : "", destination ? destination : "");
	f->op_kind = kind;
	f->op_start_ms = app->now_ms;
	f->op_shown = 0;
	f->op_dialog = 0;
	f->op_speed_ms = 0;
}

/* Pasting */

static void paste(lm_app *app, lm_fileop_clash clash)
{
	lm_files *f = app->files;
	start_op(app, f->clipboard_move ? LM_FILEOP_MOVE : LM_FILEOP_COPY, f->clipboard, f->clipboard_count, f->path, clash);
	if (f->op)
		clear_paths(&f->clipboard, &f->clipboard_count);
	lm_page *page = files_page(app);
	if (page)
		fill_status(f, page);
}

static void clash_answered(lm_app *app, int answer, int arg)
{
	(void)arg;
	static const lm_fileop_clash clashes[] = { LM_CLASH_SKIP, LM_CLASH_KEEP_BOTH, LM_CLASH_REPLACE };
	if (answer >= 2 && app->files && app->files->path[0] && app->files->clipboard_count && !app->files->op)
		paste(app, clashes[answer - 2]);
}

static void ask_paste(lm_app *app)
{
	lm_files *f = app->files;
	if (f->clipboard_move) {
		size_t here = 0;
		char parent[LM_PATH_BYTES];
		for (size_t i = 0; i < f->clipboard_count; i++)
			here += lm_path_parent(f->clipboard[i], parent, sizeof parent, NULL, 0) == 0 && lm_fileop_same_path(parent, f->path);
		if (here == f->clipboard_count) {
			lm_app_notify(app, "They're in this folder already");
			return;
		}
	}
	size_t first = 0;
	const size_t clashes = lm_fileop_clashes((const char(*)[LM_PATH_BYTES])f->clipboard, f->clipboard_count, f->path, &first);
	if (clashes == 0) {
		paste(app, LM_CLASH_KEEP_BOTH);
		return;
	}
	char title[LM_LABEL_BYTES], text[LM_LABEL_BYTES + 320];
	if (clashes == 1)
		snprintf(title, sizeof title, "%s is here already", name_of(f->clipboard[first]));
	else
		snprintf(title, sizeof title, "%u items are here already", (unsigned)clashes);
	snprintf(text, sizeof text, "Replace puts the new one in its place. A folder is merged into the one here: files of the same name "
		"are replaced, and the rest stay.\nKeep both gives the new one a number, like \"name (2)\".");
	static const char *const buttons[] = { "Cancel", "Skip", "Keep both", "Replace" };
	lm_dialog_ask(app, title, text, buttons, 4, 2, clash_answered, 0);
}

/* Deleting */

static void delete_answered(lm_app *app, int answer, int arg)
{
	(void)arg;
	lm_files *f = app->files;
	if (answer != 2 || f == NULL || f->target_count == 0 || f->op)
		return;
	start_op(app, LM_FILEOP_DELETE, f->targets, f->target_count, NULL, LM_CLASH_KEEP_BOTH);
	if (f->op) {
		clear_paths(&f->marks, &f->mark_count);
		lm_files_refresh(app);
	}
}

static void ask_delete(lm_app *app)
{
	lm_files *f = app->files;
	char what[LM_LABEL_BYTES - 16], title[LM_LABEL_BYTES], text[LM_LABEL_BYTES * 4] = "";
	things(f->targets[0], f->target_count, what, sizeof what);
	snprintf(title, sizeof title, "Delete %s?", what);
	/* The first few by name, as marks can be in folders out of sight. */
	enum { NAMED = 4 };
	for (size_t i = 0; f->target_count > 1 && i < f->target_count && i < NAMED; i++)
		snprintf(text + strlen(text), sizeof text - strlen(text), "%s\n", name_of(f->targets[i]));
	if (f->target_count > NAMED)
		snprintf(text + strlen(text), sizeof text - strlen(text), "and %u more\n", (unsigned)(f->target_count - NAMED));
	struct stat info;
	const int folder = f->target_count == 1 && stat(f->targets[0], &info) == 0 && S_ISDIR(info.st_mode);
	snprintf(text + strlen(text), sizeof text - strlen(text), "%s", folder ?
		"The folder and everything in it are deleted. This can't be undone." : f->target_count > 1 ?
		"\nThey're deleted, folders with everything in them. This can't be undone." : "This can't be undone.");
	static const char *const buttons[] = { "Cancel", "Delete" };
	lm_dialog_ask(app, title, text, buttons, 2, 0, delete_answered, 0);
}

/* Details */

static void details_answered(lm_app *app, int answer, int arg)
{
	(void)answer;
	(void)arg;
	/* Its thread is waited for once it has seen that it's to stop, in lm_files_frame. */
	if (app->files && app->files->measure)
		lm_fileop_cancel(app->files->measure);
	if (app->files)
		app->files->details_dialog = 0;
}

/* The Details dialog's words, with the size as far as it's added up. */
static void show_details(lm_app *app, const lm_fileop_progress *p)
{
	lm_files *f = app->files;
	lm_dialog *dialog = lm_dialog_find(app, f->details_dialog);
	if (dialog == NULL)
		return;
	char text[sizeof dialog->text], size[32], inside[96] = "";
	size_text(p->bytes_total, size, sizeof size);
	/* What's in the folders chosen, those themselves left out. */
	size_t folders = 0;
	struct stat info;
	for (size_t i = 0; p->folders_total && i < f->target_count; i++)
		folders += stat(f->targets[i], &info) == 0 && S_ISDIR(info.st_mode);
	if (p->folders_total) {
		const size_t in = p->folders_total > folders ? p->folders_total - folders : 0;
		snprintf(inside, sizeof inside, "\nHolds: %u file%s, %u folder%s", (unsigned)p->files_total, p->files_total == 1 ? "" : "s",
			(unsigned)in, in == 1 ? "" : "s");
	}
	snprintf(text, sizeof text, "%s\nSize: %s%s%s", f->details, size, p->counting ? ", still adding up" : "", inside);
	if (strcmp(text, dialog->text) != 0) {
		snprintf(dialog->text, sizeof dialog->text, "%s", text);
		dialog->version++;
	}
}

static void open_details(lm_app *app)
{
	lm_files *f = app->files;
	if (f->measure) {
		/* The one before is stopping. */
		lm_fileop_cancel(f->measure);
		lm_fileop_free(f->measure);
		f->measure = NULL;
	}
	char title[LM_LABEL_BYTES], error[160], when[32] = "", parent[LM_PATH_BYTES];
	things(f->targets[0], f->target_count, title, sizeof title);
	f->details[0] = '\0';
	if (f->target_count == 1) {
		struct stat info;
		const int found = stat(f->targets[0], &info) == 0;
		if (lm_path_parent(f->targets[0], parent, sizeof parent, NULL, 0) != 0)
			snprintf(parent, sizeof parent, "%s", f->targets[0]);
		if (found)
			date_text(app, (int64_t)info.st_mtime, when, sizeof when);
		snprintf(f->details, sizeof f->details, "%s in %s%s%s", found && S_ISDIR(info.st_mode) ? "Folder" : "File", parent,
			when[0] ? "\nChanged: " : "", when);
	} else {
		snprintf(f->details, sizeof f->details, "Together:");
	}
	f->measure = lm_fileop_start(LM_FILEOP_MEASURE, (const char(*)[LM_PATH_BYTES])f->targets, f->target_count, NULL,
		LM_CLASH_KEEP_BOTH, error, sizeof error);
	if (f->measure == NULL) {
		lm_app_notify(app, error);
		return;
	}
	static const char *const buttons[] = { "Close" };
	f->details_dialog = lm_dialog_ask(app, title, f->details, buttons, 1, 0, details_answered, 0);
	lm_dialog *dialog = lm_dialog_find(app, f->details_dialog);
	if (dialog)
		snprintf(dialog->back, sizeof dialog->back, "close");
}

/* The menus */

static void offer(lm_files *f, const char **labels, lm_file_action action, const char *label)
{
	if (f->offered_count < LM_DIALOG_OPTIONS) {
		labels[f->offered_count] = label;
		f->offered[f->offered_count++] = action;
	}
}

static void sort_chosen(lm_app *app, int answer, int arg)
{
	(void)arg;
	if (answer == 0 || app->files == NULL)
		return;
	app->files->sort = (lm_sort)(answer - 1);
	lm_files_refresh(app);
}

static void put_on_clipboard(lm_app *app, int move)
{
	lm_files *f = app->files;
	clear_paths(&f->clipboard, &f->clipboard_count);
	for (size_t i = 0; i < f->target_count; i++)
		add_path(&f->clipboard, &f->clipboard_count, f->targets[i]);
	f->clipboard_move = move;
	clear_paths(&f->marks, &f->mark_count);
	char what[LM_LABEL_BYTES - 64], text[LM_LABEL_BYTES];
	things(f->clipboard[0], f->clipboard_count, what, sizeof what);
	snprintf(text, sizeof text, "To %s %s, open a folder and press Start", move ? "move" : "copy", what);
	lm_app_notify(app, text);
	lm_files_refresh(app);
}

/* An option of either menu chosen. */
static void chosen(lm_app *app, int answer, int arg)
{
	(void)arg;
	lm_files *f = app->files;
	lm_page *page = files_page(app);
	if (page == NULL || answer < 1 || answer > f->offered_count)
		return;
	const lm_file_action action = f->offered[answer - 1];
	if (action < FOLDER_PASTE && f->target_count == 0)
		return;
	/* One at a time: a second would only make both slower. */
	if (f->op && (action == FILE_DELETE || action == FOLDER_PASTE)) {
		lm_app_notify(app, "Wait for what's running to finish, or cancel it: Start, Show progress");
		return;
	}
	char target[LM_PATH_BYTES] = "", error[LM_LABEL_BYTES];
	if (f->target_count)
		snprintf(target, sizeof target, "%s", f->targets[0]);
	switch (action) {
	case FILE_OPEN:
		go_to(app, page, target, "");
		break;
	case FILE_VIEW:
		lm_photos_view_file(app, target);
		break;
	case FILE_EDIT:
		lm_editor_open(app, target);
		break;
	case FILE_START:
		if (lm_app_launch(app, target, error, sizeof error) != 0) {
			char text[LM_LABEL_BYTES * 2];
			snprintf(text, sizeof text, "Can't start %s: %s", name_of(target), error);
			lm_app_notify(app, text);
		}
		break;
	case FILE_COPY:
	case FILE_MOVE:
		put_on_clipboard(app, action == FILE_MOVE);
		break;
	case FILE_RENAME:
		lm_app_ask_text(app, "Rename", name_of(target), NAME_CHARS + 1, renamed, 0, target);
		break;
	case FILE_DELETE:
		ask_delete(app);
		break;
	case FILE_DETAILS:
		open_details(app);
		break;
	case FOLDER_PASTE:
		if (f->clipboard_count)
			ask_paste(app);
		break;
	case FOLDER_FORGET:
		clear_paths(&f->clipboard, &f->clipboard_count);
		fill_status(f, page);
		break;
	case FOLDER_NEW:
		lm_app_ask_text(app, "New folder", "New folder", NAME_CHARS + 1, folder_named, 0, f->path);
		break;
	case FOLDER_MARK_ALL:
		for (size_t i = 0; i < f->entry_count; i++) {
			entry_path(f, i, target, sizeof target);
			if (target[0] && !is_marked(f, target, NULL))
				add_path(&f->marks, &f->mark_count, target);
		}
		fill_files(app, page, NULL);
		break;
	case FOLDER_UNMARK_ALL:
		clear_paths(&f->marks, &f->mark_count);
		fill_files(app, page, NULL);
		break;
	case FOLDER_SORT: {
		static const char *const orders[] = { "Name", "Size, biggest first", "Date, newest first" };
		lm_dialog_menu(app, "Sort by", orders, 3, (int)f->sort, sort_chosen, 0);
		break;
	}
	case FOLDER_PROGRESS:
		f->op_shown = 0;
		f->op_start_ms = 0;
		break;
	}
}

/* Y's menu: for the marks, or the entry at index. */
static void open_actions(lm_app *app, int index, int use_marks)
{
	lm_files *f = app->files;
	const char *labels[LM_DIALOG_OPTIONS];
	char title[LM_LABEL_BYTES];
	f->offered_count = 0;
	clear_paths(&f->targets, &f->target_count);
	if (f->path[0] == '\0')
		return;
	if (use_marks && f->mark_count) {
		for (size_t i = 0; i < f->mark_count; i++)
			add_path(&f->targets, &f->target_count, f->marks[i]);
		if (f->target_count == 0)
			return;
		snprintf(title, sizeof title, "%u marked", (unsigned)f->mark_count);
	} else {
		if (index < 0 || (size_t)index >= f->entry_count)
			return;
		const entry *e = &f->entries[index];
		char full[LM_PATH_BYTES];
		entry_path(f, (size_t)index, full, sizeof full);
		if (full[0] == '\0' || add_path(&f->targets, &f->target_count, full) != 0)
			return;
		snprintf(title, sizeof title, "%s", e->name);
		if (e->dir)
			offer(f, labels, FILE_OPEN, "Open");
		else if (lm_photos_is_image(e->name))
			offer(f, labels, FILE_VIEW, "View");
		else if (is_program(e->name))
			offer(f, labels, FILE_START, "Start it");
		else if (looks_like_text(full, e->size))
			offer(f, labels, FILE_EDIT, "Edit as text");
	}
	offer(f, labels, FILE_COPY, "Copy");
	offer(f, labels, FILE_MOVE, "Move");
	if (f->target_count == 1)
		offer(f, labels, FILE_RENAME, "Rename");
	offer(f, labels, FILE_DELETE, "Delete");
	offer(f, labels, FILE_DETAILS, "Details");
	lm_dialog_menu(app, title, labels, f->offered_count, 0, chosen, 0);
}

int lm_files_menu(lm_app *app, lm_page *page)
{
	lm_files *f = app->files;
	if (page->kind != LM_PAGE_FILES || f == NULL)
		return 0;
	const char *labels[LM_DIALOG_OPTIONS];
	char put[LM_DIALOG_BUTTON_BYTES], forget[LM_DIALOG_BUTTON_BYTES];
	f->offered_count = 0;
	if (f->path[0]) {
		if (f->clipboard_count) {
			char what[LM_LABEL_BYTES];
			const char *const verb = f->clipboard_move ? "Move" : "Copy";
			things(f->clipboard[0], f->clipboard_count, what, sizeof what);
			snprintf(put, sizeof put, strlen(what) > 24 ? "%s %.21s... here" : "%s %s here", verb, what);
			snprintf(forget, sizeof forget, "Don't %s after all", f->clipboard_move ? "move" : "copy");
			offer(f, labels, FOLDER_PASTE, put);
			offer(f, labels, FOLDER_FORGET, forget);
		}
		offer(f, labels, FOLDER_NEW, "New folder");
		if (f->entry_count)
			offer(f, labels, FOLDER_MARK_ALL, "Mark all");
		if (f->mark_count)
			offer(f, labels, FOLDER_UNMARK_ALL, "Unmark all");
		offer(f, labels, FOLDER_SORT, "Sort by");
	}
	if (f->op)
		offer(f, labels, FOLDER_PROGRESS, "Show progress");
	if (f->offered_count)
		lm_dialog_menu(app, f->path[0] && name_of(f->path)[0] ? name_of(f->path) : page->title, labels, f->offered_count, 0, chosen, 0);
	return 1;
}

int lm_files_activate(lm_app *app, lm_page *page, const lm_item *item)
{
	lm_files *f = app->files;
	if (item->action == LM_ACT_FILES) {
		lm_files_open(app);
		return 1;
	}
	if (item->action != LM_ACT_FILE)
		return 0;
	if (f == NULL || item->arg < 0 || (size_t)item->arg >= f->entry_count)
		return 1;
	const entry *e = &f->entries[item->arg];
	char full[LM_PATH_BYTES];
	entry_path(f, (size_t)item->arg, full, sizeof full);
	if (full[0] == '\0')
		lm_app_notify(app, "Its path is too long");
	else if (e->dir)
		go_to(app, page, full, "");
	else if (lm_photos_is_image(e->name))
		lm_photos_view_file(app, full);
	else if (!is_program(e->name) && looks_like_text(full, e->size))
		lm_editor_open(app, full);
	else
		/* Nothing opens it, or it would end Lumen: what can be done with it. The marks are for Y. */
		open_actions(app, item->arg, 0);
	return 1;
}

int lm_files_mark(lm_app *app, lm_page *page)
{
	lm_files *f = app->files;
	if (page->kind != LM_PAGE_FILES || f == NULL)
		return 0;
	if (f->path[0] == '\0' || page->count == 0)
		return 1;
	char full[LM_PATH_BYTES];
	entry_path(f, (size_t)page->items[page->selected].arg, full, sizeof full);
	size_t at = 0;
	if (is_marked(f, full, &at)) {
		memmove(f->marks[at], f->marks[at + 1], (f->mark_count - at - 1) * sizeof f->marks[0]);
		f->mark_count--;
	} else if (full[0]) {
		add_path(&f->marks, &f->mark_count, full);
	}
	fill_files(app, page, NULL);
	return 1;
}

int lm_files_actions(lm_app *app, lm_page *page)
{
	if (page->kind != LM_PAGE_FILES || app->files == NULL)
		return 0;
	open_actions(app, page->count ? page->items[page->selected].arg : -1, 1);
	return 1;
}

int lm_files_back(lm_app *app, lm_page *page)
{
	lm_files *f = app->files;
	if (f == NULL || page->kind != LM_PAGE_FILES)
		return 0;
	if (f->path[0] == '\0') {
		lm_app_close_page(app, page->id);
		files_closed(f);
		return 1;
	}
	char parent[LM_PATH_BYTES], name[LM_PATH_BYTES];
	if (lm_fileop_same_path(f->path, app->base) || lm_path_parent(f->path, parent, sizeof parent, name, sizeof name) != 0) {
		snprintf(name, sizeof name, "%s", f->path);
		parent[0] = '\0';
	}
	go_to(app, page, parent, name);
	return 1;
}

/* The progress */

/* Cancel is the first button; Hide, and B, leave it running. */
static void progress_answered(lm_app *app, int answer, int arg)
{
	(void)arg;
	lm_files *f = app->files;
	if (f == NULL)
		return;
	f->op_dialog = 0;
	if (f->op == NULL)
		return;
	if (answer == 1)
		lm_fileop_cancel(f->op);
	else
		lm_app_notify(app, "It carries on. Start in Files shows how far it is");
}

/* "1.2 GB of 7.0 GB · 24.0 MB a second · 4 min left". */
static void progress_text(lm_app *app, const lm_fileop_progress *p, char *out, size_t out_bytes)
{
	lm_files *f = app->files;
	char done_text[32], total_text[32];
	if (p->counting) {
		snprintf(out, out_bytes, "Counting: %u file%s so far", (unsigned)p->files_total, p->files_total == 1 ? "" : "s");
		return;
	}
	if (f->op_kind == LM_FILEOP_DELETE) {
		snprintf(out, out_bytes, "%u of %u files", (unsigned)p->files_done, (unsigned)p->files_total);
		return;
	}
	size_text(p->bytes_done, done_text, sizeof done_text);
	size_text(p->bytes_total, total_text, sizeof total_text);
	int length = snprintf(out, out_bytes, "%s of %s", done_text, total_text);
	if (f->op_speed_ms == 0) {
		f->op_speed_ms = app->now_ms;
		f->op_speed_bytes = p->bytes_done;
	}
	const uint64_t ms = app->now_ms - f->op_speed_ms;
	if (ms < OP_SPEED_MS || p->bytes_done <= f->op_speed_bytes || length < 0 || (size_t)length >= out_bytes)
		return;
	const uint64_t rate = (p->bytes_done - f->op_speed_bytes) * 1000 / ms;
	if (rate == 0)
		return;
	const uint64_t seconds = p->bytes_total > p->bytes_done ? (p->bytes_total - p->bytes_done) / rate : 0;
	char rate_text[32], left[32];
	size_text(rate, rate_text, sizeof rate_text);
	if (seconds >= 60)
		snprintf(left, sizeof left, "%u min left", (unsigned)((seconds + 30) / 60));
	else
		snprintf(left, sizeof left, "%u s left", (unsigned)seconds);
	snprintf(out + length, out_bytes - (size_t)length, " \xC2\xB7 %s a second \xC2\xB7 %s", rate_text, left);
}

static void show_progress(lm_app *app, const lm_fileop_progress *p)
{
	lm_files *f = app->files;
	if (!f->op_shown && app->now_ms - f->op_start_ms >= OP_DIALOG_MS && !p->cancelled) {
		static const char *const buttons[] = { "Cancel", "Hide" };
		f->op_dialog = lm_dialog_ask(app, f->op_title, "", buttons, 2, 1, progress_answered, 0);
		/* Another dialog is open: this one waits for it to close. */
		if (f->op_dialog == 0)
			return;
		f->op_shown = 1;
		snprintf(app->dialog.back, sizeof app->dialog.back, "hide");
		app->dialog.progress = 0;
	}
	lm_dialog *dialog = lm_dialog_find(app, f->op_dialog);
	if (dialog == NULL)
		return;
	char text[sizeof dialog->text], status[sizeof dialog->status];
	snprintf(text, sizeof text, "%s%s%s", f->op_where, f->op_where[0] ? "\n" : "", p->counting ? "" : p->current);
	progress_text(app, p, status, sizeof status);
	/* Deleting is by files, as its bytes take no time. */
	const uint64_t done = f->op_kind == LM_FILEOP_DELETE || p->bytes_total == 0 ? p->files_done : p->bytes_done;
	const uint64_t total = f->op_kind == LM_FILEOP_DELETE || p->bytes_total == 0 ? p->files_total : p->bytes_total;
	const int progress = p->counting || total == 0 ? 0 : (int)(done * LM_DIALOG_FULL / total);
	if (progress == dialog->progress && strcmp(text, dialog->text) == 0 && strcmp(status, dialog->status) == 0)
		return;
	dialog->progress = progress > LM_DIALOG_FULL ? LM_DIALOG_FULL : progress;
	snprintf(dialog->text, sizeof dialog->text, "%s", text);
	snprintf(dialog->status, sizeof dialog->status, "%s", status);
	dialog->version++;
}

/* Words that only wanted reading. */
static void read_it(lm_app *app, int answer, int arg)
{
	(void)app;
	(void)answer;
	(void)arg;
}

void lm_files_frame(lm_app *app)
{
	lm_files *f = app->files;
	if (f == NULL)
		return;
	lm_fileop_progress p;
	if (f->measure) {
		lm_fileop_progress_get(f->measure, &p);
		show_details(app, &p);
		if (p.done) {
			lm_fileop_free(f->measure);
			f->measure = NULL;
		}
	}
	if (f->op == NULL)
		return;
	lm_fileop_progress_get(f->op, &p);
	if (!p.done) {
		show_progress(app, &p);
		return;
	}
	lm_fileop_free(f->op);
	f->op = NULL;
	lm_dialog_close(app, f->op_dialog);
	f->op_dialog = 0;
	static const char *const done_words[] = { "Copied", "Moved", "Deleted" };
	char text[LM_LABEL_BYTES + 128], skipped[48] = "";
	if (p.skipped)
		snprintf(skipped, sizeof skipped, ", %u item%s skipped", (unsigned)p.skipped, p.skipped == 1 ? "" : "s");
	if (p.error[0])
		snprintf(text, sizeof text, "%s stopped: %s", f->op_title, p.error);
	else if (p.cancelled)
		snprintf(text, sizeof text, "Cancelled after %u of %u files", (unsigned)p.files_done, (unsigned)p.files_total);
	else
		snprintf(text, sizeof text, "%s %u file%s%s", done_words[f->op_kind], (unsigned)p.files_done, p.files_done == 1 ? "" : "s",
			skipped);
	lm_log("files: %s", text);
	if (p.error[0]) {
		/* Words worth more than the few seconds a notification has; when another dialog is open, that has to do. */
		static const char *const buttons[] = { "Close" };
		char title[LM_LABEL_BYTES + 16];
		snprintf(title, sizeof title, "%s stopped", f->op_title);
		const int id = lm_dialog_ask(app, title, p.error, buttons, 1, 0, read_it, 0);
		if (id == 0)
			lm_app_notify(app, text);
		else
			snprintf(app->dialog.back, sizeof app->dialog.back, "close");
	} else {
		lm_app_notify(app, text);
	}
	lm_files_refresh(app);
}

void lm_files_free(lm_app *app)
{
	files_free(app);
}
