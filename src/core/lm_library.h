#ifndef LM_LIBRARY_H
#define LM_LIBRARY_H

#include <stddef.h>
#include <stdint.h>

/* The game library. Under each scan root, a game is:
 * - a folder holding a default.xex: its title ID and version from the .xex's headers (lm_xex.h);
 * - a folder holding a default.xbe, an original Xbox game: its title ID and name from the .xbe's certificate (lm_xbe.h);
 * - a Games on Demand, arcade or original Xbox package, as <title ID>\<type>\<file> in the root or in a folder in it
 *   (lm_stfs.h): its title ID, type and name from the package's header.
 * A game's name is the titles database's for its title when that has one, else the one its file gives, else its
 * folder's. Scans are cached in lumen.db (lm_db.h); a scan reads again only the files that changed. */

struct lm_db;

enum {
	LM_PATH_BYTES = 512,
	LM_NAME_BYTES = 96,
	LM_MAX_ROOTS = 16,
	LM_MAX_GAMES = 4096,
};

/* What a game is stored as. */
typedef enum lm_game_kind {
	LM_GAME_XEX,
	LM_GAME_GOD,
	LM_GAME_ARCADE,
	LM_GAME_XBOX,
	/* The game in the disc drive (lm_disc.c), or a music CD (path LM_MUSIC_CD_PATH): first in the list, and never kept
	 * in the cache. */
	LM_GAME_DISC,
	/* An original Xbox game as a folder holding a default.xbe, where LM_GAME_XBOX is a package. After the others, so
	 * the numbers lumen.db keeps for them stay as they were. */
	LM_GAME_XBE,
} lm_game_kind;

typedef struct lm_game {
	/* What Lumen calls it: the title's name, or the file's, or the folder's. */
	char name[LM_NAME_BYTES];
	/* The name the .xex or package gives; empty when it gives none. */
	char given_name[LM_NAME_BYTES];
	char folder[LM_NAME_BYTES];
	/* The game's folder, and the file to launch: its default.xex, or the package. */
	char dir[LM_PATH_BYTES];
	char path[LM_PATH_BYTES];
	lm_game_kind kind;
	/* From the .xex's execution info or the package's header; 0 when it couldn't be read. */
	uint32_t title_id;
	uint32_t media_id;
	uint32_t version;
	uint8_t disc_number;
	uint8_t disc_count;
	/* The file's size and modification time when it was read, to know when to read it again. */
	int64_t file_size;
	int64_t file_mtime;
	/* One of the player's favorites, as lumen.db keeps them. */
	int favorite;
	/* A music CD's tracks. */
	int tracks;
} lm_game;

/* The path of the disc entry that's a music CD, which Music plays rather than the system starting it. */
#define LM_MUSIC_CD_PATH "cdda:"

/* A title's name (and icon) a game's file gave, kept by a background scan for the database, which is the main
 * thread's alone, to have once the scan's done. */
typedef struct lm_found_title {
	uint32_t title_id;
	char name[LM_NAME_BYTES];
	unsigned char *icon;
	size_t icon_bytes;
} lm_found_title;

typedef struct lm_library {
	char roots[LM_MAX_ROOTS][LM_PATH_BYTES];
	size_t root_count;
	lm_game *games;
	size_t count;
	size_t capacity;
	/* Where titles' names are kept and looked up; NULL without a database. */
	struct lm_db *db;
	/* Without a database, the titles the scan found kept here rather than written (a background scan's). */
	int collect;
	lm_found_title *found;
	size_t found_count;
} lm_library;

/* Adds a scan root; 0 when added, -1 when full or too long. */
int lm_library_add_root(lm_library *library, const char *root);
/* Rescans every root, replacing the list; a game whose file is unchanged since the last scan keeps what was read
 * from it then. Names and icons the files give go to the database. Returns the count, names resolved and sorted. */
size_t lm_library_scan(lm_library *library);
/* Each game's name from the database (or its file, or its folder) and whether it's a favorite, then the list sorted
 * by name, ignoring case, the disc first. */
void lm_library_resolve(lm_library *library);
void lm_library_free(lm_library *library);

/* A scan on a thread of its own, from a copy of library's folders and games, so the games show from lumen.db at once
 * while it runs: the database isn't touched until lm_library_scan_finish, on the caller's thread. */
typedef struct lm_library_scan_job lm_library_scan_job;

lm_library_scan_job *lm_library_scan_start(const lm_library *library);
/* 1 once the scan has finished. */
int lm_library_scan_done(lm_library_scan_job *job);
/* The scan's games put in library's place (its folders and database kept, and the game in the disc drive as library has
 * it now), the titles the scan found written to the database, names resolved; the job freed. When the scan found the
 * games library has already, library is left as it is and changed set to 0, else to 1. Waits for the scan when it
 * hasn't finished. Returns how many games there are. */
size_t lm_library_scan_finish(lm_library_scan_job *job, lm_library *library, int *changed);
/* Waits for the scan and throws it away. */
void lm_library_scan_cancel(lm_library_scan_job *job);
/* The disc's game put in the list in place of the one there was, or taken out (disc NULL); names resolved and the
 * list sorted again. */
void lm_library_set_disc(lm_library *library, const lm_game *disc);

/* "xex", "god", "arcade", "xbox" or "disc", as plugins see it; and what to call it on screen. */
const char *lm_game_kind_name(lm_game_kind kind);
const char *lm_game_kind_label(lm_game_kind kind);
/* The kind a name from lm_game_kind_name gives; LM_GAME_XEX for one it doesn't know. */
lm_game_kind lm_game_kind_from_name(const char *name);

/* dir and name joined with the platform's separator, as snprintf truncates; 0 when it fit. */
int lm_path_join(char *out, size_t out_bytes, const char *dir, const char *name);
/* path's folder into parent and its last name into name (either NULL when not wanted): "hdd:\\Games\\x" gives
 * "hdd:\\Games" and "x", "hdd:\\Games" gives "hdd:\\" and "Games", "/x" gives "/" and "x". -1 for a drive's root,
 * which has none. */
int lm_path_parent(const char *path, char *parent, size_t parent_bytes, char *name, size_t name_bytes);

#endif
