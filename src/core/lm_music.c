#include "lm_music.h"

#include <ctype.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#include "lm_app.h"
#include "lm_decoder.h"
#include "lm_disc.h"
#include "lm_folders.h"
#include "lm_platform.h"
#include "lm_player.h"
#include "lm_tags.h"
#include "lm_visual.h"

enum {
	/* How deep under a music folder albums are looked for: <artist>\<album>\<disc> at most. */
	MAX_DEPTH = 3,
	MAX_ALBUMS = 4000,
	MAX_TRACKS = 500,
	/* Left and right on Now Playing move this far. */
	SEEK_MS = 10000,
};

typedef struct album {
	char name[LM_LABEL_BYTES];
	char artist[LM_LABEL_BYTES];
	char dir[LM_PATH_BYTES];
	/* Its picture, an image file: one in its folder (cover.jpg, folder.png, ...), or the one in its tracks' tags once
	 * copied out to cache\music; "" for none. */
	char art[LM_PATH_BYTES];
	/* The music files' names, by their names, or in their tags' track order once read; for a music CD, its tracks as
	 * "cdda:<number>". */
	char **files;
	size_t count;
	/* A music CD, its tracks' lengths in seconds. */
	int cd;
	uint32_t *seconds;
	/* Its tracks' titles, from their tags or a CD's details, and their artists, from their tags (NULL, or "", when not
	 * known); tags_read once the tracks' tags have been. */
	char **names;
	char **artists;
	int tags_read;
} album;

typedef struct lm_music {
	/* Lumen's folder, where cache\music keeps pictures copied out of tracks' tags. */
	char base[LM_PATH_BYTES];
	album *albums;
	size_t count;
	/* The album whose page is open, a copy, and that page. */
	album view;
	int view_page;
	/* What's playing: a copy of its album, and the titles its tracks show as. */
	album playing;
	char **titles;
	lm_player *player;
	lm_visual *visual;
	int music_page;
	int now_page;
	/* What the pages last showed, to remake them only when it changes. */
	lm_player_status shown;
	uint64_t shown_second;
} lm_music;

static lm_music *music_of(lm_app *app)
{
	if (app->music == NULL)
		app->music = calloc(1, sizeof(lm_music));
	return app->music;
}

void lm_music_add_root(lm_app *app, const char *folder)
{
	app->music_set = 1;
	if (*folder == '\0')
		return;
	if (app->music_root_count == LM_MAX_MUSIC_ROOTS) {
		lm_log("config: too many music folders, %s left out", folder);
		return;
	}
	snprintf(app->music_roots[app->music_root_count++], LM_PATH_BYTES, "%s", folder);
}

void lm_music_default_roots(lm_app *app)
{
	if (strcmp(lm_platform_name, "xbox360") == 0) {
		static const char *const roots[] = { "hdd:\\Music", "usb0:\\Music", "usb1:\\Music" };
		for (size_t i = 0; i < sizeof roots / sizeof roots[0]; i++)
			snprintf(app->music_roots[app->music_root_count++], LM_PATH_BYTES, "%s", roots[i]);
	} else if (strcmp(lm_platform_name, "xbox") == 0) {
		static const char *const roots[] = { "E:\\Music", "F:\\Music", "G:\\Music" };
		for (size_t i = 0; i < sizeof roots / sizeof roots[0]; i++)
			snprintf(app->music_roots[app->music_root_count++], LM_PATH_BYTES, "%s", roots[i]);
	} else if (lm_path_join(app->music_roots[0], LM_PATH_BYTES, app->base, "music") == 0) {
		app->music_root_count = 1;
	}
}

/* The album list */

static void free_album(album *a)
{
	for (size_t i = 0; i < a->count; i++)
		free(a->files[i]);
	free(a->files);
	free(a->seconds);
	if (a->names)
		for (size_t i = 0; i < a->count; i++)
			free(a->names[i]);
	free(a->names);
	if (a->artists)
		for (size_t i = 0; i < a->count; i++)
			free(a->artists[i]);
	free(a->artists);
	memset(a, 0, sizeof *a);
}

static char **copy_strings(char *const *from, size_t count)
{
	if (from == NULL)
		return NULL;
	char **to = calloc(count ? count : 1, sizeof *to);
	for (size_t i = 0; to && i < count; i++)
		to[i] = from[i] ? strdup(from[i]) : NULL;
	return to;
}

static int copy_album(album *to, const album *from)
{
	memset(to, 0, sizeof *to);
	memcpy(to->name, from->name, sizeof to->name);
	memcpy(to->artist, from->artist, sizeof to->artist);
	memcpy(to->dir, from->dir, sizeof to->dir);
	memcpy(to->art, from->art, sizeof to->art);
	to->cd = from->cd;
	to->tags_read = from->tags_read;
	to->files = calloc(from->count ? from->count : 1, sizeof *to->files);
	if (to->files == NULL)
		return -1;
	if (from->seconds) {
		to->seconds = calloc(from->count ? from->count : 1, sizeof *to->seconds);
		if (to->seconds == NULL) {
			free(to->files);
			to->files = NULL;
			return -1;
		}
		memcpy(to->seconds, from->seconds, from->count * sizeof *to->seconds);
	}
	to->names = copy_strings(from->names, from->count);
	to->artists = copy_strings(from->artists, from->count);
	for (size_t i = 0; i < from->count; i++) {
		to->files[i] = strdup(from->files[i]);
		if (to->files[i] == NULL) {
			to->count = i;
			free_album(to);
			return -1;
		}
	}
	to->count = from->count;
	return 0;
}

static void free_albums(lm_music *m)
{
	for (size_t i = 0; i < m->count; i++)
		free_album(&m->albums[i]);
	free(m->albums);
	m->albums = NULL;
	m->count = 0;
}

static int compare_names(const void *a, const void *b)
{
	return strcasecmp(*(char *const *)a, *(char *const *)b);
}

static int compare_albums(const void *a, const void *b)
{
	const album *x = a, *y = b;
	const int by_artist = strcasecmp(x->artist, y->artist);
	return by_artist ? by_artist : strcasecmp(x->name, y->name);
}

/* "Artist - Album" as a folder's name gives both; else the folder above names the artist, unless it's the music
 * folder itself. */
static void name_album(album *a, const char *name, const char *parent)
{
	const char *dash = strstr(name, " - ");
	if (dash && dash > name && dash[3]) {
		snprintf(a->artist, sizeof a->artist, "%.*s", (int)(dash - name), name);
		snprintf(a->name, sizeof a->name, "%s", dash + 3);
	} else {
		snprintf(a->name, sizeof a->name, "%s", name);
		snprintf(a->artist, sizeof a->artist, "%s", parent ? parent : "");
	}
}

static const char *last_part(const char *path)
{
	const char *slash = strrchr(path, lm_sep);
	return slash && slash[1] ? slash + 1 : path;
}

/* An album's picture in its folder, by name, the more likely first: 0 for none, else how good a match (1 best). */
static int art_rank(const char *name)
{
	static const char *const names[] = { "cover", "folder", "front", "album", "albumart" };
	const char *dot = strrchr(name, '.');
	if (dot == NULL || (strcasecmp(dot, ".jpg") != 0 && strcasecmp(dot, ".jpeg") != 0 && strcasecmp(dot, ".png") != 0))
		return 0;
	for (size_t i = 0; i < sizeof names / sizeof names[0]; i++)
		if (strlen(names[i]) == (size_t)(dot - name) && strncasecmp(name, names[i], (size_t)(dot - name)) == 0)
			return (int)i + 1;
	return 0;
}

/* Where an album's picture copied out of its tracks' tags goes: cache\music\<its folder's hash><ext>. */
static int tag_art_path(const lm_music *m, const char *dir, const char *ext, char *out, size_t bytes)
{
	uint64_t hash = 0xCBF29CE484222325ull;
	for (const unsigned char *p = (const unsigned char *)dir; *p; p++)
		hash = (hash ^ *p) * 0x100000001B3ull;
	char name[40], cache[LM_PATH_BYTES], music[LM_PATH_BYTES];
	snprintf(name, sizeof name, "%016llX%s", (unsigned long long)hash, ext);
	return lm_path_join(cache, sizeof cache, m->base, "cache") != 0 ||
		lm_path_join(music, sizeof music, cache, "music") != 0 || lm_path_join(out, bytes, music, name) != 0 ? -1 : 0;
}

static int is_file(const char *path)
{
	struct stat info;
	return stat(path, &info) == 0 && S_ISREG(info.st_mode);
}

/* What the album's first track's tags say of it: its name and artist (the album's artist over the track's), the disc
 * when the folder is one of several; and its picture copied out before, when its folder has none. */
static void tag_album(lm_music *m, album *a)
{
	char path[LM_PATH_BYTES];
	lm_tags tags;
	if (a->count && lm_path_join(path, sizeof path, a->dir, a->files[0]) == 0 && lm_tags_read(path, &tags) == 0) {
		const char *folder = last_part(a->dir);
		const int disc_folder = strncasecmp(folder, "disc", 4) == 0 || strncasecmp(folder, "cd", 2) == 0;
		if (tags.album[0] && disc_folder && tags.disc)
			snprintf(a->name, sizeof a->name, "%s (disc %d)", tags.album, tags.disc);
		else if (tags.album[0])
			snprintf(a->name, sizeof a->name, "%s", tags.album);
		if (tags.album_artist[0] || tags.artist[0])
			snprintf(a->artist, sizeof a->artist, "%s", tags.album_artist[0] ? tags.album_artist : tags.artist);
	}
	for (size_t e = 0; !a->art[0] && e < 2; e++) {
		char cached[LM_PATH_BYTES];
		if (tag_art_path(m, a->dir, e ? ".png" : ".jpg", cached, sizeof cached) == 0 && is_file(cached))
			snprintf(a->art, sizeof a->art, "%s", cached);
	}
}

/* A folder's music files make it an album; its folders are looked in too. */
static void walk(lm_music *m, size_t *capacity, const char *dir, const char *parent, int depth)
{
	DIR *d = opendir(dir);
	if (d == NULL)
		return;
	album a;
	memset(&a, 0, sizeof a);
	size_t files_capacity = 0;
	char **folders = NULL;
	size_t folder_count = 0, folders_capacity = 0;
	int art = 0;
	struct dirent *entry;
	while ((entry = readdir(d)) != NULL) {
		if (entry->d_name[0] == '.')
			continue;
		char path[LM_PATH_BYTES];
		struct stat info;
		if (lm_path_join(path, sizeof path, dir, entry->d_name) != 0 || stat(path, &info) != 0)
			continue;
		if (S_ISDIR(info.st_mode)) {
			if (depth >= MAX_DEPTH)
				continue;
			if (folder_count == folders_capacity) {
				const size_t grown = folders_capacity ? folders_capacity * 2 : 8;
				char **more = realloc(folders, grown * sizeof *more);
				if (more == NULL)
					continue;
				folders = more;
				folders_capacity = grown;
			}
			char *copy = strdup(path);
			if (copy)
				folders[folder_count++] = copy;
		} else if (art_rank(entry->d_name) && (!art || art_rank(entry->d_name) < art)) {
			art = art_rank(entry->d_name);
			snprintf(a.art, sizeof a.art, "%s", path);
		} else if (lm_decoder_supports(entry->d_name) && a.count < MAX_TRACKS) {
			if (a.count == files_capacity) {
				const size_t grown = files_capacity ? files_capacity * 2 : 16;
				char **more = realloc(a.files, grown * sizeof *more);
				if (more == NULL)
					continue;
				a.files = more;
				files_capacity = grown;
			}
			char *copy = strdup(entry->d_name);
			if (copy)
				a.files[a.count++] = copy;
		}
	}
	closedir(d);
	if (a.count > 0 && m->count < MAX_ALBUMS) {
		if (m->count == *capacity) {
			const size_t grown = *capacity ? *capacity * 2 : 32;
			album *more = realloc(m->albums, grown * sizeof *more);
			if (more) {
				m->albums = more;
				*capacity = grown;
			}
		}
		if (m->count < *capacity) {
			qsort(a.files, a.count, sizeof *a.files, compare_names);
			snprintf(a.dir, sizeof a.dir, "%s", dir);
			name_album(&a, last_part(dir), parent);
			tag_album(m, &a);
			m->albums[m->count++] = a;
			memset(&a, 0, sizeof a);
		}
	}
	free_album(&a);
	/* Folders in an album are its discs or extras, named for it: their artist is the album's. */
	const char *name = last_part(dir);
	for (size_t i = 0; i < folder_count; i++) {
		walk(m, capacity, folders[i], depth == 0 ? NULL : name, depth + 1);
		free(folders[i]);
	}
	free(folders);
}

static void scan(lm_app *app, lm_music *m)
{
	const uint64_t start = lm_now_ms();
	snprintf(m->base, sizeof m->base, "%s", app->base);
	free_albums(m);
	size_t capacity = 0;
	for (size_t i = 0; i < app->music_root_count; i++)
		walk(m, &capacity, app->music_roots[i], NULL, 0);
	if (m->count > 1)
		qsort(m->albums, m->count, sizeof *m->albums, compare_albums);
	lm_log("music: %u albums in %u folders, in %u ms", (unsigned)m->count, (unsigned)app->music_root_count,
		(unsigned)(lm_now_ms() - start));
}

/* A file's name as a track's title: without its extension, or a track number before it ("01 - ", "01. ", "1 "). */
static void track_title(char *out, size_t bytes, const char *file)
{
	const char *start = file;
	const char *p = file;
	while (isdigit((unsigned char)*p))
		p++;
	if (p > file && p - file <= 3) {
		const char *rest = p;
		while (*rest == ' ' || *rest == '-' || *rest == '.' || *rest == '_')
			rest++;
		if (rest > p && *rest && strchr(rest, '.') != rest)
			start = rest;
	}
	const char *dot = strrchr(start, '.');
	const int length = dot && dot > start ? (int)(dot - start) : (int)strlen(start);
	snprintf(out, bytes, "%.*s", length, start);
}

/* A music CD's track's title, from "cdda:<number>". */
static void cd_title(char *out, size_t bytes, const char *file)
{
	snprintf(out, bytes, "Track %ld", strtol(file + 5, NULL, 10));
}

static void album_title(const album *a, size_t i, char *out, size_t bytes)
{
	if (a->names && a->names[i] && a->names[i][0])
		snprintf(out, bytes, "%s", a->names[i]);
	else if (a->cd)
		cd_title(out, bytes, a->files[i]);
	else
		track_title(out, bytes, a->files[i]);
}

/* The music CD in the drive, or 0 tracks. */
static int disc_tracks(lm_app *app, lm_disc_info *disc)
{
	memset(disc, 0, sizeof *disc);
	if (app->disc)
		lm_disc_current(app->disc, disc);
	return disc->kind == LM_DISC_AUDIO ? disc->track_count : 0;
}

static void format_time(char *out, size_t bytes, uint64_t ms)
{
	const unsigned seconds = (unsigned)(ms / 1000);
	if (seconds >= 3600)
		snprintf(out, bytes, "%u:%02u:%02u", seconds / 3600, seconds / 60 % 60, seconds % 60);
	else
		snprintf(out, bytes, "%u:%02u", seconds / 60, seconds % 60);
}

/* Pages */

static const char *playing_title(lm_music *m, const lm_player_status *s)
{
	if (s->track < 0 || (size_t)s->track >= m->playing.count || m->titles == NULL)
		return "";
	return m->titles[s->track];
}

static const char *state_name(lm_player_state state)
{
	return state == LM_PLAYER_PLAYING ? "Playing" : state == LM_PLAYER_PAUSED ? "Paused" : "Stopped";
}

static void fill_music(lm_app *app, lm_music *m, lm_page *page)
{
	/* The selection stays on its album as the Now playing row comes or goes. */
	const int had_now = page->count > 0 && page->items[0].action == LM_ACT_MUSIC_NOW;
	size_t selected = page->selected;
	lm_page_clear(page);
	if (m->player) {
		lm_player_status s;
		lm_player_status_get(m->player, &s);
		if (s.state != LM_PLAYER_STOPPED) {
			char label[LM_LABEL_BYTES];
			snprintf(label, sizeof label, "Now playing: %s", playing_title(m, &s));
			lm_page_add(page, label, state_name(s.state), LM_ACT_MUSIC_NOW, 0);
		}
	}
	lm_disc_info *disc = malloc(sizeof *disc);
	const int cd_tracks = disc ? disc_tracks(app, disc) : 0;
	free(disc);
	if (cd_tracks > 0) {
		char detail[32];
		snprintf(detail, sizeof detail, "%d track%s", cd_tracks, cd_tracks == 1 ? "" : "s");
		lm_page_add(page, "Music CD", detail, LM_ACT_MUSIC_CD, 0);
	}
	for (size_t i = 0; i < m->count; i++) {
		const album *a = &m->albums[i];
		char detail[LM_LABEL_BYTES];
		snprintf(detail, sizeof detail, "%s%s%u track%s", a->artist, a->artist[0] ? " · " : "", (unsigned)a->count,
			a->count == 1 ? "" : "s");
		lm_item *item = lm_page_add(page, a->name, detail, LM_ACT_MUSIC_ALBUM, (int)i);
		if (item && a->art[0])
			item->image = lm_page_add_image(page, a->art);
	}
	/* Where albums are looked for, last: with none found, it says where. */
	char text[LM_LABEL_BYTES] = "";
	if (m->count == 0 && cd_tracks == 0) {
		for (size_t i = 0; i < app->music_root_count && strlen(text) + 3 < sizeof text; i++) {
			const size_t used = strlen(text);
			snprintf(text + used, sizeof text - used, "%s%s", i ? ", " : "", app->music_roots[i]);
		}
		lm_page_add(page, "No albums yet", "folders of MP3, FLAC, OGG or WAV files", LM_ACT_NONE, 0);
	} else {
		snprintf(text, sizeof text, "%u folder%s", (unsigned)app->music_root_count, app->music_root_count == 1 ? "" : "s");
	}
	lm_settings_add_entries(app, page, LM_AREA_MUSIC);
	lm_page_add(page, "Music folders", text[0] ? text : "none", LM_ACT_MUSIC_FOLDERS, 0);
	const int has_now = page->count > 0 && page->items[0].action == LM_ACT_MUSIC_NOW;
	if (has_now && !had_now)
		selected++;
	else if (!has_now && had_now && selected > 0)
		selected--;
	page->selected = selected < page->count ? selected : 0;
}

static void fill_now(lm_music *m, lm_page *page, const lm_player_status *s)
{
	lm_page_clear(page);
	char label[LM_LABEL_BYTES], detail[LM_LABEL_BYTES], position[32], length[32];
	format_time(position, sizeof position, s->position_ms);
	if (s->length_ms) {
		format_time(length, sizeof length, s->length_ms);
		snprintf(detail, sizeof detail, "%s / %s", position, length);
	} else {
		snprintf(detail, sizeof detail, "%s", position);
	}
	lm_page_add(page, s->state == LM_PLAYER_STOPPED ? "Nothing playing" : playing_title(m, s), detail, LM_ACT_NONE,
		0);
	lm_page_add(page, m->playing.artist[0] ? m->playing.artist : m->playing.name, m->playing.artist[0] ?
		m->playing.name : "", LM_ACT_NONE, 0);
	if (s->track >= 0)
		snprintf(label, sizeof label, "Track %d of %d", s->track + 1, s->count);
	else
		snprintf(label, sizeof label, "%d track%s", s->count, s->count == 1 ? "" : "s");
	snprintf(detail, sizeof detail, "%s%s", state_name(s->state), s->shuffle ? " · shuffle" : "");
	lm_page_add(page, label, detail, LM_ACT_NONE, 0);
	lm_page_add(page, "Visualizer", m->visual ? lm_visual_preset_name(m->visual) : "", LM_ACT_NONE, 0);
	if (s->error[0]) {
		snprintf(label, sizeof label, "A track couldn't play: %s", s->error);
		lm_page_add(page, label, "", LM_ACT_NONE, 0);
	}
	page->selected = 0;
}

static void open_now(lm_app *app, lm_music *m)
{
	lm_page *existing = lm_app_find_page(app, m->now_page);
	if (existing)
		lm_app_close_page(app, existing->id);
	lm_page *page = lm_app_push_page(app, "Now Playing", 0);
	if (page == NULL)
		return;
	page->kind = LM_PAGE_PLAYER;
	m->now_page = page->id;
	if (m->visual == NULL)
		m->visual = lm_visual_open();
	lm_player_status s;
	memset(&s, 0, sizeof s);
	if (m->player)
		lm_player_status_get(m->player, &s);
	fill_now(m, page, &s);
	m->shown = s;
	m->shown_second = s.position_ms / 1000;
}

/* The album in m->view, on a page of its own. */
static void show_view(lm_app *app, lm_music *m)
{
	lm_page *page = lm_app_push_page(app, m->view.name, 0);
	if (page == NULL)
		return;
	m->view_page = page->id;
	snprintf(page->picture, sizeof page->picture, "%s", m->view.art);
	lm_page_add(page, "Play", m->view.artist, LM_ACT_MUSIC_PLAY, 0);
	lm_page_add(page, "Shuffle", "", LM_ACT_MUSIC_SHUFFLE, 0);
	for (size_t i = 0; i < m->view.count; i++) {
		char title[LM_LABEL_BYTES], detail[LM_LABEL_BYTES];
		album_title(&m->view, i, title, sizeof title);
		/* A track's artist when it isn't the album's, as on a compilation. */
		const char *artist = m->view.artists ? m->view.artists[i] : NULL;
		const int other = artist && artist[0] && strcasecmp(artist, m->view.artist) != 0;
		if (m->view.seconds)
			format_time(detail, sizeof detail, (uint64_t)m->view.seconds[i] * 1000);
		else if (other)
			snprintf(detail, sizeof detail, "%s \xC2\xB7 %u", artist, (unsigned)i + 1);
		else
			snprintf(detail, sizeof detail, "%u", (unsigned)i + 1);
		lm_page_add(page, title, detail, LM_ACT_MUSIC_PLAY, (int)i);
	}
}

/* A track's place, from its tags, for putting an album in order. */
typedef struct track_order {
	size_t index;
	int disc, track;
} track_order;

static int by_disc_and_track(const void *x, const void *y)
{
	const track_order *a = x, *b = y;
	if (a->disc != b->disc)
		return a->disc - b->disc;
	if (a->track != b->track)
		return a->track - b->track;
	return a->index < b->index ? -1 : a->index > b->index;
}

/* Each track's tags read, as its page opens: their titles and artists; the tracks put in their tags' order when every
 * one has a track number; and, for an album whose folder has no picture, the first picture in its tracks' tags copied
 * out to cache\music, as it then is for the albums' list too. */
static void read_tracks(lm_music *m, album *a, album *listed)
{
	if (a->cd || a->tags_read || a->count == 0)
		return;
	a->tags_read = listed->tags_read = 1;
	a->names = calloc(a->count, sizeof *a->names);
	a->artists = calloc(a->count, sizeof *a->artists);
	track_order *order = calloc(a->count, sizeof *order);
	if (a->names == NULL || a->artists == NULL || order == NULL) {
		free(order);
		return;
	}
	int numbered = 1;
	const uint64_t start = lm_now_ms();
	for (size_t i = 0; i < a->count; i++) {
		char path[LM_PATH_BYTES];
		lm_tags tags;
		order[i].index = i;
		if (lm_path_join(path, sizeof path, a->dir, a->files[i]) != 0 || lm_tags_read(path, &tags) != 0) {
			numbered = 0;
			continue;
		}
		a->names[i] = tags.title[0] ? strdup(tags.title) : NULL;
		a->artists[i] = tags.artist[0] ? strdup(tags.artist) : NULL;
		order[i].disc = tags.disc;
		order[i].track = tags.track;
		numbered = numbered && tags.track;
		if (!a->art[0] && tags.picture_bytes) {
			char out[LM_PATH_BYTES], cache[LM_PATH_BYTES], music[LM_PATH_BYTES];
			if (tag_art_path(m, a->dir, tags.picture_ext, out, sizeof out) == 0 &&
				lm_path_join(cache, sizeof cache, m->base, "cache") == 0 &&
				lm_path_join(music, sizeof music, cache, "music") == 0) {
				mkdir(cache, 0755);
				mkdir(music, 0755);
				if (lm_tags_save_picture(path, &tags, out) == 0) {
					snprintf(a->art, sizeof a->art, "%s", out);
					snprintf(listed->art, sizeof listed->art, "%s", out);
					lm_log("music: %s's picture, from %s's tags", a->name, a->files[i]);
				}
			}
		}
	}
	if (numbered && a->count > 1) {
		qsort(order, a->count, sizeof *order, by_disc_and_track);
		char **files = malloc(a->count * sizeof *files), **names = malloc(a->count * sizeof *names),
			 **artists = malloc(a->count * sizeof *artists);
		if (files && names && artists) {
			for (size_t i = 0; i < a->count; i++) {
				files[i] = a->files[order[i].index];
				names[i] = a->names[order[i].index];
				artists[i] = a->artists[order[i].index];
			}
			memcpy(a->files, files, a->count * sizeof *files);
			memcpy(a->names, names, a->count * sizeof *names);
			memcpy(a->artists, artists, a->count * sizeof *artists);
		}
		free(files);
		free(names);
		free(artists);
	}
	free(order);
	lm_log("music: %s's %u tracks' tags read in %u ms%s", a->name, (unsigned)a->count, (unsigned)(lm_now_ms() - start),
		numbered ? ", in their order" : "");
}

static void open_album(lm_app *app, lm_music *m, size_t index)
{
	if (index >= m->count)
		return;
	free_album(&m->view);
	if (copy_album(&m->view, &m->albums[index]) != 0)
		return;
	read_tracks(m, &m->view, &m->albums[index]);
	show_view(app, m);
}

/* The music CD in the drive as an album: its tracks, and their lengths from its table of contents. */
static void open_cd(lm_app *app, lm_music *m)
{
	lm_disc_info *disc = malloc(sizeof *disc);
	const int count = disc ? disc_tracks(app, disc) : 0;
	free_album(&m->view);
	if (count > 0) {
		m->view.files = calloc((size_t)count, sizeof *m->view.files);
		m->view.seconds = calloc((size_t)count, sizeof *m->view.seconds);
	}
	if (count <= 0 || m->view.files == NULL || m->view.seconds == NULL) {
		free_album(&m->view);
		free(disc);
		lm_app_notify(app, "The music CD is out");
		return;
	}
	snprintf(m->view.name, sizeof m->view.name, "%s", app->cd.album[0] ? app->cd.album : "Music CD");
	snprintf(m->view.artist, sizeof m->view.artist, "%s", app->cd.artist);
	m->view.cd = 1;
	m->view.names = calloc((size_t)count, sizeof *m->view.names);
	for (int i = 0; i < count; i++) {
		char file[16];
		snprintf(file, sizeof file, "cdda:%u", (unsigned)disc->tracks[i].number);
		m->view.files[i] = strdup(file);
		if (m->view.files[i] == NULL)
			break;
		m->view.seconds[i] = disc->tracks[i].sectors / 75;
		if (m->view.names && i < app->cd.title_count)
			m->view.names[i] = strdup(app->cd.titles[i]);
		m->view.count++;
	}
	free(disc);
	show_view(app, m);
}

/* The album whose page is open, played from track first; shuffled, from a random one. */
static void play_view(lm_app *app, lm_music *m, int first, int shuffle)
{
	if (m->view.count == 0)
		return;
	if (m->player == NULL)
		m->player = lm_player_open();
	if (m->player == NULL) {
		lm_app_notify(app, "The music player didn't start");
		return;
	}
	char **paths = calloc(m->view.count, sizeof *paths);
	char **titles = calloc(m->view.count, sizeof *titles);
	album copy;
	if (paths == NULL || titles == NULL || copy_album(&copy, &m->view) != 0) {
		free(paths);
		free(titles);
		return;
	}
	for (size_t i = 0; i < copy.count; i++) {
		paths[i] = malloc(LM_PATH_BYTES);
		titles[i] = malloc(LM_LABEL_BYTES);
		if (paths[i] && copy.cd)
			snprintf(paths[i], LM_PATH_BYTES, "%s", copy.files[i]);
		else if (paths[i] && lm_path_join(paths[i], LM_PATH_BYTES, copy.dir, copy.files[i]) != 0)
			paths[i][0] = '\0';
		if (titles[i])
			album_title(&copy, i, titles[i], LM_LABEL_BYTES);
	}
	int ok = 1;
	for (size_t i = 0; i < copy.count; i++)
		ok = ok && paths[i] && titles[i];
	if (ok) {
		if (m->titles)
			for (size_t i = 0; i < m->playing.count; i++)
				free(m->titles[i]);
		free(m->titles);
		free_album(&m->playing);
		m->playing = copy;
		m->titles = titles;
		if (shuffle)
			first = (int)((lm_now_ms() * 2654435761u) % copy.count);
		lm_player_shuffle(m->player, shuffle);
		lm_player_play(m->player, (const char *const *)paths, (int)copy.count, first);
		lm_log("music: %s, from track %d%s", copy.name, first + 1, shuffle ? ", shuffled" : "");
		lm_page *list = lm_app_find_page(app, m->music_page);
		if (list)
			fill_music(app, m, list);
		open_now(app, m);
	} else {
		free_album(&copy);
		for (size_t i = 0; i < m->view.count; i++)
			free(titles[i]);
		free(titles);
	}
	for (size_t i = 0; i < m->view.count; i++)
		free(paths[i]);
	free(paths);
}

void lm_music_open(lm_app *app)
{
	lm_music *m = music_of(app);
	if (m == NULL)
		return;
	scan(app, m);
	lm_page *page = lm_app_push_page(app, "Music", 0);
	if (page == NULL)
		return;
	m->music_page = page->id;
	fill_music(app, m, page);
}

void lm_music_rescan(lm_app *app)
{
	lm_music *m = music_of(app);
	if (m == NULL)
		return;
	scan(app, m);
	lm_page *page = lm_app_find_page(app, m->music_page);
	if (page)
		fill_music(app, m, page);
}

size_t lm_music_albums_in(lm_app *app, const char *folder)
{
	const lm_music *m = app->music;
	const size_t length = strlen(folder);
	size_t count = 0;
	for (size_t i = 0; m && i < m->count; i++)
		count += strncmp(m->albums[i].dir, folder, length) == 0 &&
			(m->albums[i].dir[length] == '\0' || m->albums[i].dir[length] == lm_sep);
	return count;
}

int lm_music_activate(lm_app *app, lm_page *page, const lm_item *item)
{
	(void)page;
	switch (item->action) {
	case LM_ACT_MUSIC:
		lm_music_open(app);
		return 1;
	case LM_ACT_MUSIC_ALBUM:
		if (app->music)
			open_album(app, app->music, (size_t)item->arg);
		return 1;
	case LM_ACT_MUSIC_PLAY:
		if (app->music)
			play_view(app, app->music, item->arg, 0);
		return 1;
	case LM_ACT_MUSIC_SHUFFLE:
		if (app->music)
			play_view(app, app->music, 0, 1);
		return 1;
	case LM_ACT_MUSIC_NOW:
		if (app->music)
			open_now(app, app->music);
		return 1;
	case LM_ACT_MUSIC_CD:
		if (app->music)
			open_cd(app, app->music);
		return 1;
	case LM_ACT_MUSIC_FOLDERS:
		lm_folders_open_music(app);
		return 1;
	default:
		return 0;
	}
}

int lm_music_press(lm_app *app, lm_page *page, unsigned pressed)
{
	lm_music *m = app->music;
	if (page->kind != LM_PAGE_PLAYER || m == NULL || m->player == NULL)
		return 0;
	if (pressed & LM_IN_A) {
		lm_player_pause(m->player);
	} else if (pressed & LM_IN_LB) {
		lm_player_previous(m->player);
	} else if (pressed & LM_IN_RB) {
		lm_player_next(m->player);
	} else if (pressed & LM_IN_LEFT) {
		lm_player_seek(m->player, -SEEK_MS);
	} else if (pressed & LM_IN_RIGHT) {
		lm_player_seek(m->player, SEEK_MS);
	} else if (pressed & LM_IN_X) {
		lm_player_status s;
		lm_player_status_get(m->player, &s);
		lm_player_shuffle(m->player, !s.shuffle);
	} else if (pressed & LM_IN_Y) {
		lm_player_stop(m->player);
	} else if (pressed & (LM_IN_UP | LM_IN_DOWN)) {
		if (m->visual) {
			lm_visual_preset(m->visual, (pressed & LM_IN_UP) ? -1 : 1);
			lm_log("music: visualizer %s", lm_visual_preset_name(m->visual));
			lm_player_status s;
			lm_player_status_get(m->player, &s);
			fill_now(m, page, &s);
		}
	} else {
		return 0;
	}
	return 1;
}

void lm_music_frame(lm_app *app)
{
	lm_music *m = app->music;
	if (m == NULL || m->player == NULL)
		return;
	lm_player_status s;
	lm_player_status_get(m->player, &s);
	const uint64_t second = s.position_ms / 1000;
	if (s.generation == m->shown.generation && s.state == m->shown.state && s.shuffle == m->shown.shuffle &&
		second == m->shown_second && s.length_ms == m->shown.length_ms && strcmp(s.error, m->shown.error) == 0)
		return;
	const int changed = s.generation != m->shown.generation || s.state != m->shown.state;
	m->shown = s;
	m->shown_second = second;
	lm_page *now = lm_app_find_page(app, m->now_page);
	if (now)
		fill_now(m, now, &s);
	lm_page *list = changed ? lm_app_find_page(app, m->music_page) : NULL;
	if (list)
		fill_music(app, m, list);
}

void lm_music_open_cd(lm_app *app)
{
	lm_music *m = music_of(app);
	if (m)
		open_cd(app, m);
}

void lm_music_disc_changed(lm_app *app)
{
	lm_music *m = app->music;
	if (m == NULL)
		return;
	lm_disc_info *disc = malloc(sizeof *disc);
	const int cd = disc ? disc_tracks(app, disc) : 0;
	free(disc);
	/* The CD that was playing is out. */
	if (m->playing.cd && cd == 0 && m->player)
		lm_player_stop(m->player);
	/* Its details came while it played: Now Playing names its tracks from them. */
	if (m->playing.cd && cd > 0 && app->cd.album[0]) {
		snprintf(m->playing.name, sizeof m->playing.name, "%s", app->cd.album);
		snprintf(m->playing.artist, sizeof m->playing.artist, "%s", app->cd.artist);
		for (size_t i = 0; m->titles && i < m->playing.count && (int)i < app->cd.title_count; i++) {
			char *title = strdup(app->cd.titles[i]);
			if (title) {
				free(m->titles[i]);
				m->titles[i] = title;
			}
		}
		m->shown.generation--;
	}
	lm_page *list = lm_app_find_page(app, m->music_page);
	if (list)
		fill_music(app, m, list);
}

const unsigned char *lm_music_visual(lm_app *app)
{
	lm_music *m = app->music;
	lm_page *top = lm_app_top(app);
	if (m == NULL || m->visual == NULL || top == NULL || top->id != m->now_page)
		return NULL;
	float samples[LM_VISUAL_SAMPLES];
	if (m->player)
		lm_player_samples(m->player, samples, LM_VISUAL_SAMPLES);
	else
		memset(samples, 0, sizeof samples);
	return lm_visual_frame(m->visual, samples, app->now_ms);
}

void lm_music_stop(lm_app *app)
{
	if (app->music == NULL || app->music->player == NULL)
		return;
	lm_player_status s;
	lm_player_status_get(app->music->player, &s);
	if (s.state == LM_PLAYER_STOPPED)
		return;
	lm_player_stop(app->music->player);
	lm_log("music: stopped, as a game starts");
}

void lm_music_free(lm_app *app)
{
	lm_music *m = app->music;
	if (m == NULL)
		return;
	lm_player_close(m->player);
	lm_visual_close(m->visual);
	free_albums(m);
	free_album(&m->view);
	if (m->titles)
		for (size_t i = 0; i < m->playing.count; i++)
			free(m->titles[i]);
	free(m->titles);
	free_album(&m->playing);
	free(m);
	app->music = NULL;
}
