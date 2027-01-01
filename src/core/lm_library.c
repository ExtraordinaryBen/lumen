#include "lm_library.h"

#include <ctype.h>
#include <dirent.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#include "lm_db.h"
#include "lm_platform.h"
#include "lm_stfs.h"
#include "lm_xbe.h"
#include "lm_xex.h"

int lm_path_join(char *out, size_t out_bytes, const char *dir, const char *name)
{
	const size_t dir_bytes = strlen(dir);
	const int ends_in_separator = dir_bytes > 0 && (dir[dir_bytes - 1] == lm_sep || dir[dir_bytes - 1] == ':');
	const int written = ends_in_separator ? snprintf(out, out_bytes, "%s%s", dir, name)
					      : snprintf(out, out_bytes, "%s%c%s", dir, lm_sep, name);
	return written >= 0 && (size_t)written < out_bytes ? 0 : -1;
}

int lm_path_parent(const char *path, char *parent, size_t parent_bytes, char *name, size_t name_bytes)
{
	/* The root: a drive's "hdd:\\", or "/". */
	const char *colon = strchr(path, ':');
	const size_t root = colon ? (size_t)(colon - path) + 2 : 1;
	size_t length = strlen(path);
	while (length > root && path[length - 1] == lm_sep)
		length--;
	if (length <= root)
		return -1;
	size_t last = length;
	while (last > 0 && path[last - 1] != lm_sep)
		last--;
	if (last == 0)
		return -1;
	if (name)
		snprintf(name, name_bytes, "%.*s", (int)(length - last), path + last);
	if (parent) {
		/* The separator kept when it's the root's. */
		const size_t keep = last - 1 < root ? last : last - 1;
		snprintf(parent, parent_bytes, "%.*s", (int)keep, path);
	}
	return 0;
}

int lm_library_add_root(lm_library *library, const char *root)
{
	if (library->root_count >= LM_MAX_ROOTS || strlen(root) >= LM_PATH_BYTES)
		return -1;
	snprintf(library->roots[library->root_count++], LM_PATH_BYTES, "%s", root);
	return 0;
}

static int is_dir(const char *path)
{
	struct stat info;
	return stat(path, &info) == 0 && S_ISDIR(info.st_mode);
}

static lm_game *next_slot(lm_library *library)
{
	if (library->count == library->capacity) {
		if (library->capacity >= LM_MAX_GAMES)
			return NULL;
		const size_t capacity = library->capacity ? library->capacity * 2 : 64;
		lm_game *games = realloc(library->games, capacity * sizeof *games);
		if (games == NULL)
			return NULL;
		library->games = games;
		library->capacity = capacity;
	}
	return &library->games[library->count];
}

static int by_path(const void *a, const void *b)
{
	return strcmp(((const lm_game *)a)->path, ((const lm_game *)b)->path);
}

/* Where the scan is: the last scan's games, sorted by path, to keep what was read from files that haven't changed. */
typedef struct scan {
	lm_library *library;
	const lm_game *previous;
	size_t previous_count;
	size_t found;
	int full;
} scan;

/* A title's name and icon from a game's file: into the database, or kept for it when a background scan has none. */
static void found_title(lm_library *library, uint32_t title_id, const char *name, const unsigned char *icon,
	size_t icon_bytes)
{
	if (library->db) {
		lm_db_set_title(library->db, title_id, name, LM_TITLE_FILE, icon, icon_bytes);
		return;
	}
	if (!library->collect)
		return;
	lm_found_title *found = realloc(library->found, (library->found_count + 1) * sizeof *found);
	if (found == NULL)
		return;
	library->found = found;
	lm_found_title *title = &found[library->found_count++];
	memset(title, 0, sizeof *title);
	title->title_id = title_id;
	snprintf(title->name, sizeof title->name, "%s", name);
	if (icon && icon_bytes && (title->icon = malloc(icon_bytes)) != NULL) {
		memcpy(title->icon, icon, icon_bytes);
		title->icon_bytes = icon_bytes;
	}
}

/* The game's details from its .xex's headers; 0 when it's a game, which a .xex always is. */
static int read_xex(lm_library *library, lm_game *game)
{
	lm_xex_info xex;
	char error[96];
	if (lm_xex_read(game->path, &xex, error, sizeof error) == 0) {
		game->title_id = xex.title_id;
		game->media_id = xex.media_id;
		game->version = xex.version;
		game->disc_number = xex.disc_number;
		game->disc_count = xex.disc_count;
		snprintf(game->given_name, sizeof game->given_name, "%s", xex.name);
		if (xex.name[0])
			found_title(library, xex.title_id, xex.name, xex.icon, xex.icon_bytes);
		if (!xex.name[0] && xex.encryption)
			lm_log("library: %s: title %08X, encrypted, so no name from it", game->folder, (unsigned)xex.title_id);
	} else {
		lm_log("library: %s: %s", game->path, error);
	}
	lm_xex_info_free(&xex);
	return 0;
}

/* The game's details from its default.xbe's certificate; its title image goes in lumen.db's icons, as a .xex's does. */
static int read_xbe(lm_library *library, lm_game *game)
{
	lm_xbe_info xbe;
	char error[96];
	game->kind = LM_GAME_XBE;
	if (lm_xbe_read(game->path, &xbe, error, sizeof error) != 0) {
		lm_log("library: %s: %s", game->path, error);
		return -1;
	}
	game->title_id = xbe.title_id;
	snprintf(game->given_name, sizeof game->given_name, "%s", xbe.name);
	if (xbe.name[0] && xbe.title_id)
		found_title(library, xbe.title_id, xbe.name, xbe.icon, xbe.icon_bytes);
	lm_xbe_info_free(&xbe);
	return 0;
}

/* The game's details from its package's header; 0 when it's a package of a game. */
static int read_package(lm_library *library, lm_game *game)
{
	lm_stfs_info package;
	char error[96];
	int result = -1;
	if (lm_stfs_read(game->path, &package, error, sizeof error) != 0) {
		lm_log("library: %s: %s", game->path, error);
	} else if (!lm_stfs_is_game(package.content_type)) {
		lm_log("library: %s: content type %08X, not a game", game->path, (unsigned)package.content_type);
	} else {
		game->kind = package.content_type == LM_CONTENT_GOD ? LM_GAME_GOD
			: package.content_type == LM_CONTENT_ARCADE  ? LM_GAME_ARCADE
								     : LM_GAME_XBOX;
		game->title_id = package.title_id;
		game->media_id = package.media_id;
		game->version = package.version;
		game->disc_number = package.disc_number;
		game->disc_count = package.disc_count;
		snprintf(game->given_name, sizeof game->given_name, "%s", package.name);
		if (package.name[0] && package.title_id)
			found_title(library, package.title_id, package.name, package.icon, package.icon_bytes);
		result = 0;
	}
	lm_stfs_info_free(&package);
	return result;
}

/* Adds the game at path, in the folder dir, when it is one: what was read from it last time when it's unchanged,
 * else read again. */
/* what is 0 for a .xex, 1 for a package, 2 for an .xbe. */
static void add_game(scan *sc, const char *dir, const char *folder, const char *path, int what)
{
	struct stat info;
	if (stat(path, &info) != 0 || !S_ISREG(info.st_mode))
		return;
	lm_game *game = next_slot(sc->library);
	if (game == NULL) {
		if (!sc->full)
			lm_log("library: more than %d games, the rest left out", LM_MAX_GAMES);
		sc->full = 1;
		return;
	}
	memset(game, 0, sizeof *game);
	snprintf(game->dir, sizeof game->dir, "%s", dir);
	snprintf(game->folder, sizeof game->folder, "%s", folder);
	snprintf(game->path, sizeof game->path, "%s", path);
	game->kind = what == 2 ? LM_GAME_XBE : LM_GAME_XEX;
	game->file_size = (int64_t)info.st_size;
	game->file_mtime = (int64_t)info.st_mtime;
	const lm_game *known =
		sc->previous_count ? bsearch(game, sc->previous, sc->previous_count, sizeof *sc->previous, by_path) : NULL;
	if (known && known->file_size == game->file_size && known->file_mtime == game->file_mtime) {
		*game = *known;
		snprintf(game->dir, sizeof game->dir, "%s", dir);
		snprintf(game->folder, sizeof game->folder, "%s", folder);
	} else if ((what == 2 ? read_xbe(sc->library, game) : what == 1 ? read_package(sc->library, game) : read_xex(sc->library, game)) != 0) {
		return;
	}
	sc->library->count++;
	sc->found++;
}

/* A folder named as a title ID: eight hex digits. */
static int is_title_id(const char *name)
{
	if (strlen(name) != 8)
		return 0;
	for (const char *p = name; *p; p++)
		if (!isxdigit((unsigned char)*p))
			return 0;
	return 1;
}

/* The packages in a title ID's folder: the files in its folders for the content types that are games, leaving out
 * each package's .data folder. */
static void scan_title(scan *sc, const char *title_dir, const char *dir, const char *folder)
{
	static const char *const TYPES[] = { "00007000", "000D0000", "00005000" };
	for (size_t t = 0; t < sizeof TYPES / sizeof TYPES[0] && !sc->full; t++) {
		char type_dir[LM_PATH_BYTES], path[LM_PATH_BYTES];
		if (lm_path_join(type_dir, sizeof type_dir, title_dir, TYPES[t]) != 0)
			continue;
		DIR *packages = opendir(type_dir);
		if (packages == NULL)
			continue;
		struct dirent *entry;
		while ((entry = readdir(packages)) != NULL && !sc->full) {
			if (entry->d_name[0] == '.' || lm_path_join(path, sizeof path, type_dir, entry->d_name) != 0)
				continue;
			add_game(sc, dir, folder, path, 1);
		}
		closedir(packages);
	}
}

/* The .xex an installed app starts with, when that isn't its default.xex: what the homebrew plugin or xenosworks'
 * Homebrew App Store installed has an app.json, and the one .xex beside it. 0 with its path. */
static int find_app(const char *dir, char *path, size_t path_bytes)
{
	struct stat info;
	if (lm_path_join(path, path_bytes, dir, "app.json") != 0 || stat(path, &info) != 0)
		return -1;
	DIR *files = opendir(dir);
	if (files == NULL)
		return -1;
	int found = 0;
	struct dirent *entry;
	while ((entry = readdir(files)) != NULL) {
		const size_t length = strlen(entry->d_name);
		if (length > 4 && strcasecmp(entry->d_name + length - 4, ".xex") == 0 &&
			lm_path_join(path, path_bytes, dir, entry->d_name) == 0)
			found++;
	}
	closedir(files);
	return found == 1 ? 0 : -1;
}

static void scan_root(scan *sc, const char *root)
{
	DIR *dir = opendir(root);
	if (dir == NULL) {
		lm_log("library: %s: not there", root);
		return;
	}
	sc->found = 0;
	/* The original Xbox starts neither Xbox 360 games nor content packages. */
	const int runs_360 = strcmp(lm_platform_name, "xbox") != 0;
	struct dirent *entry;
	while ((entry = readdir(dir)) != NULL && !sc->full) {
		char game_dir[LM_PATH_BYTES], path[LM_PATH_BYTES];
		if (entry->d_name[0] == '.' || lm_path_join(game_dir, sizeof game_dir, root, entry->d_name) != 0 ||
			!is_dir(game_dir) || lm_path_join(path, sizeof path, game_dir, "default.xex") != 0)
			continue;
		struct stat info;
		if (runs_360 && stat(path, &info) == 0 && S_ISREG(info.st_mode)) {
			add_game(sc, game_dir, entry->d_name, path, 0);
			continue;
		}
		if (runs_360 && find_app(game_dir, path, sizeof path) == 0) {
			add_game(sc, game_dir, entry->d_name, path, 0);
			continue;
		}
		/* An original Xbox game: a folder with a default.xbe. */
		if (lm_path_join(path, sizeof path, game_dir, "default.xbe") == 0 && stat(path, &info) == 0 && S_ISREG(info.st_mode)) {
			add_game(sc, game_dir, entry->d_name, path, 2);
			continue;
		}
		if (!runs_360)
			continue;
		/* Packages: <title ID>\<type>\<file> here, or in this folder. */
		if (is_title_id(entry->d_name)) {
			scan_title(sc, game_dir, game_dir, entry->d_name);
			continue;
		}
		DIR *inner = opendir(game_dir);
		if (inner == NULL)
			continue;
		struct dirent *title;
		while ((title = readdir(inner)) != NULL && !sc->full) {
			char title_dir[LM_PATH_BYTES];
			if (is_title_id(title->d_name) && lm_path_join(title_dir, sizeof title_dir, game_dir, title->d_name) == 0 &&
				is_dir(title_dir))
				scan_title(sc, title_dir, game_dir, entry->d_name);
		}
		closedir(inner);
	}
	closedir(dir);
	lm_log("library: %s: %u games", root, (unsigned)sc->found);
}

static int by_name(const void *a, const void *b)
{
	const lm_game *left = a;
	const lm_game *right = b;
	if ((left->kind == LM_GAME_DISC) != (right->kind == LM_GAME_DISC))
		return left->kind == LM_GAME_DISC ? -1 : 1;
	const int order = strcasecmp(left->name, right->name);
	return order ? order : strcmp(left->path, right->path);
}

void lm_library_resolve(lm_library *library)
{
	for (size_t i = 0; i < library->count; i++) {
		lm_game *game = &library->games[i];
		if (!game->title_id || !library->db || lm_db_title_name(library->db, game->title_id, game->name, sizeof game->name) != 0)
			snprintf(game->name, sizeof game->name, "%s", game->given_name[0] ? game->given_name : game->folder);
		game->favorite = library->db && lm_db_is_favorite(library->db, game->path);
	}
	if (library->count > 1)
		qsort(library->games, library->count, sizeof *library->games, by_name);
}

size_t lm_library_scan(lm_library *library)
{
	lm_game *previous = library->games;
	/* The disc isn't in the folders: it's kept as it was. */
	lm_game disc;
	int has_disc = 0;
	for (size_t i = 0; i < library->count && !has_disc; i++)
		if (previous[i].kind == LM_GAME_DISC)
			disc = previous[i], has_disc = 1;
	if (library->count > 1)
		qsort(previous, library->count, sizeof *previous, by_path);
	scan sc = { library, previous, library->count, 0, 0 };
	library->games = NULL;
	library->count = library->capacity = 0;
	for (size_t i = 0; i < library->root_count; i++)
		scan_root(&sc, library->roots[i]);
	free(previous);
	if (has_disc)
		lm_library_set_disc(library, &disc);
	else
		lm_library_resolve(library);
	return library->count;
}

const char *lm_game_kind_name(lm_game_kind kind)
{
	return kind == LM_GAME_GOD ? "god" : kind == LM_GAME_ARCADE ? "arcade" : kind == LM_GAME_XBOX ? "xbox"
		: kind == LM_GAME_DISC ? "disc" : kind == LM_GAME_XBE ? "xbe" : "xex";
}

const char *lm_game_kind_label(lm_game_kind kind)
{
	return kind == LM_GAME_GOD ? "Games on Demand" : kind == LM_GAME_ARCADE ? "Arcade"
		: kind == LM_GAME_XBOX || kind == LM_GAME_XBE ? "Xbox" : kind == LM_GAME_DISC ? "Disc" : "";
}

lm_game_kind lm_game_kind_from_name(const char *name)
{
	return strcmp(name, "god") == 0 ? LM_GAME_GOD
		: strcmp(name, "arcade") == 0 ? LM_GAME_ARCADE
		: strcmp(name, "xbox") == 0   ? LM_GAME_XBOX
		: strcmp(name, "disc") == 0   ? LM_GAME_DISC
		: strcmp(name, "xbe") == 0    ? LM_GAME_XBE
					      : LM_GAME_XEX;
}

void lm_library_set_disc(lm_library *library, const lm_game *disc)
{
	size_t kept = 0;
	for (size_t i = 0; i < library->count; i++)
		if (library->games[i].kind != LM_GAME_DISC)
			library->games[kept++] = library->games[i];
	library->count = kept;
	if (disc) {
		lm_game *slot = next_slot(library);
		if (slot) {
			*slot = *disc;
			slot->kind = LM_GAME_DISC;
			library->count++;
		}
	}
	lm_library_resolve(library);
}

static void free_found(lm_library *library)
{
	for (size_t i = 0; i < library->found_count; i++)
		free(library->found[i].icon);
	free(library->found);
	library->found = NULL;
	library->found_count = 0;
}

void lm_library_free(lm_library *library)
{
	free(library->games);
	library->games = NULL;
	library->count = library->capacity = 0;
	free_found(library);
}

/* Background scans */

struct lm_library_scan_job {
	lm_library library;
	pthread_t thread;
	pthread_mutex_t lock;
	int done;
};

static void *scan_thread(void *arg)
{
	lm_library_scan_job *job = arg;
	lm_library_scan(&job->library);
	pthread_mutex_lock(&job->lock);
	job->done = 1;
	pthread_mutex_unlock(&job->lock);
	return NULL;
}

lm_library_scan_job *lm_library_scan_start(const lm_library *library)
{
	lm_library_scan_job *job = calloc(1, sizeof *job);
	if (job == NULL)
		return NULL;
	memcpy(job->library.roots, library->roots, sizeof library->roots);
	job->library.root_count = library->root_count;
	job->library.collect = 1;
	/* The games there are now, so files that haven't changed aren't read again. */
	if (library->count && (job->library.games = malloc(library->count * sizeof *library->games)) != NULL) {
		memcpy(job->library.games, library->games, library->count * sizeof *library->games);
		job->library.count = job->library.capacity = library->count;
	}
	pthread_mutex_init(&job->lock, NULL);
	if (pthread_create(&job->thread, NULL, scan_thread, job) != 0) {
		pthread_mutex_destroy(&job->lock);
		lm_library_free(&job->library);
		free(job);
		return NULL;
	}
	return job;
}

int lm_library_scan_done(lm_library_scan_job *job)
{
	pthread_mutex_lock(&job->lock);
	const int done = job->done;
	pthread_mutex_unlock(&job->lock);
	return done;
}

static void job_free(lm_library_scan_job *job)
{
	pthread_join(job->thread, NULL);
	pthread_mutex_destroy(&job->lock);
}

static int by_path_pointer(const void *a, const void *b)
{
	return strcmp((*(const lm_game *const *)a)->path, (*(const lm_game *const *)b)->path);
}

/* The games, without the disc, as pointers sorted by path; NULL when there are none or there's no memory. */
static const lm_game **sorted_games(const lm_library *library, size_t *count)
{
	*count = 0;
	const lm_game **sorted = library->count ? malloc(library->count * sizeof *sorted) : NULL;
	for (size_t i = 0; sorted && i < library->count; i++)
		if (library->games[i].kind != LM_GAME_DISC)
			sorted[(*count)++] = &library->games[i];
	if (sorted)
		qsort(sorted, *count, sizeof *sorted, by_path_pointer);
	return sorted;
}

/* Whether two lists hold the same games (but for the disc), as read from their files and as lumen.db keeps them. */
static int same_games(const lm_library *a, const lm_library *b)
{
	size_t a_count, b_count;
	const lm_game **a_sorted = sorted_games(a, &a_count), **b_sorted = sorted_games(b, &b_count);
	int same = a_count == b_count && (a_count == 0 || (a_sorted && b_sorted));
	for (size_t i = 0; same && i < a_count; i++) {
		const lm_game *x = a_sorted[i], *y = b_sorted[i];
		same = strcmp(x->path, y->path) == 0 && strcmp(x->dir, y->dir) == 0 && strcmp(x->folder, y->folder) == 0 &&
			strcmp(x->given_name, y->given_name) == 0 && x->kind == y->kind && x->title_id == y->title_id &&
			x->media_id == y->media_id && x->version == y->version && x->disc_number == y->disc_number &&
			x->disc_count == y->disc_count && x->file_size == y->file_size && x->file_mtime == y->file_mtime;
	}
	free(a_sorted);
	free(b_sorted);
	return same;
}

size_t lm_library_scan_finish(lm_library_scan_job *job, lm_library *library, int *changed)
{
	job_free(job);
	lm_library *found = &job->library;
	for (size_t i = 0; i < found->found_count && library->db; i++)
		lm_db_set_title(library->db, found->found[i].title_id, found->found[i].name, LM_TITLE_FILE, found->found[i].icon,
			found->found[i].icon_bytes);
	/* Nothing new: the list stays as it is, its names, order and the page's places in it with it. */
	*changed = found->found_count > 0 || !same_games(library, found);
	if (!*changed) {
		lm_library_free(found);
		free(job);
		return library->count;
	}
	/* The disc as it is now, not as it was when the scan started. */
	lm_game disc;
	int has_disc = 0;
	for (size_t i = 0; i < library->count && !has_disc; i++)
		if (library->games[i].kind == LM_GAME_DISC)
			disc = library->games[i], has_disc = 1;
	size_t kept = 0;
	for (size_t i = 0; i < found->count; i++)
		if (found->games[i].kind != LM_GAME_DISC)
			found->games[kept++] = found->games[i];
	free(library->games);
	library->games = found->games;
	library->count = kept;
	library->capacity = found->capacity;
	found->games = NULL;
	if (has_disc)
		lm_library_set_disc(library, &disc);
	else
		lm_library_resolve(library);
	lm_library_free(found);
	free(job);
	return library->count;
}

void lm_library_scan_cancel(lm_library_scan_job *job)
{
	if (job == NULL)
		return;
	job_free(job);
	lm_library_free(&job->library);
	free(job);
}
