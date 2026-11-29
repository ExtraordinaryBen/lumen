#include "lm_config.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>

#include "lm_library.h"
#include "lm_platform.h"

/* Whether line sets key: "key =", spaces about either allowed. */
static int sets_key(const char *line, const char *key)
{
	while (isspace((unsigned char)*line))
		line++;
	const size_t length = strlen(key);
	if (strncmp(line, key, length) != 0)
		return 0;
	line += length;
	while (*line == ' ' || *line == '\t')
		line++;
	return *line == '=';
}

static void write_values(FILE *out, const char *key, const char *const *values, size_t count)
{
	for (size_t i = 0; i < count; i++)
		fprintf(out, "%s = %s\n", key, values[i]);
	if (count == 0)
		fprintf(out, "%s =\n", key);
}

int lm_config_write(const char *base, const char *key, const char *const *values, size_t count, const char *comment)
{
	char path[LM_PATH_BYTES], temp[LM_PATH_BYTES + 8];
	if (lm_path_join(path, sizeof path, base, "lumen.ini") != 0)
		return -1;
	snprintf(temp, sizeof temp, "%s.new", path);
	FILE *out = fopen(temp, "w");
	if (out == NULL) {
		lm_log("config: can't write %s", temp);
		return -1;
	}
	int written = 0;
	FILE *in = fopen(path, "r");
	char line[LM_PATH_BYTES + 64];
	while (in && fgets(line, sizeof line, in)) {
		if (!sets_key(line, key)) {
			fputs(line, out);
			continue;
		}
		if (!written)
			write_values(out, key, values, count);
		written = 1;
	}
	if (in)
		fclose(in);
	if (!written) {
		if (comment)
			fprintf(out, "\n# %s\n", comment);
		write_values(out, key, values, count);
	}
	if (fclose(out) != 0) {
		remove(temp);
		lm_log("config: can't write %s", temp);
		return -1;
	}
	/* FATX won't rename over a file. */
	remove(path);
	if (rename(temp, path) != 0) {
		lm_log("config: can't rename %s to %s", temp, path);
		return -1;
	}
	return 0;
}
