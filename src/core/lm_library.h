#ifndef LM_LIBRARY_H
#define LM_LIBRARY_H

#include <stddef.h>

/* The game library: each folder under a scan root that holds a default.xex is a game, named after its folder for now
 * (milestone 2 reads names from the .xex and package headers). */

enum {
	LM_PATH_BYTES = 512,
	LM_NAME_BYTES = 96,
	LM_MAX_ROOTS = 16,
	LM_MAX_GAMES = 4096,
};

typedef struct lm_game {
	char name[LM_NAME_BYTES];
	/* The folder, and the .xex to launch in it. */
	char dir[LM_PATH_BYTES];
	char xex[LM_PATH_BYTES];
} lm_game;

typedef struct lm_library {
	char roots[LM_MAX_ROOTS][LM_PATH_BYTES];
	size_t root_count;
	lm_game *games;
	size_t count;
	size_t capacity;
} lm_library;

/* Adds a scan root; 0 when added, -1 when full or too long. */
int lm_library_add_root(lm_library *library, const char *root);
/* Rescans every root, replacing the list; games come out sorted by name, ignoring case. Returns the count. */
size_t lm_library_scan(lm_library *library);
void lm_library_free(lm_library *library);

/* dir and name joined with the platform's separator, as snprintf truncates; 0 when it fit. */
int lm_path_join(char *out, size_t out_bytes, const char *dir, const char *name);

#endif
