#ifndef LM_LIBRARY_H
#define LM_LIBRARY_H

#include <stddef.h>
#include <stdint.h>

/* The game library: each folder under a scan root that holds a default.xex is a game. Its title ID and version come
 * from the .xex's headers (lm_xex.h), and its name from the titles database when that knows the title, else from
 * its folder. Scans are cached in lumen.db (lm_db.h); a scan reads again only the .xex files that changed. */

struct lm_db;

enum {
	LM_PATH_BYTES = 512,
	LM_NAME_BYTES = 96,
	LM_MAX_ROOTS = 16,
	LM_MAX_GAMES = 4096,
};

typedef struct lm_game {
	/* What Lumen calls it: the title's name, or the folder's. */
	char name[LM_NAME_BYTES];
	char folder[LM_NAME_BYTES];
	/* The folder, and the .xex to launch in it. */
	char dir[LM_PATH_BYTES];
	char xex[LM_PATH_BYTES];
	/* From the .xex's execution info; 0 when it couldn't be read. */
	uint32_t title_id;
	uint32_t media_id;
	uint32_t version;
	uint8_t disc_number;
	uint8_t disc_count;
	/* The .xex's size and modification time when its headers were read, to know when to read them again. */
	int64_t xex_size;
	int64_t xex_mtime;
} lm_game;

typedef struct lm_library {
	char roots[LM_MAX_ROOTS][LM_PATH_BYTES];
	size_t root_count;
	lm_game *games;
	size_t count;
	size_t capacity;
	/* Where titles' names are kept and looked up; NULL without a database. */
	struct lm_db *db;
} lm_library;

/* Adds a scan root; 0 when added, -1 when full or too long. */
int lm_library_add_root(lm_library *library, const char *root);
/* Rescans every root, replacing the list; a game whose .xex is unchanged since the last scan keeps what was read
 * from it then. Names a title's .xex gives go to the database. Returns the count, names resolved and sorted. */
size_t lm_library_scan(lm_library *library);
/* Each game's name from the database (or its folder), then the list sorted by name, ignoring case. */
void lm_library_resolve(lm_library *library);
void lm_library_free(lm_library *library);

/* dir and name joined with the platform's separator, as snprintf truncates; 0 when it fit. */
int lm_path_join(char *out, size_t out_bytes, const char *dir, const char *name);

#endif
