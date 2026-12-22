#include "lm_db.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "lm_platform.h"
#include "sqlite3.h"

/* The tables' version, in meta's "schema" row. A database from another version has its games cache remade; titles
 * are kept, as a plugin may have put names there that nothing else gives. 2: games found as packages. */
enum { SCHEMA = 2 };

struct lm_db {
	sqlite3 *sql;
};

static const char *const CREATE =
	"CREATE TABLE IF NOT EXISTS meta(key TEXT PRIMARY KEY, value TEXT);"
	"CREATE TABLE IF NOT EXISTS titles("
	"  title_id INTEGER PRIMARY KEY,"
	"  name TEXT,"
	"  source TEXT NOT NULL,"
	"  icon BLOB,"
	"  updated INTEGER NOT NULL);"
	"CREATE TABLE IF NOT EXISTS favorites(path TEXT PRIMARY KEY);"
	/* What plugins save with lumen.store, as JSON text, by plugin and key. */
	"CREATE TABLE IF NOT EXISTS plugin_data("
	"  plugin TEXT NOT NULL,"
	"  key TEXT NOT NULL,"
	"  value TEXT NOT NULL,"
	"  PRIMARY KEY(plugin, key));"
	/* Game Share's ids for the games it shares, by where it found each (lm_shared_id). */
	"CREATE TABLE IF NOT EXISTS shared("
	"  dir TEXT NOT NULL,"
	"  start TEXT NOT NULL,"
	"  stamp BLOB NOT NULL,"
	"  id BLOB NOT NULL,"
	"  PRIMARY KEY(dir, start));"
	/* Game Share's downloads still to do, in turn, the one running first (lm_download). */
	"CREATE TABLE IF NOT EXISTS downloads("
	"  position INTEGER PRIMARY KEY,"
	"  id BLOB NOT NULL,"
	"  title TEXT NOT NULL,"
	"  size INTEGER NOT NULL);"
	/* A music CD's tracks' titles, a line each. */
	"CREATE TABLE IF NOT EXISTS cds("
	"  disc_id TEXT PRIMARY KEY,"
	"  album TEXT NOT NULL,"
	"  artist TEXT NOT NULL,"
	"  year TEXT NOT NULL,"
	"  release TEXT NOT NULL,"
	"  titles TEXT NOT NULL,"
	"  updated INTEGER NOT NULL);";

static const char *const CREATE_GAMES =
	"CREATE TABLE IF NOT EXISTS games("
	"  path TEXT PRIMARY KEY,"
	"  kind TEXT NOT NULL,"
	"  dir TEXT NOT NULL,"
	"  folder TEXT NOT NULL,"
	"  given_name TEXT NOT NULL,"
	"  title_id INTEGER NOT NULL,"
	"  media_id INTEGER NOT NULL,"
	"  version INTEGER NOT NULL,"
	"  disc_number INTEGER NOT NULL,"
	"  disc_count INTEGER NOT NULL,"
	"  file_size INTEGER NOT NULL,"
	"  file_mtime INTEGER NOT NULL);";

static const char *source_name(lm_title_source source)
{
	return source == LM_TITLE_PLUGIN ? "plugin" : "file";
}

static int exec(lm_db *db, const char *sql)
{
	char *message = NULL;
	if (sqlite3_exec(db->sql, sql, NULL, NULL, &message) == SQLITE_OK)
		return 0;
	/* The extended code says which file operation failed, where the message is only "disk I/O error". */
	lm_log("db: %s (SQLite %d)", message ? message : sqlite3_errmsg(db->sql), sqlite3_extended_errcode(db->sql));
	sqlite3_free(message);
	return -1;
}

static sqlite3_stmt *prepare(lm_db *db, const char *sql)
{
	sqlite3_stmt *statement = NULL;
	if (sqlite3_prepare_v2(db->sql, sql, -1, &statement, NULL) != SQLITE_OK) {
		lm_log("db: %s", sqlite3_errmsg(db->sql));
		return NULL;
	}
	return statement;
}

static int meta_get(lm_db *db, const char *key, char *value, size_t value_bytes)
{
	sqlite3_stmt *statement = prepare(db, "SELECT value FROM meta WHERE key = ?");
	if (statement == NULL)
		return -1;
	sqlite3_bind_text(statement, 1, key, -1, SQLITE_STATIC);
	int result = -1;
	if (sqlite3_step(statement) == SQLITE_ROW) {
		const unsigned char *text = sqlite3_column_text(statement, 0);
		snprintf(value, value_bytes, "%s", text ? (const char *)text : "");
		result = 0;
	}
	sqlite3_finalize(statement);
	return result;
}

static int meta_set(lm_db *db, const char *key, const char *value)
{
	sqlite3_stmt *statement = prepare(db, "INSERT INTO meta(key, value) VALUES(?, ?) ON CONFLICT(key) DO UPDATE SET value = excluded.value");
	if (statement == NULL)
		return -1;
	sqlite3_bind_text(statement, 1, key, -1, SQLITE_STATIC);
	sqlite3_bind_text(statement, 2, value, -1, SQLITE_STATIC);
	const int result = sqlite3_step(statement) == SQLITE_DONE ? 0 : -1;
	sqlite3_finalize(statement);
	return result;
}

lm_db *lm_db_open(const char *path, char *error, size_t error_bytes)
{
	lm_db *db = calloc(1, sizeof *db);
	if (db == NULL) {
		snprintf(error, error_bytes, "out of memory");
		return NULL;
	}
	if (sqlite3_open_v2(path, &db->sql, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, NULL) != SQLITE_OK) {
		snprintf(error, error_bytes, "%s", db->sql ? sqlite3_errmsg(db->sql) : "can't open it");
		lm_db_close(db);
		return NULL;
	}
	char schema[16] = "";
	/* A file that isn't a database, or a damaged one, fails here; lm_games.c sets it aside and makes a new one. */
	if (exec(db, CREATE) != 0) {
		snprintf(error, error_bytes, "%s", sqlite3_errmsg(db->sql));
		lm_db_close(db);
		return NULL;
	}
	if (meta_get(db, "schema", schema, sizeof schema) != 0 || atoi(schema) != SCHEMA) {
		char text[16];
		snprintf(text, sizeof text, "%d", SCHEMA);
		/* Schema 1 called a title's name from its .xex "xex"; it's "file" now. */
		if (schema[0])
			exec(db, "DROP TABLE IF EXISTS games; DELETE FROM meta WHERE key = 'roots';"
					 "UPDATE titles SET source = 'file' WHERE source = 'xex';");
		meta_set(db, "schema", text);
	}
	if (exec(db, CREATE_GAMES) != 0) {
		snprintf(error, error_bytes, "%s", sqlite3_errmsg(db->sql));
		lm_db_close(db);
		return NULL;
	}
	return db;
}

void lm_db_close(lm_db *db)
{
	if (db == NULL)
		return;
	sqlite3_close(db->sql);
	free(db);
}

/* The roots as one string, a line each, to compare with the cache's. */
static void roots_text(const lm_library *library, char *out, size_t out_bytes)
{
	out[0] = '\0';
	size_t used = 0;
	for (size_t i = 0; i < library->root_count && used < out_bytes; i++) {
		const int written = snprintf(out + used, out_bytes - used, "%s\n", library->roots[i]);
		if (written < 0)
			break;
		used += (size_t)written;
	}
}

int lm_db_roots_match(lm_db *db, const lm_library *library)
{
	char now[LM_MAX_ROOTS * LM_PATH_BYTES + LM_MAX_ROOTS], cached[sizeof now];
	roots_text(library, now, sizeof now);
	return meta_get(db, "roots", cached, sizeof cached) == 0 && strcmp(now, cached) == 0;
}

long lm_db_load_games(lm_db *db, lm_library *library)
{
	sqlite3_stmt *statement = prepare(db, "SELECT path, kind, dir, folder, given_name, title_id, media_id, version, disc_number, "
										  "disc_count, file_size, file_mtime FROM games");
	if (statement == NULL)
		return -1;
	library->count = 0;
	int step;
	while ((step = sqlite3_step(statement)) == SQLITE_ROW) {
		if (library->count == library->capacity) {
			if (library->capacity >= LM_MAX_GAMES)
				break;
			const size_t capacity = library->capacity ? library->capacity * 2 : 64;
			lm_game *games = realloc(library->games, capacity * sizeof *games);
			if (games == NULL)
				break;
			library->games = games;
			library->capacity = capacity;
		}
		lm_game *game = &library->games[library->count++];
		memset(game, 0, sizeof *game);
		snprintf(game->path, sizeof game->path, "%s", (const char *)sqlite3_column_text(statement, 0));
		game->kind = lm_game_kind_from_name((const char *)sqlite3_column_text(statement, 1));
		snprintf(game->dir, sizeof game->dir, "%s", (const char *)sqlite3_column_text(statement, 2));
		snprintf(game->folder, sizeof game->folder, "%s", (const char *)sqlite3_column_text(statement, 3));
		snprintf(game->given_name, sizeof game->given_name, "%s", (const char *)sqlite3_column_text(statement, 4));
		snprintf(game->name, sizeof game->name, "%s", game->folder);
		game->title_id = (uint32_t)sqlite3_column_int64(statement, 5);
		game->media_id = (uint32_t)sqlite3_column_int64(statement, 6);
		game->version = (uint32_t)sqlite3_column_int64(statement, 7);
		game->disc_number = (uint8_t)sqlite3_column_int(statement, 8);
		game->disc_count = (uint8_t)sqlite3_column_int(statement, 9);
		game->file_size = sqlite3_column_int64(statement, 10);
		game->file_mtime = sqlite3_column_int64(statement, 11);
	}
	sqlite3_finalize(statement);
	if (step != SQLITE_DONE && step != SQLITE_ROW) {
		lm_log("db: reading the games: %s", sqlite3_errmsg(db->sql));
		return -1;
	}
	return (long)library->count;
}

int lm_db_save_games(lm_db *db, const lm_library *library)
{
	if (exec(db, "BEGIN; DELETE FROM games;") != 0)
		return -1;
	sqlite3_stmt *statement = prepare(db, "INSERT OR REPLACE INTO games(path, kind, dir, folder, given_name, title_id, media_id, "
										  "version, disc_number, disc_count, file_size, file_mtime) "
										  "VALUES(?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)");
	int result = statement ? 0 : -1;
	for (size_t i = 0; statement && i < library->count && result == 0; i++) {
		const lm_game *game = &library->games[i];
		/* The disc comes and goes; it's never cached. */
		if (game->kind == LM_GAME_DISC)
			continue;
		sqlite3_bind_text(statement, 1, game->path, -1, SQLITE_STATIC);
		sqlite3_bind_text(statement, 2, lm_game_kind_name(game->kind), -1, SQLITE_STATIC);
		sqlite3_bind_text(statement, 3, game->dir, -1, SQLITE_STATIC);
		sqlite3_bind_text(statement, 4, game->folder, -1, SQLITE_STATIC);
		sqlite3_bind_text(statement, 5, game->given_name, -1, SQLITE_STATIC);
		sqlite3_bind_int64(statement, 6, game->title_id);
		sqlite3_bind_int64(statement, 7, game->media_id);
		sqlite3_bind_int64(statement, 8, game->version);
		sqlite3_bind_int(statement, 9, game->disc_number);
		sqlite3_bind_int(statement, 10, game->disc_count);
		sqlite3_bind_int64(statement, 11, game->file_size);
		sqlite3_bind_int64(statement, 12, game->file_mtime);
		if (sqlite3_step(statement) != SQLITE_DONE) {
			lm_log("db: saving %s: %s", game->path, sqlite3_errmsg(db->sql));
			result = -1;
		}
		sqlite3_reset(statement);
	}
	sqlite3_finalize(statement);
	char roots[LM_MAX_ROOTS * LM_PATH_BYTES + LM_MAX_ROOTS];
	roots_text(library, roots, sizeof roots);
	if (result == 0)
		result = meta_set(db, "roots", roots);
	exec(db, result == 0 ? "COMMIT" : "ROLLBACK");
	return result;
}

int lm_db_title_name(lm_db *db, uint32_t title_id, char *name, size_t name_bytes)
{
	sqlite3_stmt *statement = prepare(db, "SELECT name FROM titles WHERE title_id = ? AND name IS NOT NULL AND name <> ''");
	if (statement == NULL)
		return -1;
	sqlite3_bind_int64(statement, 1, title_id);
	int result = -1;
	if (sqlite3_step(statement) == SQLITE_ROW) {
		snprintf(name, name_bytes, "%s", (const char *)sqlite3_column_text(statement, 0));
		result = 0;
	}
	sqlite3_finalize(statement);
	return result;
}

int lm_db_set_title(lm_db *db, uint32_t title_id, const char *name, lm_title_source source, const unsigned char *icon,
	size_t icon_bytes)
{
	/* A file's name doesn't replace a plugin's; an icon is kept unless a new one comes. */
	sqlite3_stmt *statement = prepare(db,
		"INSERT INTO titles(title_id, name, source, icon, updated) VALUES(?1, ?2, ?3, ?4, strftime('%s', 'now'))"
		" ON CONFLICT(title_id) DO UPDATE SET"
		"  name = CASE WHEN excluded.source = 'file' AND titles.source = 'plugin' THEN titles.name ELSE excluded.name END,"
		"  source = CASE WHEN excluded.source = 'file' AND titles.source = 'plugin' THEN titles.source ELSE excluded.source END,"
		"  icon = COALESCE(excluded.icon, titles.icon),"
		"  updated = excluded.updated");
	if (statement == NULL)
		return -1;
	sqlite3_bind_int64(statement, 1, title_id);
	sqlite3_bind_text(statement, 2, name, -1, SQLITE_STATIC);
	sqlite3_bind_text(statement, 3, source_name(source), -1, SQLITE_STATIC);
	if (icon && icon_bytes)
		sqlite3_bind_blob(statement, 4, icon, (int)icon_bytes, SQLITE_STATIC);
	else
		sqlite3_bind_null(statement, 4);
	const int result = sqlite3_step(statement) == SQLITE_DONE ? 0 : -1;
	if (result != 0)
		lm_log("db: saving title %08X: %s", (unsigned)title_id, sqlite3_errmsg(db->sql));
	sqlite3_finalize(statement);
	return result;
}

unsigned char *lm_db_title_icon(lm_db *db, uint32_t title_id, size_t *icon_bytes)
{
	*icon_bytes = 0;
	sqlite3_stmt *statement = prepare(db, "SELECT icon FROM titles WHERE title_id = ? AND icon IS NOT NULL");
	if (statement == NULL)
		return NULL;
	sqlite3_bind_int64(statement, 1, title_id);
	unsigned char *icon = NULL;
	if (sqlite3_step(statement) == SQLITE_ROW) {
		const int bytes = sqlite3_column_bytes(statement, 0);
		icon = bytes > 0 ? malloc((size_t)bytes) : NULL;
		if (icon) {
			memcpy(icon, sqlite3_column_blob(statement, 0), (size_t)bytes);
			*icon_bytes = (size_t)bytes;
		}
	}
	sqlite3_finalize(statement);
	return icon;
}

int lm_db_has_title_icon(lm_db *db, uint32_t title_id)
{
	sqlite3_stmt *statement = prepare(db, "SELECT 1 FROM titles WHERE title_id = ? AND icon IS NOT NULL");
	if (statement == NULL)
		return 0;
	sqlite3_bind_int64(statement, 1, title_id);
	const int found = sqlite3_step(statement) == SQLITE_ROW;
	sqlite3_finalize(statement);
	return found;
}

long lm_db_title_count(lm_db *db)
{
	sqlite3_stmt *statement = prepare(db, "SELECT count(*) FROM titles");
	if (statement == NULL)
		return -1;
	const long count = sqlite3_step(statement) == SQLITE_ROW ? (long)sqlite3_column_int64(statement, 0) : -1;
	sqlite3_finalize(statement);
	return count;
}

int lm_db_is_favorite(lm_db *db, const char *path)
{
	sqlite3_stmt *statement = prepare(db, "SELECT 1 FROM favorites WHERE path = ?");
	if (statement == NULL)
		return 0;
	sqlite3_bind_text(statement, 1, path, -1, SQLITE_STATIC);
	const int found = sqlite3_step(statement) == SQLITE_ROW;
	sqlite3_finalize(statement);
	return found;
}

int lm_db_cd(lm_db *db, const char *disc_id, lm_cd_info *info)
{
	sqlite3_stmt *statement = prepare(db, "SELECT album, artist, year, release, titles FROM cds WHERE disc_id = ?");
	if (statement == NULL)
		return -1;
	sqlite3_bind_text(statement, 1, disc_id, -1, SQLITE_STATIC);
	int result = -1;
	if (sqlite3_step(statement) == SQLITE_ROW) {
		memset(info, 0, sizeof *info);
		snprintf(info->disc_id, sizeof info->disc_id, "%s", disc_id);
		snprintf(info->album, sizeof info->album, "%s", (const char *)sqlite3_column_text(statement, 0));
		snprintf(info->artist, sizeof info->artist, "%s", (const char *)sqlite3_column_text(statement, 1));
		snprintf(info->year, sizeof info->year, "%s", (const char *)sqlite3_column_text(statement, 2));
		snprintf(info->release, sizeof info->release, "%s", (const char *)sqlite3_column_text(statement, 3));
		const char *titles = (const char *)sqlite3_column_text(statement, 4);
		while (titles && *titles && info->title_count < LM_CD_MAX_TRACKS) {
			const size_t length = strcspn(titles, "\n");
			snprintf(info->titles[info->title_count++], LM_CD_NAME_BYTES, "%.*s", (int)length, titles);
			titles += length + (titles[length] == '\n');
		}
		result = 0;
	}
	sqlite3_finalize(statement);
	return result;
}

int lm_db_set_cd(lm_db *db, const lm_cd_info *info)
{
	char titles[LM_CD_MAX_TRACKS * LM_CD_NAME_BYTES];
	size_t used = 0;
	titles[0] = '\0';
	for (int i = 0; i < info->title_count && used < sizeof titles; i++)
		used += (size_t)snprintf(titles + used, sizeof titles - used, "%s%s", i ? "\n" : "", info->titles[i]);
	sqlite3_stmt *statement = prepare(db, "INSERT OR REPLACE INTO cds(disc_id, album, artist, year, release, titles, updated)"
										  " VALUES(?, ?, ?, ?, ?, ?, strftime('%s', 'now'))");
	if (statement == NULL)
		return -1;
	sqlite3_bind_text(statement, 1, info->disc_id, -1, SQLITE_STATIC);
	sqlite3_bind_text(statement, 2, info->album, -1, SQLITE_STATIC);
	sqlite3_bind_text(statement, 3, info->artist, -1, SQLITE_STATIC);
	sqlite3_bind_text(statement, 4, info->year, -1, SQLITE_STATIC);
	sqlite3_bind_text(statement, 5, info->release, -1, SQLITE_STATIC);
	sqlite3_bind_text(statement, 6, titles, -1, SQLITE_STATIC);
	const int result = sqlite3_step(statement) == SQLITE_DONE ? 0 : -1;
	sqlite3_finalize(statement);
	return result;
}

int lm_db_set_favorite(lm_db *db, const char *path, int favorite)
{
	sqlite3_stmt *statement =
		prepare(db, favorite ? "INSERT OR IGNORE INTO favorites(path) VALUES(?)" : "DELETE FROM favorites WHERE path = ?");
	if (statement == NULL)
		return -1;
	sqlite3_bind_text(statement, 1, path, -1, SQLITE_STATIC);
	const int result = sqlite3_step(statement) == SQLITE_DONE ? 0 : -1;
	sqlite3_finalize(statement);
	return result;
}

int lm_db_last_launched(lm_db *db, char *path, size_t path_bytes)
{
	return meta_get(db, "last_launched", path, path_bytes);
}

int lm_db_set_last_launched(lm_db *db, const char *path)
{
	return meta_set(db, "last_launched", path);
}

long lm_db_shared_ids(lm_db *db, lm_shared_id **ids)
{
	*ids = NULL;
	sqlite3_stmt *statement = prepare(db, "SELECT dir, start, stamp, id FROM shared ORDER BY dir, start");
	if (statement == NULL)
		return -1;
	size_t count = 0, cap = 0;
	int step;
	while ((step = sqlite3_step(statement)) == SQLITE_ROW) {
		if (sqlite3_column_bytes(statement, 2) != 16 || sqlite3_column_bytes(statement, 3) != 16)
			continue;
		if (count == cap) {
			cap = cap ? cap * 2 : 32;
			lm_shared_id *grown = realloc(*ids, cap * sizeof **ids);
			if (grown == NULL)
				break;
			*ids = grown;
		}
		lm_shared_id *row = &(*ids)[count++];
		snprintf(row->dir, sizeof row->dir, "%s", (const char *)sqlite3_column_text(statement, 0));
		snprintf(row->start, sizeof row->start, "%s", (const char *)sqlite3_column_text(statement, 1));
		memcpy(row->stamp, sqlite3_column_blob(statement, 2), 16);
		memcpy(row->id, sqlite3_column_blob(statement, 3), 16);
	}
	sqlite3_finalize(statement);
	return (long)count;
}

int lm_shared_ids_equal(const lm_shared_id *a, size_t a_count, const lm_shared_id *b, size_t b_count)
{
	if (a_count != b_count)
		return 0;
	for (size_t i = 0; i < a_count; i++) {
		size_t j = 0;
		while (j < b_count && (strcmp(a[i].dir, b[j].dir) != 0 || strcmp(a[i].start, b[j].start) != 0 ||
								 memcmp(a[i].stamp, b[j].stamp, 16) != 0 || memcmp(a[i].id, b[j].id, 16) != 0))
			j++;
		if (j == b_count)
			return 0;
	}
	return 1;
}

int lm_db_set_shared_ids(lm_db *db, const lm_shared_id *ids, size_t count)
{
	if (exec(db, "BEGIN; DELETE FROM shared;") != 0)
		return -1;
	sqlite3_stmt *statement = prepare(db, "INSERT OR REPLACE INTO shared(dir, start, stamp, id) VALUES(?, ?, ?, ?)");
	int result = statement ? 0 : -1;
	for (size_t i = 0; statement && i < count && result == 0; i++) {
		sqlite3_bind_text(statement, 1, ids[i].dir, -1, SQLITE_STATIC);
		sqlite3_bind_text(statement, 2, ids[i].start, -1, SQLITE_STATIC);
		sqlite3_bind_blob(statement, 3, ids[i].stamp, 16, SQLITE_STATIC);
		sqlite3_bind_blob(statement, 4, ids[i].id, 16, SQLITE_STATIC);
		result = sqlite3_step(statement) == SQLITE_DONE ? 0 : -1;
		sqlite3_reset(statement);
	}
	sqlite3_finalize(statement);
	if (exec(db, result == 0 ? "COMMIT" : "ROLLBACK") != 0)
		result = -1;
	return result;
}

long lm_db_downloads(lm_db *db, lm_download **downloads)
{
	*downloads = NULL;
	sqlite3_stmt *statement = prepare(db, "SELECT id, title, size FROM downloads ORDER BY position");
	if (statement == NULL)
		return -1;
	size_t count = 0, cap = 0;
	while (sqlite3_step(statement) == SQLITE_ROW) {
		if (sqlite3_column_bytes(statement, 0) != 16)
			continue;
		if (count == cap) {
			cap = cap ? cap * 2 : 8;
			lm_download *grown = realloc(*downloads, cap * sizeof **downloads);
			if (grown == NULL)
				break;
			*downloads = grown;
		}
		lm_download *row = &(*downloads)[count++];
		memcpy(row->id, sqlite3_column_blob(statement, 0), 16);
		const char *title = (const char *)sqlite3_column_text(statement, 1);
		snprintf(row->title, sizeof row->title, "%s", title ? title : "");
		row->size = (uint64_t)sqlite3_column_int64(statement, 2);
	}
	sqlite3_finalize(statement);
	return (long)count;
}

int lm_db_set_downloads(lm_db *db, const lm_download *downloads, size_t count)
{
	if (exec(db, "BEGIN; DELETE FROM downloads;") != 0)
		return -1;
	sqlite3_stmt *statement = prepare(db, "INSERT INTO downloads(position, id, title, size) VALUES(?, ?, ?, ?)");
	int result = statement ? 0 : -1;
	for (size_t i = 0; statement && i < count && result == 0; i++) {
		sqlite3_bind_int64(statement, 1, (sqlite3_int64)i);
		sqlite3_bind_blob(statement, 2, downloads[i].id, 16, SQLITE_STATIC);
		sqlite3_bind_text(statement, 3, downloads[i].title, -1, SQLITE_STATIC);
		sqlite3_bind_int64(statement, 4, (sqlite3_int64)downloads[i].size);
		result = sqlite3_step(statement) == SQLITE_DONE ? 0 : -1;
		sqlite3_reset(statement);
	}
	sqlite3_finalize(statement);
	if (exec(db, result == 0 ? "COMMIT" : "ROLLBACK") != 0)
		result = -1;
	return result;
}

char *lm_db_plugin_value(lm_db *db, const char *plugin, const char *key)
{
	sqlite3_stmt *statement = prepare(db, "SELECT value FROM plugin_data WHERE plugin = ? AND key = ?");
	if (statement == NULL)
		return NULL;
	sqlite3_bind_text(statement, 1, plugin, -1, SQLITE_STATIC);
	sqlite3_bind_text(statement, 2, key, -1, SQLITE_STATIC);
	char *value = NULL;
	if (sqlite3_step(statement) == SQLITE_ROW) {
		const char *text = (const char *)sqlite3_column_text(statement, 0);
		value = text ? strdup(text) : NULL;
	}
	sqlite3_finalize(statement);
	return value;
}

int lm_db_set_plugin_value(lm_db *db, const char *plugin, const char *key, const char *value)
{
	sqlite3_stmt *statement = prepare(db, value ?
		"INSERT INTO plugin_data(plugin, key, value) VALUES(?1, ?2, ?3)"
		" ON CONFLICT(plugin, key) DO UPDATE SET value = excluded.value" :
		"DELETE FROM plugin_data WHERE plugin = ?1 AND key = ?2");
	if (statement == NULL)
		return -1;
	sqlite3_bind_text(statement, 1, plugin, -1, SQLITE_STATIC);
	sqlite3_bind_text(statement, 2, key, -1, SQLITE_STATIC);
	if (value)
		sqlite3_bind_text(statement, 3, value, -1, SQLITE_STATIC);
	const int result = sqlite3_step(statement) == SQLITE_DONE ? 0 : -1;
	if (result != 0)
		lm_log("db: saving %s's %s: %s", plugin, key, sqlite3_errmsg(db->sql));
	sqlite3_finalize(statement);
	return result;
}

long lm_db_plugin_keys(lm_db *db, const char *plugin, char ***keys)
{
	*keys = NULL;
	sqlite3_stmt *statement = prepare(db, "SELECT key FROM plugin_data WHERE plugin = ? ORDER BY key");
	if (statement == NULL)
		return -1;
	sqlite3_bind_text(statement, 1, plugin, -1, SQLITE_STATIC);
	size_t count = 0, cap = 0;
	while (sqlite3_step(statement) == SQLITE_ROW) {
		if (count == cap) {
			cap = cap ? cap * 2 : 16;
			char **grown = realloc(*keys, cap * sizeof **keys);
			if (grown == NULL)
				break;
			*keys = grown;
		}
		const char *text = (const char *)sqlite3_column_text(statement, 0);
		if (((*keys)[count] = strdup(text ? text : "")) != NULL)
			count++;
	}
	sqlite3_finalize(statement);
	return (long)count;
}
