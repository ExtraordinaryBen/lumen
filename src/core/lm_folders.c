#include "lm_folders.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#include "lm_config.h"
#include "lm_music.h"
#include "lm_platform.h"

/* The kinds of folders: the games' (lumen.ini's scan lines) and the music's (its music lines). An item's arg holds its
 * kind and an index as kind * KIND_STEP + index. */
enum { KIND_GAMES, KIND_MUSIC, KIND_COUNT, KIND_STEP = 1000 };

typedef struct folder_kind {
	const char *title;
	const char *key;
	const char *comment;
	/* What's counted in each folder: "game", "album". */
	const char *thing;
} folder_kind;

static const folder_kind KINDS[KIND_COUNT] = {
	[KIND_GAMES] = { "Game folders", "scan",
		"Folders to look for games in, one per line; Menu > Games > Game folders changes them.", "game" },
	[KIND_MUSIC] = { "Music folders", "music",
		"Folders to look for albums in, one per line; Music > Music folders changes them.", "album" },
};

/* A kind's folders, how many, and how many there's room for. */
static char (*roots_of(lm_app *app, int kind, size_t **count, size_t *max))[LM_PATH_BYTES]
{
	if (kind == KIND_MUSIC) {
		*count = &app->music_root_count;
		*max = LM_MAX_MUSIC_ROOTS;
		return app->music_roots;
	}
	*count = &app->library.root_count;
	*max = LM_MAX_ROOTS;
	return app->library.roots;
}

/* The browser: the kind of folders it adds to, where it is (empty for the list of drives), the folders listed there,
 * and those marked, kept while it moves about so folders from anywhere can be added at once. */
typedef struct lm_browse {
	int kind;
	int page_id;
	char path[LM_PATH_BYTES];
	char (*entries)[LM_PATH_BYTES];
	size_t entry_count;
	char (*marks)[LM_PATH_BYTES];
	size_t mark_count;
} lm_browse;

static int same_path(const char *a, const char *b)
{
	/* FATX's names ignore case. */
	return strcmp(lm_platform_name, "xbox360") == 0 ? strcasecmp(a, b) == 0 : strcmp(a, b) == 0;
}

static int by_name(const void *a, const void *b)
{
	return strcasecmp((const char *)a, (const char *)b);
}

/* lumen.ini */

/* lumen.ini's lines for a kind's folders written again; "scan =" (or "music =") when there are none, so the defaults
 * aren't used. */
static int save_folders(lm_app *app, int kind)
{
	size_t *count, max;
	char(*roots)[LM_PATH_BYTES] = roots_of(app, kind, &count, &max);
	const char *values[LM_MAX_ROOTS];
	for (size_t i = 0; i < *count && i < LM_MAX_ROOTS; i++)
		values[i] = roots[i];
	if (lm_config_write(app->base, KINDS[kind].key, values, *count, KINDS[kind].comment) != 0)
		return -1;
	if (kind == KIND_MUSIC)
		app->music_set = 1;
	else
		app->scan_set = 1;
	lm_log("config: lumen.ini saved with %u %s folders", (unsigned)*count, KINDS[kind].key);
	return 0;
}

/* The Game folders page */

static lm_page *find_kind_page(lm_app *app, const char *title)
{
	for (size_t i = 0; i < app->depth; i++)
		if (!app->stack[i]->lua && strcmp(app->stack[i]->title, title) == 0)
			return app->stack[i];
	return NULL;
}

/* How many games, or albums, a folder holds. */
static size_t things_in(lm_app *app, int kind, const char *root)
{
	if (kind == KIND_MUSIC)
		return lm_music_albums_in(app, root);
	const size_t length = strlen(root);
	size_t games = 0;
	for (size_t g = 0; g < app->library.count; g++)
		if (strncmp(app->library.games[g].dir, root, length) == 0)
			games++;
	return games;
}

static void fill_folders(lm_app *app, lm_page *page, int kind)
{
	size_t *count, max;
	char(*roots)[LM_PATH_BYTES] = roots_of(app, kind, &count, &max);
	lm_page_clear(page);
	lm_page_add(page, "Add folders...", "", LM_ACT_FOLDER_ADD, kind);
	for (size_t i = 0; i < *count; i++) {
		const size_t things = things_in(app, kind, roots[i]);
		char detail[32];
		DIR *dir = opendir(roots[i]);
		if (dir) {
			closedir(dir);
			snprintf(detail, sizeof detail, "%u %s%s", (unsigned)things, KINDS[kind].thing, things == 1 ? "" : "s");
		} else {
			snprintf(detail, sizeof detail, "not there");
		}
		lm_page_add(page, roots[i], detail, LM_ACT_FOLDER, kind * KIND_STEP + (int)i);
	}
	if (page->selected >= page->count)
		page->selected = page->count - 1;
}

/* A kind's folders changed: lumen.ini saved, their page filled again, and the games or albums looked for again. */
static void folders_changed(lm_app *app, int kind)
{
	save_folders(app, kind);
	if (kind == KIND_MUSIC) {
		lm_music_rescan(app);
	} else {
		lm_app_rescan(app);
		lm_app_gameshare_restart(app);
	}
	lm_page *page = find_kind_page(app, KINDS[kind].title);
	if (page)
		fill_folders(app, page, kind);
}

static void open_kind(lm_app *app, int kind)
{
	lm_page *page = lm_app_push_page(app, KINDS[kind].title, 0);
	if (page)
		fill_folders(app, page, kind);
}

void lm_folders_open(lm_app *app)
{
	open_kind(app, KIND_GAMES);
}

void lm_folders_open_music(lm_app *app)
{
	open_kind(app, KIND_MUSIC);
}

static void ask_remove(lm_app *app, int arg)
{
	const int kind = arg / KIND_STEP, index = arg % KIND_STEP;
	size_t *count, max;
	char(*roots)[LM_PATH_BYTES] = roots_of(app, kind, &count, &max);
	if (index < 0 || (size_t)index >= *count)
		return;
	lm_page *page = lm_app_push_page(app, "Remove folder", 0);
	if (page == NULL)
		return;
	char label[LM_LABEL_BYTES];
	snprintf(label, sizeof label, "Stop looking in %s", roots[index]);
	lm_page_add(page, label, "", LM_ACT_FOLDER_REMOVE, arg);
	lm_page_add(page, "Keep it", "", LM_ACT_CLOSE, 0);
	page->selected = 1;
}

static void remove_folder(lm_app *app, lm_page *page, int arg)
{
	const int kind = arg / KIND_STEP, index = arg % KIND_STEP;
	size_t *count, max;
	char(*roots)[LM_PATH_BYTES] = roots_of(app, kind, &count, &max);
	lm_app_close_page(app, page->id);
	if (index < 0 || (size_t)index >= *count)
		return;
	char text[LM_LABEL_BYTES];
	snprintf(text, sizeof text, "No longer looking in %s", roots[index]);
	memmove(roots[index], roots[index + 1], (*count - (size_t)index - 1) * sizeof roots[0]);
	(*count)--;
	folders_changed(app, kind);
	lm_app_notify(app, text);
}

/* The browser */

static void browse_free(lm_app *app)
{
	if (app->browse == NULL)
		return;
	free(app->browse->entries);
	free(app->browse->marks);
	free(app->browse);
	app->browse = NULL;
}

static int is_marked(const lm_browse *b, const char *path, size_t *at)
{
	for (size_t i = 0; i < b->mark_count; i++) {
		if (same_path(b->marks[i], path)) {
			if (at)
				*at = i;
			return 1;
		}
	}
	return 0;
}

/* The folders where the browser is, or the drives, sorted by name. */
static void list_entries(lm_app *app, lm_browse *b)
{
	free(b->entries);
	b->entries = NULL;
	b->entry_count = 0;
	size_t capacity = 0;
	if (b->path[0] == '\0') {
		/* The drives there are, and on a PC Lumen's folder after them. */
		const int on_console = strcmp(lm_platform_name, "xbox360") == 0;
		const size_t count = lm_drive_count + (on_console ? 0 : 1);
		b->entries = calloc(count, sizeof *b->entries);
		for (size_t i = 0; b->entries && i < count; i++) {
			const char *drive = i < lm_drive_count ? lm_drives[i] : app->base;
			DIR *dir = opendir(drive);
			if (dir == NULL)
				continue;
			closedir(dir);
			snprintf(b->entries[b->entry_count++], LM_PATH_BYTES, "%s", drive);
		}
		return;
	}
	DIR *dir = opendir(b->path);
	if (dir == NULL)
		return;
	struct dirent *entry;
	while ((entry = readdir(dir)) != NULL) {
		char full[LM_PATH_BYTES];
		struct stat info;
		if (entry->d_name[0] == '.' || lm_path_join(full, sizeof full, b->path, entry->d_name) != 0 ||
			stat(full, &info) != 0 || !S_ISDIR(info.st_mode))
			continue;
		if (b->entry_count == capacity) {
			const size_t grown = capacity ? capacity * 2 : 32;
			char(*more)[LM_PATH_BYTES] = realloc(b->entries, grown * sizeof *more);
			if (more == NULL)
				break;
			b->entries = more;
			capacity = grown;
		}
		snprintf(b->entries[b->entry_count++], LM_PATH_BYTES, "%s", entry->d_name);
	}
	closedir(dir);
	if (b->entry_count > 1)
		qsort(b->entries, b->entry_count, sizeof *b->entries, by_name);
}

/* An entry's full path. */
static void entry_path(const lm_browse *b, size_t index, char *out, size_t out_bytes)
{
	if (b->path[0] == '\0')
		snprintf(out, out_bytes, "%s", b->entries[index]);
	else if (lm_path_join(out, out_bytes, b->path, b->entries[index]) != 0)
		out[0] = '\0';
}

/* The browser's page filled for where it is; the entry named select (or the first) selected. */
static void fill_browse(lm_app *app, lm_page *page, const char *select)
{
	lm_browse *b = app->browse;
	lm_page_clear(page);
	char label[LM_LABEL_BYTES];
	if (b->mark_count) {
		snprintf(label, sizeof label, "Add %u marked folder%s", (unsigned)b->mark_count, b->mark_count == 1 ? "" : "s");
		lm_page_add(page, label, "", LM_ACT_BROWSE_ADD_MARKED, 0);
	}
	if (b->path[0])
		lm_page_add(page, "Add this folder", b->path, LM_ACT_BROWSE_ADD_HERE, 0);
	/* The first folder, unless select names another. */
	page->selected = b->entry_count ? page->count : 0;
	for (size_t i = 0; i < b->entry_count; i++) {
		char full[LM_PATH_BYTES];
		entry_path(b, i, full, sizeof full);
		lm_page_add(page, b->entries[i], is_marked(b, full, NULL) ? "marked" : "", LM_ACT_BROWSE_ENTER, (int)i);
		if (select && strcmp(b->entries[i], select) == 0)
			page->selected = page->count - 1;
	}
	if (page->count && page->selected >= page->count)
		page->selected = page->count - 1;
	snprintf(page->empty, sizeof page->empty, "No folders here. B goes up.");
}

static void open_browse(lm_app *app, int kind)
{
	browse_free(app);
	app->browse = calloc(1, sizeof *app->browse);
	if (app->browse == NULL)
		return;
	app->browse->kind = kind >= 0 && kind < KIND_COUNT ? kind : KIND_GAMES;
	lm_page *page = lm_app_push_page(app, "Add folders", 0);
	if (page == NULL) {
		browse_free(app);
		return;
	}
	page->kind = LM_PAGE_BROWSE;
	app->browse->page_id = page->id;
	list_entries(app, app->browse);
	fill_browse(app, page, NULL);
}

static void browse_enter(lm_app *app, lm_page *page, int index)
{
	lm_browse *b = app->browse;
	if (b == NULL || index < 0 || (size_t)index >= b->entry_count)
		return;
	char full[LM_PATH_BYTES];
	entry_path(b, (size_t)index, full, sizeof full);
	if (full[0] == '\0')
		return;
	snprintf(b->path, sizeof b->path, "%s", full);
	list_entries(app, b);
	fill_browse(app, page, NULL);
}

/* Adds folders to a kind's, leaving out those there already; how many were added. */
static size_t add_folders(lm_app *app, int kind, char (*paths)[LM_PATH_BYTES], size_t count)
{
	size_t *root_count, max;
	char(*roots)[LM_PATH_BYTES] = roots_of(app, kind, &root_count, &max);
	size_t added = 0;
	for (size_t i = 0; i < count; i++) {
		int known = 0;
		for (size_t r = 0; r < *root_count && !known; r++)
			known = same_path(roots[r], paths[i]);
		if (known)
			continue;
		if (*root_count >= max) {
			lm_app_notify(app, "No room for more folders");
			break;
		}
		snprintf(roots[(*root_count)++], LM_PATH_BYTES, "%s", paths[i]);
		added++;
	}
	return added;
}

static void browse_add(lm_app *app, lm_page *page, int marked)
{
	lm_browse *b = app->browse;
	if (b == NULL)
		return;
	char here[1][LM_PATH_BYTES];
	snprintf(here[0], sizeof here[0], "%s", b->path);
	const int kind = b->kind;
	const size_t added = marked ? add_folders(app, kind, b->marks, b->mark_count) : add_folders(app, kind, here, 1);
	lm_app_close_page(app, page->id);
	browse_free(app);
	char text[LM_LABEL_BYTES];
	if (added == 0) {
		lm_app_notify(app, "Those folders are looked in already");
		return;
	}
	snprintf(text, sizeof text, "Added %u folder%s", (unsigned)added, added == 1 ? "" : "s");
	folders_changed(app, kind);
	lm_app_notify(app, text);
}

void lm_folders_mark(lm_app *app, lm_page *page)
{
	lm_browse *b = app->browse;
	if (b == NULL || page->count == 0 || page->items[page->selected].action != LM_ACT_BROWSE_ENTER)
		return;
	const int index = page->items[page->selected].arg;
	char full[LM_PATH_BYTES];
	entry_path(b, (size_t)index, full, sizeof full);
	size_t at = 0;
	if (is_marked(b, full, &at)) {
		memmove(b->marks[at], b->marks[at + 1], (b->mark_count - at - 1) * sizeof b->marks[0]);
		b->mark_count--;
	} else {
		char(*more)[LM_PATH_BYTES] = realloc(b->marks, (b->mark_count + 1) * sizeof *more);
		if (more == NULL)
			return;
		b->marks = more;
		snprintf(b->marks[b->mark_count++], LM_PATH_BYTES, "%s", full);
	}
	/* The same folder stays selected, though the "Add marked" item may come or go above it. */
	char name[LM_PATH_BYTES];
	snprintf(name, sizeof name, "%s", b->entries[index]);
	fill_browse(app, page, name);
}

int lm_folders_back(lm_app *app, lm_page *page)
{
	lm_browse *b = app->browse;
	if (page->kind != LM_PAGE_BROWSE || b == NULL)
		return 0;
	if (b->path[0] == '\0') {
		lm_app_close_page(app, page->id);
		browse_free(app);
		return 1;
	}
	/* Up a folder: the name left, to select it there. A drive's root, or a starting folder on a PC, goes back to the
	 * drives. */
	char came_from[LM_PATH_BYTES] = "", parent[LM_PATH_BYTES];
	if (same_path(b->path, app->base) || lm_path_parent(b->path, parent, sizeof parent, came_from, sizeof came_from) != 0) {
		snprintf(came_from, sizeof came_from, "%s", b->path);
		b->path[0] = '\0';
	} else {
		snprintf(b->path, sizeof b->path, "%s", parent);
	}
	list_entries(app, b);
	fill_browse(app, page, came_from);
	return 1;
}

int lm_folders_activate(lm_app *app, lm_page *page, const lm_item *item)
{
	switch (item->action) {
	case LM_ACT_FOLDERS:
		lm_folders_open(app);
		return 1;
	case LM_ACT_FOLDER:
		ask_remove(app, item->arg);
		return 1;
	case LM_ACT_FOLDER_REMOVE:
		remove_folder(app, page, item->arg);
		return 1;
	case LM_ACT_FOLDER_ADD:
		open_browse(app, item->arg);
		return 1;
	case LM_ACT_BROWSE_ENTER:
		browse_enter(app, page, item->arg);
		return 1;
	case LM_ACT_BROWSE_ADD_HERE:
		browse_add(app, page, 0);
		return 1;
	case LM_ACT_BROWSE_ADD_MARKED:
		browse_add(app, page, 1);
		return 1;
	case LM_ACT_CLOSE:
		lm_app_close_page(app, page->id);
		return 1;
	default:
		return 0;
	}
}

void lm_folders_free(lm_app *app)
{
	browse_free(app);
}
