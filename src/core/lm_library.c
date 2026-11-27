#include "lm_library.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#include "lm_platform.h"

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

static int is_file(const char *path)
{
	struct stat info;
	return stat(path, &info) == 0 && S_ISREG(info.st_mode);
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

static void scan_root(lm_library *library, const char *root)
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
		if (!is_dir(game->dir) || !is_file(game->xex))
			continue;
		snprintf(game->name, sizeof game->name, "%s", entry->d_name);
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

size_t lm_library_scan(lm_library *library)
{
	library->count = 0;
	for (size_t i = 0; i < library->root_count; i++)
		scan_root(library, library->roots[i]);
	if (library->count > 1)
		qsort(library->games, library->count, sizeof *library->games, by_name);
	return library->count;
}

void lm_library_free(lm_library *library)
{
	free(library->games);
	library->games = NULL;
	library->count = library->capacity = 0;
}
