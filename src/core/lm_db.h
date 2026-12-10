#ifndef LM_DB_H
#define LM_DB_H

#include <stddef.h>
#include <stdint.h>

#include "lm_cd.h"
#include "lm_library.h"

/* lumen.db, Lumen's SQLite database in its folder:
 * - games: the library as last scanned, so start-up doesn't scan again;
 * - titles: what's known about each title ID, its name and icon, from the games' files or from plugins;
 * - cds: what's known about each music CD, by its disc ID (lm_cd.h);
 * - shared and downloads: Game Share's ids for the games it shares, and the downloads it has still to do.
 * Lumen runs without it, scanning at each start, when it can't be opened. */

typedef struct lm_db lm_db;

/* Opens or creates the database at path, making or updating its tables; NULL with why in error. */
lm_db *lm_db_open(const char *path, char *error, size_t error_bytes);
void lm_db_close(lm_db *db);

/* Whether the cached games came from the library's scan roots, as they are now. */
int lm_db_roots_match(lm_db *db, const lm_library *library);
/* The cached games into the library, replacing its list (names not yet resolved); the count, or -1. */
long lm_db_load_games(lm_db *db, lm_library *library);
/* The library's games as the cache, with its roots; 0 on success. */
int lm_db_save_games(lm_db *db, const lm_library *library);

/* Where a title's name came from. A name from a file (a .xex or a package) never replaces one from a plugin. */
typedef enum lm_title_source {
	LM_TITLE_FILE,
	LM_TITLE_PLUGIN,
} lm_title_source;

/* The title's name into name; 0 when there is one. */
int lm_db_title_name(lm_db *db, uint32_t title_id, char *name, size_t name_bytes);
/* Stores a title's name, and its icon (a PNG) when icon isn't NULL; 0 on success. */
int lm_db_set_title(lm_db *db, uint32_t title_id, const char *name, lm_title_source source, const unsigned char *icon,
	size_t icon_bytes);
/* The title's icon, malloc'd; NULL when there's none. */
unsigned char *lm_db_title_icon(lm_db *db, uint32_t title_id, size_t *icon_bytes);
/* Whether the title has an icon, without reading it. */
int lm_db_has_title_icon(lm_db *db, uint32_t title_id);
long lm_db_title_count(lm_db *db);

/* A music CD's details, by info->disc_id; 0 when they're known. */
int lm_db_cd(lm_db *db, const char *disc_id, lm_cd_info *info);
/* Stores a music CD's details, replacing what was known; 0 on success. */
int lm_db_set_cd(lm_db *db, const lm_cd_info *info);

/* A shared game's id as Game Share worked it out (src/gameshare/ags_node.h's ags_known_game): kept so the next start
 * needn't read every file's ends again, while the game's files are as they were (stamp). */
typedef struct lm_shared_id {
	char dir[LM_PATH_BYTES];
	char start[256];
	uint8_t stamp[16];
	uint8_t id[16];
} lm_shared_id;

/* Every shared game's id kept, malloc'd into *ids (NULL for none); how many, or -1 when they couldn't be read. */
long lm_db_shared_ids(lm_db *db, lm_shared_id **ids);
/* The ids kept made these; 0 on success. */
int lm_db_set_shared_ids(lm_db *db, const lm_shared_id *ids, size_t count);
/* Whether a and b hold the same ids, in any order: for not writing what's kept already. */
int lm_shared_ids_equal(const lm_shared_id *a, size_t a_count, const lm_shared_id *b, size_t b_count);

/* A Game Share download still to do (src/gameshare/ags_node.h's ags_queued): its game's id, and its title and size as
 * far as they were known. */
typedef struct lm_download {
	uint8_t id[16];
	char title[64];
	uint64_t size;
} lm_download;

/* The downloads still to do, the one running first, malloc'd into *downloads (NULL for none): kept so they carry on
 * when Lumen starts again. How many, or -1 when they couldn't be read. */
long lm_db_downloads(lm_db *db, lm_download **downloads);
/* The downloads still to do saved, in turn, in place of those before; 0 on success. */
int lm_db_set_downloads(lm_db *db, const lm_download *downloads, size_t count);

/* A plugin's saved value (lumen.store), as the JSON text it was saved as, malloc'd; NULL when there's none. */
char *lm_db_plugin_value(lm_db *db, const char *plugin, const char *key);
/* Saves a plugin's value, or removes it when value is NULL; 0 on success. */
int lm_db_set_plugin_value(lm_db *db, const char *plugin, const char *key, const char *value);
/* The keys a plugin has saved, malloc'd, each malloc'd; their count, or -1 when they couldn't be read. */
long lm_db_plugin_keys(lm_db *db, const char *plugin, char ***keys);

/* The game launched last, by the path of the file it launches, for the main screen to start on; 0 when there's one. */
int lm_db_last_launched(lm_db *db, char *path, size_t path_bytes);
/* Stores the game launched last; 0 on success. */
int lm_db_set_last_launched(lm_db *db, const char *path);

/* The player's favorite games, by the path of the file each launches. */
int lm_db_is_favorite(lm_db *db, const char *path);
/* Makes path a favorite, or not; 0 on success. */
int lm_db_set_favorite(lm_db *db, const char *path, int favorite);

#endif
