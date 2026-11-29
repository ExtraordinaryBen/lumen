#include "lm_folders.h"

#include <ctype.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#include "lm_platform.h"

/* The browser: where it is (empty for the list of drives), the folders listed there, and those marked, kept while it
 * moves about so folders from anywhere can be added at once. */
typedef struct lm_browse {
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

static int is_scan_line(const char *line)
{
	while (isspace((unsigned char)*line))
		line++;
	if (strncmp(line, "scan", 4) != 0)
		return 0;
	line += 4;
	while (*line == ' ' || *line == '\t')
		line++;
	return *line == '=';
}

/* lumen.ini written again with the library's scan folders in place of its scan lines, every other line as it was;
 * an empty "scan =" when there are none, so the defaults aren't used. Written beside it, then renamed over it. */
static int save_scan(lm_app *app)
{
	char path[LM_PATH_BYTES], temp[LM_PATH_BYTES + 8];
	if (lm_path_join(path, sizeof path, app->base, "lumen.ini") != 0)
		return -1;
	snprintf(temp, sizeof temp, "%s.new", path);
	FILE *out = fopen(temp, "w");
	if (out == NULL) {
		lm_log("config: can't write %s", temp);
		return -1;
	}
	int written = 0;
	FILE *in = fopen(path, "r");
	char line[LM_PATH_BYTES + 64];
	while (in && fgets(line, sizeof line, in)) {
		if (!is_scan_line(line)) {
			fputs(line, out);
			continue;
		}
		if (written)
			continue;
		written = 1;
		for (size_t i = 0; i < app->library.root_count; i++)
			fprintf(out, "scan = %s\n", app->library.roots[i]);
		if (app->library.root_count == 0)
			fputs("scan =\n", out);
	}
	if (in)
		fclose(in);
	if (!written) {
		fputs("\n# Folders to look for games in, one per line; System > Game folders changes them.\n", out);
		for (size_t i = 0; i < app->library.root_count; i++)
			fprintf(out, "scan = %s\n", app->library.roots[i]);
		if (app->library.root_count == 0)
			fputs("scan =\n", out);
	}
	if (fclose(out) != 0) {
		remove(temp);
		lm_log("config: can't write %s", temp);
		return -1;
	}
	/* FATX won't rename over a file. */
	remove(path);
	if (rename(temp, path) != 0) {
		lm_log("config: can't rename %s to %s", temp, path);
		return -1;
	}
	app->scan_set = 1;
	lm_log("config: %s saved with %u scan folders", path, (unsigned)app->library.root_count);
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

static void fill_folders(lm_app *app, lm_page *page)
{
	lm_page_clear(page);
	lm_page_add(page, "Add folders...", "", LM_ACT_FOLDER_ADD, 0);
	for (size_t i = 0; i < app->library.root_count; i++) {
		const char *root = app->library.roots[i];
		const size_t length = strlen(root);
		size_t games = 0;
		for (size_t g = 0; g < app->library.count; g++)
			if (strncmp(app->library.games[g].dir, root, length) == 0)
				games++;
		char detail[32];
		DIR *dir = opendir(root);
		if (dir) {
			closedir(dir);
			snprintf(detail, sizeof detail, "%u game%s", (unsigned)games, games == 1 ? "" : "s");
		} else {
			snprintf(detail, sizeof detail, "not there");
		}
		lm_page_add(page, root, detail, LM_ACT_FOLDER, (int)i);
	}
	if (page->selected >= page->count)
		page->selected = page->count - 1;
}

/* The folders changed: lumen.ini saved, the Game folders page filled again, and the games scanned. */
static void folders_changed(lm_app *app)
{
	save_scan(app);
	lm_app_rescan(app);
	lm_page *page = find_kind_page(app, "Game folders");
	if (page)
		fill_folders(app, page);
}

void lm_folders_open(lm_app *app)
{
	lm_page *page = lm_app_push_page(app, "Game folders", 0);
	if (page)
		fill_folders(app, page);
}

static void ask_remove(lm_app *app, int index)
{
	if (index < 0 || (size_t)index >= app->library.root_count)
		return;
	lm_page *page = lm_app_push_page(app, "Remove folder", 0);
	if (page == NULL)
		return;
	char label[LM_LABEL_BYTES];
	snprintf(label, sizeof label, "Stop scanning %s", app->library.roots[index]);
	lm_page_add(page, label, "", LM_ACT_FOLDER_REMOVE, index);
	lm_page_add(page, "Keep it", "", LM_ACT_CLOSE, 0);
	page->selected = 1;
}

static void remove_folder(lm_app *app, lm_page *page, int index)
{
	lm_app_close_page(app, page->id);
	if (index < 0 || (size_t)index >= app->library.root_count)
		return;
	char text[LM_LABEL_BYTES];
	snprintf(text, sizeof text, "No longer scanning %s", app->library.roots[index]);
	memmove(app->library.roots[index], app->library.roots[index + 1],
		(app->library.root_count - (size_t)index - 1) * sizeof app->library.roots[0]);
	app->library.root_count--;
	folders_changed(app);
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
		/* The drives there are, and on a PC the root and Lumen's folder. */
		static const char *const console[] = { "hdd:\\", "usb0:\\", "usb1:\\", "usb2:\\", "dvd:\\" };
		const char *pc[] = { "/", app->base };
		const int on_console = strcmp(lm_platform_name, "xbox360") == 0;
		const char *const *drives = on_console ? console : pc;
		const size_t count = on_console ? sizeof console / sizeof console[0] : sizeof pc / sizeof pc[0];
		b->entries = calloc(count, sizeof *b->entries);
		for (size_t i = 0; b->entries && i < count; i++) {
			DIR *dir = opendir(drives[i]);
			if (dir == NULL)
				continue;
			closedir(dir);
			snprintf(b->entries[b->entry_count++], LM_PATH_BYTES, "%s", drives[i]);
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

static void open_browse(lm_app *app)
{
	browse_free(app);
	app->browse = calloc(1, sizeof *app->browse);
	if (app->browse == NULL)
		return;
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

/* Adds folders to the scan folders, leaving out those there already; how many were added. */
static size_t add_folders(lm_app *app, char (*paths)[LM_PATH_BYTES], size_t count)
{
	size_t added = 0;
	for (size_t i = 0; i < count; i++) {
		int known = 0;
		for (size_t r = 0; r < app->library.root_count && !known; r++)
			known = same_path(app->library.roots[r], paths[i]);
		if (known)
			continue;
		if (lm_library_add_root(&app->library, paths[i]) != 0) {
			lm_app_notify(app, "No room for more folders");
			break;
		}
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
	const size_t added = marked ? add_folders(app, b->marks, b->mark_count) : add_folders(app, here, 1);
	lm_app_close_page(app, page->id);
	browse_free(app);
	char text[LM_LABEL_BYTES];
	if (added == 0) {
		lm_app_notify(app, "Those folders are scanned already");
		return;
	}
	snprintf(text, sizeof text, "Added %u folder%s", (unsigned)added, added == 1 ? "" : "s");
	folders_changed(app);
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
	char came_from[LM_PATH_BYTES] = "";
	size_t length = strlen(b->path);
	const char *start = strchr(b->path, ':');
	const size_t root = start ? (size_t)(start - b->path) + 2 : 1;
	if (length <= root || same_path(b->path, app->base)) {
		snprintf(came_from, sizeof came_from, "%s", b->path);
		b->path[0] = '\0';
	} else {
		while (length > root && b->path[length - 1] == lm_sep)
			b->path[--length] = '\0';
		char *last = strrchr(b->path, lm_sep);
		snprintf(came_from, sizeof came_from, "%s", last ? last + 1 : b->path);
		if (last == NULL)
			b->path[0] = '\0';
		else if ((size_t)(last - b->path) + 1 <= root)
			last[1] = '\0';
		else
			*last = '\0';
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
		open_browse(app);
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
