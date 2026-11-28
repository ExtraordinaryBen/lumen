#include "lm_library.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#include "lm_db.h"
#include "lm_platform.h"
#include "lm_xex.h"

int lm_path_join(char *out, size_t out_bytes, const char *dir, const char *name)
{
	const size_t dir_bytes = strlen(dir);
	const int ends_in_separator = dir_bytes > 0 && (dir[dir_bytes - 1] == lm_sep || dir[dir_bytes - 1] == ':');
	const int written = ends_in_separator ? snprintf(out, out_bytes, "%s%s", dir, name)
					      : snprintf(out, out_bytes, "%s%c%s", dir, lm_sep, name);
	return written >= 0 && (size_t)written < out_bytes ? 0 : -1;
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

static int by_xex(const void *a, const void *b)
{
	return strcmp(((const lm_game *)a)->xex, ((const lm_game *)b)->xex);
}

/* The game's details from its .xex: kept from the last scan (previous, sorted by xex) when the file is unchanged,
 * else read from its headers, with any name it gives stored as the title's. */
static void read_details(lm_library *library, lm_game *game, const struct stat *info, const lm_game *previous,
	size_t previous_count)
{
	const lm_game *known = previous_count ? bsearch(game, previous, previous_count, sizeof *previous, by_xex) : NULL;
	if (known && known->xex_size == (int64_t)info->st_size && known->xex_mtime == (int64_t)info->st_mtime) {
		game->title_id = known->title_id;
		game->media_id = known->media_id;
		game->version = known->version;
		game->disc_number = known->disc_number;
		game->disc_count = known->disc_count;
		return;
	}
	lm_xex_info xex;
	char error[96];
	if (lm_xex_read(game->xex, &xex, error, sizeof error) == 0) {
		game->title_id = xex.title_id;
		game->media_id = xex.media_id;
		game->version = xex.version;
		game->disc_number = xex.disc_number;
		game->disc_count = xex.disc_count;
		if (xex.name[0] && library->db)
			lm_db_set_title(library->db, xex.title_id, xex.name, LM_TITLE_XEX, xex.icon, xex.icon_bytes);
		if (!xex.name[0] && xex.encryption)
			lm_log("library: %s: title %08X, encrypted, so no name from it", game->folder, (unsigned)xex.title_id);
	} else {
		lm_log("library: %s: %s", game->xex, error);
	}
	lm_xex_info_free(&xex);
}

static void scan_root(lm_library *library, const char *root, const lm_game *previous, size_t previous_count)
{
	DIR *dir = opendir(root);
	if (dir == NULL) {
		lm_log("library: %s: not there", root);
		return;
	}
	size_t found = 0;
	struct dirent *entry;
	while ((entry = readdir(dir)) != NULL) {
		if (entry->d_name[0] == '.')
			continue;
		lm_game *game = next_slot(library);
		if (game == NULL) {
			lm_log("library: more than %d games, the rest left out", LM_MAX_GAMES);
			break;
		}
		if (lm_path_join(game->dir, sizeof game->dir, root, entry->d_name) != 0 ||
			lm_path_join(game->xex, sizeof game->xex, game->dir, "default.xex") != 0)
			continue;
		struct stat info;
		if (!is_dir(game->dir) || stat(game->xex, &info) != 0 || !S_ISREG(info.st_mode))
			continue;
		snprintf(game->folder, sizeof game->folder, "%s", entry->d_name);
		snprintf(game->name, sizeof game->name, "%s", entry->d_name);
		game->title_id = game->media_id = game->version = 0;
		game->disc_number = game->disc_count = 0;
		game->xex_size = (int64_t)info.st_size;
		game->xex_mtime = (int64_t)info.st_mtime;
		read_details(library, game, &info, previous, previous_count);
		library->count++;
		found++;
	}
	closedir(dir);
	lm_log("library: %s: %u games", root, (unsigned)found);
}

static int by_name(const void *a, const void *b)
{
	const lm_game *left = a;
	const lm_game *right = b;
	const int order = strcasecmp(left->name, right->name);
	return order ? order : strcmp(left->dir, right->dir);
}

void lm_library_resolve(lm_library *library)
{
	for (size_t i = 0; i < library->count; i++) {
		lm_game *game = &library->games[i];
		if (!game->title_id || !library->db || lm_db_title_name(library->db, game->title_id, game->name, sizeof game->name) != 0)
			snprintf(game->name, sizeof game->name, "%s", game->folder);
	}
	if (library->count > 1)
		qsort(library->games, library->count, sizeof *library->games, by_name);
}

size_t lm_library_scan(lm_library *library)
{
	/* The last scan's games, sorted by .xex, to keep what was read from files that haven't changed. */
	lm_game *previous = library->games;
	const size_t previous_count = library->count;
	if (previous_count > 1)
		qsort(previous, previous_count, sizeof *previous, by_xex);
	library->games = NULL;
	library->count = library->capacity = 0;
	for (size_t i = 0; i < library->root_count; i++)
		scan_root(library, library->roots[i], previous, previous_count);
	free(previous);
	lm_library_resolve(library);
	return library->count;
}

void lm_library_free(lm_library *library)
{
	free(library->games);
	library->games = NULL;
	library->count = library->capacity = 0;
}
