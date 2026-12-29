#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>

#include "lm_config.h"


static int failures;

#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)

static int write_file(const char *path, const char *text)
{
	FILE *f = fopen(path, "w");
	if (!f) return -1;
	fputs(text, f);
	return fclose(f) == 0 ? 0 : -1;
}

static char *read_file(const char *path)
{
	FILE *f = fopen(path, "rb");
	long n;
	char *buf;
	if (!f) return NULL;
	fseek(f, 0, SEEK_END);
	n = ftell(f);
	fseek(f, 0, SEEK_SET);
	buf = malloc((size_t)n + 1);
	if (!buf) { fclose(f); return NULL; }
	if (fread(buf, 1, (size_t)n, f) != (size_t)n) { free(buf); fclose(f); return NULL; }
	buf[n] = '\0';
	fclose(f);
	return buf;
}

int main(void)
{
	char dir[] = "/tmp/lumen-config-XXXXXX";
	char path[512];
	char *text;
	const char *vals2[] = { "hdd:\\Games", "usb0:\\Games" };
	const char *vals1[] = { "yes" };
	const char *vals0[] = { NULL };

	CHECK(mkdtemp(dir) != NULL);

	CHECK(lm_config_write(dir, "scan", vals2, 2, "Folders to look for games in.") == 0);
	snprintf(path, sizeof path, "%s/lumen.ini", dir);
	text = read_file(path);
	CHECK(text != NULL);
	CHECK(strstr(text, "scan = hdd:\\Games\n") != NULL);
	CHECK(strstr(text, "scan = usb0:\\Games\n") != NULL);
	free(text);

	CHECK(lm_config_write(dir, "clock", vals1, 1, "Clock.") == 0);
	text = read_file(path);
	CHECK(text != NULL);
	CHECK(strstr(text, "scan = hdd:\\Games\n") != NULL);
	CHECK(strstr(text, "clock = yes\n") != NULL);
	free(text);

	CHECK(lm_config_write(dir, "scan", vals1, 1, "Folders to look for games in.") == 0);
	text = read_file(path);
	CHECK(text != NULL);
	CHECK(strstr(text, "scan = yes\n") != NULL);
	CHECK(strstr(text, "usb0:\\Games") == NULL);
	free(text);

	CHECK(lm_config_write(dir, "scan", vals0, 0, "Folders to look for games in.") == 0);
	text = read_file(path);
	CHECK(text != NULL);
	CHECK(strstr(text, "scan =\n") != NULL);
	free(text);

	CHECK(write_file(path, "# keep me\nscan = old\nother = 1\nscan = older\n") == 0);
	CHECK(lm_config_write(dir, "scan", vals2, 2, NULL) == 0);
	text = read_file(path);
	CHECK(text != NULL);
	CHECK(strstr(text, "# keep me\n") != NULL);
	CHECK(strstr(text, "other = 1\n") != NULL);
	CHECK(strstr(text, "scan = old") == NULL);
	CHECK(strstr(text, "scan = hdd:\\Games\nscan = usb0:\\Games\n") != NULL);
	free(text);

	unlink(path);
	rmdir(dir);
	printf(failures ? "%d FAILED\n" : "all config tests passed\n", failures);
	return failures != 0;
}
