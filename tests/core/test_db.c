#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "lm_db.h"

static int failures;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)

int main(void)
{
	char dir[] = "/tmp/lumen-db-XXXXXX";
	char path[512];
	char error[128];
	lm_db *db;
	char name[96];
	unsigned char icon[4] = {1,2,3,4};
	unsigned char *got;
	size_t got_n;

	CHECK(mkdtemp(dir) != NULL);
	snprintf(path, sizeof path, "%s/lumen.db", dir);
	db = lm_db_open(path, error, sizeof error);
	CHECK(db != NULL);

	CHECK(lm_db_set_title(db, 0x12345678, "Alpha Name", LM_TITLE_FILE, icon, sizeof icon) == 0);
	CHECK(lm_db_title_name(db, 0x12345678, name, sizeof name) == 0);
	CHECK(strcmp(name, "Alpha Name") == 0);
	CHECK(lm_db_has_title_icon(db, 0x12345678) == 1);
	got = lm_db_title_icon(db, 0x12345678, &got_n);
	CHECK(got != NULL);
	CHECK(got_n == sizeof icon);
	CHECK(memcmp(got, icon, sizeof icon) == 0);
	free(got);

	CHECK(lm_db_set_favorite(db, "/games/A/default.xex", 1) == 0);
	CHECK(lm_db_is_favorite(db, "/games/A/default.xex") == 1);
	CHECK(lm_db_set_favorite(db, "/games/A/default.xex", 0) == 0);
	CHECK(lm_db_is_favorite(db, "/games/A/default.xex") == 0);

	CHECK(lm_db_set_last_launched(db, "/games/A/default.xex") == 0);
	CHECK(lm_db_last_launched(db, path, sizeof path) == 0);
	CHECK(strcmp(path, "/games/A/default.xex") == 0);

	lm_db_close(db);
	snprintf(path, sizeof path, "%s/lumen.db", dir);
	unlink(path);
	rmdir(dir);
	printf(failures ? "%d FAILED\n" : "all db tests passed\n", failures);
	return failures != 0;
}
