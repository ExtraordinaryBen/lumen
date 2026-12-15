#include "lm_photos.h"

#include <ctype.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#include "lm_app.h"
#include "lm_config.h"
#include "lm_platform.h"

enum {
	/* How deep under a photo folder pictures are looked for: <folder>\<album>\<year> at most. */
	MAX_DEPTH = 3,
	/* The most pictures one list holds, and the most rows the Photos page shows of them. */
	MAX_PHOTOS = 4000,
	MAX_ROWS = 1500,
	/* A caption shows this long after the picture changes. */
	CAPTION_MS = 5000,
};

typedef struct lm_photos {
	char **paths;
	size_t count;
	size_t index;
	/* The caption: put away by A, shown again by a change. */
	int caption;
	/* The slideshow: on until Y or B stops it; the shell says when to go on. */
	int slideshow;
	uint64_t changed_ms;
	uint32_t version;
	char folder[LM_LABEL_BYTES];
} lm_photos;

/* Folders */

void lm_photos_add_root(lm_app *app, const char *folder)
{
	app->photos_set = 1;
	if (*folder == '\0')
		return;
	if (app->photo_root_count == LM_MAX_PHOTO_ROOTS) {
		lm_log("config: too many photo folders, %s left out", folder);
		return;
	}
	snprintf(app->photo_roots[app->photo_root_count++], LM_PATH_BYTES, "%s", folder);
}

void lm_photos_default_roots(lm_app *app)
{
	/* Lumen's own folder's photos, where a network deploy can put them (tools/deploy.py, docs/CONSOLE.md). */
	if (lm_path_join(app->photo_roots[0], LM_PATH_BYTES, app->base, "photos") == 0)
		app->photo_root_count = 1;
	if (strcmp(lm_platform_name, "xbox360") == 0) {
		static const char *const roots[] = { "hdd:\\Photos", "usb0:\\Photos", "usb1:\\Photos" };
		for (size_t i = 0; i < sizeof roots / sizeof roots[0]; i++)
			snprintf(app->photo_roots[app->photo_root_count++], LM_PATH_BYTES, "%s", roots[i]);
	}
}

void lm_photos_size_text(uint64_t bytes, char *out, size_t out_bytes)
{
	if (bytes < 1024)
		snprintf(out, out_bytes, "%u B", (unsigned)bytes);
	else if (bytes < 1024 * 1024)
		snprintf(out, out_bytes, "%u KB", (unsigned)((bytes + 512) / 1024));
	else
		snprintf(out, out_bytes, "%.1f MB", (double)bytes / (1024.0 * 1024.0));
}

/* The list */

int lm_photos_is_image(const char *name)
{
	static const char *const ENDINGS[] = { ".jpg", ".jpeg", ".png", ".gif", ".webp", ".bmp", ".tga" };
	const size_t length = strlen(name);
	for (size_t i = 0; i < sizeof ENDINGS / sizeof ENDINGS[0]; i++) {
		const size_t end = strlen(ENDINGS[i]);
		if (length > end && strcasecmp(name + length - end, ENDINGS[i]) == 0)
			return 1;
	}
	return 0;
}

/* Names in order as people read them: capitals and small letters alike, and numbers by their value, so IMG_9 comes
 * before IMG_10. */
static int natural_compare(const char *a, const char *b)
{
	while (*a && *b) {
		if (isdigit((unsigned char)*a) && isdigit((unsigned char)*b)) {
			while (*a == '0' && isdigit((unsigned char)a[1]))
				a++;
			while (*b == '0' && isdigit((unsigned char)b[1]))
				b++;
			const char *ea = a, *eb = b;
			while (isdigit((unsigned char)*ea))
				ea++;
			while (isdigit((unsigned char)*eb))
				eb++;
			if (ea - a != eb - b)
				return (ea - a) < (eb - b) ? -1 : 1;
			const int order = strncmp(a, b, (size_t)(ea - a));
			if (order)
				return order < 0 ? -1 : 1;
			a = ea;
			b = eb;
			continue;
		}
		const int x = tolower((unsigned char)*a), y = tolower((unsigned char)*b);
		if (x != y)
			return x < y ? -1 : 1;
		a++;
		b++;
	}
	return *a ? 1 : *b ? -1 : 0;
}

static int by_path(const void *a, const void *b)
{
	return natural_compare(*(char *const *)a, *(char *const *)b);
}

static void list_free(lm_photos *p)
{
	for (size_t i = 0; i < p->count; i++)
		free(p->paths[i]);
	free(p->paths);
	p->paths = NULL;
	p->count = 0;
}

static int list_add(lm_photos *p, size_t *capacity, const char *path)
{
	if (p->count >= MAX_PHOTOS)
		return -1;
	if (p->count == *capacity) {
		const size_t grown = *capacity ? *capacity * 2 : 64;
		char **more = realloc(p->paths, grown * sizeof *more);
		if (more == NULL)
			return -1;
		p->paths = more;
		*capacity = grown;
	}
	char *copy = strdup(path);
	if (copy == NULL)
		return -1;
	p->paths[p->count++] = copy;
	return 0;
}

/* The pictures in dir, and in the folders in it down to MAX_DEPTH. */
static void walk(lm_photos *p, size_t *capacity, const char *dir, int depth)
{
	DIR *d = opendir(dir);
	if (d == NULL)
		return;
	struct dirent *entry;
	while ((entry = readdir(d)) != NULL) {
		if (entry->d_name[0] == '.')
			continue;
		char path[LM_PATH_BYTES];
		struct stat info;
		if (lm_path_join(path, sizeof path, dir, entry->d_name) != 0 || stat(path, &info) != 0)
			continue;
		if (S_ISDIR(info.st_mode)) {
			if (depth < MAX_DEPTH)
				walk(p, capacity, path, depth + 1);
		} else if (lm_photos_is_image(entry->d_name) && list_add(p, capacity, path) != 0) {
			break;
		}
	}
	closedir(d);
}

static const char *last_part(const char *path)
{
	const char *slash = strrchr(path, lm_sep);
	return slash && slash[1] ? slash + 1 : path;
}

/* The folder part of path, up to its last separator. */
static void folder_of(const char *path, char *out, size_t bytes)
{
	const char *slash = strrchr(path, lm_sep);
	const size_t length = slash ? (size_t)(slash - path) : 0;
	snprintf(out, bytes, "%.*s", (int)length, path);
}

static lm_photos *state_of(lm_app *app)
{
	if (app->photos == NULL)
		app->photos = calloc(1, sizeof(lm_photos));
	return app->photos;
}

void lm_photos_free(lm_app *app)
{
	if (app->photos == NULL)
		return;
	list_free(app->photos);
	free(app->photos);
	app->photos = NULL;
}

/* The viewer */

static void touch(lm_app *app, lm_photos *p, int show)
{
	p->version++;
	if (show) {
		p->caption = 1;
		p->changed_ms = app->now_ms;
	}
}

static void open_viewer(lm_app *app, lm_photos *p, size_t index)
{
	if (index >= p->count)
		return;
	p->index = index;
	char folder[LM_PATH_BYTES];
	folder_of(p->paths[index], folder, sizeof folder);
	snprintf(p->folder, sizeof p->folder, "%s", last_part(folder));
	lm_page *page = lm_app_push_page(app, p->folder[0] ? p->folder : "Photos", 0);
	if (page == NULL)
		return;
	page->kind = LM_PAGE_PHOTO;
	touch(app, p, 1);
	lm_log("photos: %s, %u of %u", p->paths[index], (unsigned)index + 1, (unsigned)p->count);
}

void lm_photos_view_file(lm_app *app, const char *path)
{
	lm_photos *p = state_of(app);
	if (p == NULL)
		return;
	list_free(p);
	char folder[LM_PATH_BYTES];
	folder_of(path, folder, sizeof folder);
	size_t capacity = 0;
	/* The pictures beside it, not those in the folders under it. */
	DIR *d = opendir(folder);
	if (d) {
		struct dirent *entry;
		while ((entry = readdir(d)) != NULL) {
			char full[LM_PATH_BYTES];
			if (entry->d_name[0] != '.' && lm_photos_is_image(entry->d_name) &&
				lm_path_join(full, sizeof full, folder, entry->d_name) == 0)
				list_add(p, &capacity, full);
		}
		closedir(d);
	}
	if (p->count > 1)
		qsort(p->paths, p->count, sizeof *p->paths, by_path);
	size_t index = 0;
	for (size_t i = 0; i < p->count; i++)
		if (strcasecmp(p->paths[i], path) == 0)
			index = i;
	if (p->count == 0) {
		list_add(p, &capacity, path);
		index = 0;
	}
	open_viewer(app, p, index);
}

static void step(lm_app *app, lm_photos *p, long by)
{
	if (p->count == 0)
		return;
	p->index = (size_t)(((long)p->index + by + (long)p->count) % (long)p->count);
	/* In a slideshow the caption stays away unless A brings it. */
	touch(app, p, !p->slideshow);
	lm_log("photos: %s, %u of %u", p->paths[p->index], (unsigned)p->index + 1, (unsigned)p->count);
}

static int interval_seconds(const lm_app *app)
{
	return app->photo_interval ? app->photo_interval : 5;
}

void lm_photos_set_interval(lm_app *app, const char *value)
{
	const int seconds = atoi(value);
	if (seconds == 3 || seconds == 5 || seconds == 10 || seconds == 30)
		app->photo_interval = seconds;
	else
		lm_log("config: photo_interval = %s isn't 3, 5, 10 or 30; using 5", value);
}

/* X: the next interval, 3, 5, 10, 30 and round, saved to lumen.ini and told. */
static void cycle_interval(lm_app *app)
{
	static const int SECONDS[] = { 3, 5, 10, 30 };
	int next = SECONDS[0];
	for (size_t i = 0; i < sizeof SECONDS / sizeof *SECONDS; i++)
		if (SECONDS[i] == interval_seconds(app))
			next = SECONDS[(i + 1) % (sizeof SECONDS / sizeof *SECONDS)];
	app->photo_interval = next;
	char text[LM_LABEL_BYTES];
	snprintf(text, sizeof text, "%d", next);
	const char *value = text;
	if (lm_config_write(app->base, "photo_interval", &value, 1, "The slideshow's seconds a picture: 3, 5, 10 or 30.") != 0)
		lm_app_notify(app, "Couldn't save lumen.ini");
	snprintf(text, sizeof text, "Slideshow: %d s a picture", next);
	lm_app_notify(app, text);
	lm_log("photos: %s", text);
}

void lm_photos_advance(lm_app *app)
{
	lm_photos *p = app->photos;
	if (p == NULL || p->count < 2)
		return;
	step(app, p, 1);
}

int lm_photos_press(lm_app *app, lm_page *page, unsigned pressed)
{
	lm_photos *p = app->photos;
	if (page->kind != LM_PAGE_PHOTO || p == NULL)
		return 0;
	if (pressed & (LM_IN_LEFT | LM_IN_LB))
		step(app, p, -1);
	else if (pressed & (LM_IN_RIGHT | LM_IN_RB))
		step(app, p, 1);
	else if (pressed & LM_IN_A) {
		/* Put away while it shows, shown again when it doesn't. */
		const int showing = p->caption && app->now_ms - p->changed_ms < CAPTION_MS;
		p->caption = !showing;
		p->changed_ms = app->now_ms;
		p->version++;
	} else if (pressed & LM_IN_Y) {
		p->slideshow = !p->slideshow;
		/* The caption goes while it plays. */
		if (p->slideshow)
			p->caption = 0;
		p->version++;
		lm_log("photos: slideshow %s, %d s a picture", p->slideshow ? "on" : "off", interval_seconds(app));
	} else if (pressed & LM_IN_X) {
		cycle_interval(app);
	} else if ((pressed & LM_IN_B) && p->slideshow) {
		p->slideshow = 0;
		p->version++;
		lm_log("photos: slideshow off");
	} else {
		return 0;
	}
	return 1;
}

int lm_photos_view_get(lm_app *app, lm_photos_view *view)
{
	const lm_photos *p = app->photos;
	memset(view, 0, sizeof *view);
	if (p == NULL || p->count == 0)
		return 0;
	view->path = p->paths[p->index];
	view->folder = p->folder;
	view->index = p->index;
	view->count = p->count;
	view->caption = p->caption && app->now_ms - p->changed_ms < CAPTION_MS;
	view->slideshow = p->slideshow;
	view->interval_ms = (uint32_t)interval_seconds(app) * 1000u;
	view->version = p->version;
	return 1;
}

const char *lm_photos_path(lm_app *app, long index)
{
	const lm_photos *p = app->photos;
	if (p == NULL || p->count == 0)
		return NULL;
	return p->paths[(size_t)((index % (long)p->count + (long)p->count) % (long)p->count)];
}

/* The Photos page */

void lm_photos_open(lm_app *app)
{
	lm_photos *p = state_of(app);
	if (p == NULL)
		return;
	const uint64_t start = lm_now_ms();
	list_free(p);
	size_t capacity = 0;
	for (size_t i = 0; i < app->photo_root_count; i++)
		walk(p, &capacity, app->photo_roots[i], 0);
	if (p->count > 1)
		qsort(p->paths, p->count, sizeof *p->paths, by_path);
	lm_log("photos: %u pictures in %u folders, in %u ms", (unsigned)p->count, (unsigned)app->photo_root_count,
		(unsigned)(lm_now_ms() - start));
	lm_page *page = lm_app_push_page(app, "Photos", 0);
	if (page == NULL)
		return;
	for (size_t i = 0; i < p->count && i < MAX_ROWS; i++) {
		char folder[LM_PATH_BYTES], size_text[32] = "", detail[LM_LABEL_BYTES];
		struct stat info;
		folder_of(p->paths[i], folder, sizeof folder);
		if (stat(p->paths[i], &info) == 0)
			lm_photos_size_text((uint64_t)info.st_size, size_text, sizeof size_text);
		snprintf(detail, sizeof detail, "%s%s%s", last_part(folder), size_text[0] ? " \xC2\xB7 " : "", size_text);
		lm_page_add(page, last_part(p->paths[i]), detail, LM_ACT_PHOTO, (int)i);
	}
	if (p->count == 0) {
		char folders[LM_LABEL_BYTES] = "";
		for (size_t i = 0; i < app->photo_root_count && strlen(folders) + 3 < sizeof folders; i++) {
			const size_t used = strlen(folders);
			snprintf(folders + used, sizeof folders - used, "%s%s", i ? ", " : "", app->photo_roots[i]);
		}
		snprintf(page->empty, sizeof page->empty, "No pictures: JPEG, PNG, GIF, WebP, BMP and TGA files go in %s",
			folders[0] ? folders : "a photo folder (photos = in lumen.ini)");
	} else if (p->count > MAX_ROWS) {
		char text[LM_LABEL_BYTES];
		snprintf(text, sizeof text, "Showing the first %d of %u", MAX_ROWS, (unsigned)p->count);
		lm_app_notify(app, text);
	}
}

int lm_photos_activate(lm_app *app, lm_page *page, const lm_item *item)
{
	(void)page;
	switch (item->action) {
	case LM_ACT_PHOTOS:
		lm_photos_open(app);
		return 1;
	case LM_ACT_PHOTO:
		if (app->photos && item->arg >= 0)
			open_viewer(app, app->photos, (size_t)item->arg);
		return 1;
	default:
		return 0;
	}
}
