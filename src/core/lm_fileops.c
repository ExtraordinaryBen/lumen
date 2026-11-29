#include "lm_fileops.h"

#include <dirent.h>
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#include "lm_platform.h"

enum {
	/* Read and written at a time, between looks at whether to stop. */
	CHUNK_BYTES = 1024 * 1024,
	/* FATX's longest name. */
	NAME_MAX_BYTES = 42,
};

struct lm_fileop {
	lm_fileop_kind kind;
	char (*sources)[LM_PATH_BYTES];
	size_t count;
	char destination[LM_PATH_BYTES];
	pthread_t thread;
	pthread_mutex_t lock;
	lm_fileop_progress progress;
	int stop;
	unsigned char *buffer;
};

static int stopping(lm_fileop *op)
{
	pthread_mutex_lock(&op->lock);
	const int stop = op->stop;
	pthread_mutex_unlock(&op->lock);
	return stop;
}

/* Sets the error, unless one is set; -1 for returning. */
static int fail(lm_fileop *op, const char *format, const char *path)
{
	pthread_mutex_lock(&op->lock);
	if (op->progress.error[0] == '\0')
		snprintf(op->progress.error, sizeof op->progress.error, format, path, strerror(errno));
	pthread_mutex_unlock(&op->lock);
	return -1;
}

/* An error of the operation's own, rather than the system's. */
static void fail_with(lm_fileop *op, const char *text)
{
	pthread_mutex_lock(&op->lock);
	if (op->progress.error[0] == '\0')
		snprintf(op->progress.error, sizeof op->progress.error, "%s", text);
	pthread_mutex_unlock(&op->lock);
}

static void working_on(lm_fileop *op, const char *path)
{
	const char *name = strrchr(path, lm_sep);
	pthread_mutex_lock(&op->lock);
	snprintf(op->progress.current, sizeof op->progress.current, "%s", name ? name + 1 : path);
	pthread_mutex_unlock(&op->lock);
}

static void add_done(lm_fileop *op, size_t files, uint64_t bytes)
{
	pthread_mutex_lock(&op->lock);
	op->progress.files_done += files;
	op->progress.bytes_done += bytes;
	pthread_mutex_unlock(&op->lock);
}

/* The files and bytes under path, counted into the totals. */
static void count(lm_fileop *op, const char *path)
{
	struct stat info;
	if (stat(path, &info) != 0)
		return;
	if (!S_ISDIR(info.st_mode)) {
		pthread_mutex_lock(&op->lock);
		op->progress.files_total++;
		op->progress.bytes_total += (uint64_t)info.st_size;
		pthread_mutex_unlock(&op->lock);
		return;
	}
	DIR *dir = opendir(path);
	if (dir == NULL)
		return;
	struct dirent *entry;
	char child[LM_PATH_BYTES];
	while ((entry = readdir(dir)) != NULL && !stopping(op)) {
		if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0)
			continue;
		if (lm_path_join(child, sizeof child, path, entry->d_name) == 0)
			count(op, child);
	}
	closedir(dir);
}

static int copy_file(lm_fileop *op, const char *from, const char *to)
{
	working_on(op, from);
	FILE *in = fopen(from, "rb");
	if (in == NULL)
		return fail(op, "can't read %s: %s", from);
	FILE *out = fopen(to, "wb");
	if (out == NULL) {
		fclose(in);
		return fail(op, "can't write %s: %s", to);
	}
	int result = 0;
	size_t got;
	uint64_t copied = 0;
	while ((got = fread(op->buffer, 1, CHUNK_BYTES, in)) > 0) {
		if (fwrite(op->buffer, 1, got, out) != got) {
			result = fail(op, "can't write %s: %s", to);
			break;
		}
		copied += got;
		add_done(op, 0, got);
		if (stopping(op)) {
			result = -1;
			break;
		}
	}
	if (result == 0 && ferror(in))
		result = fail(op, "can't read %s: %s", from);
	fclose(in);
	if (fclose(out) != 0 && result == 0)
		result = fail(op, "can't write %s: %s", to);
	if (result != 0) {
		remove(to);
		/* What was counted for it, taken back, so the bytes still add up. */
		pthread_mutex_lock(&op->lock);
		op->progress.bytes_done -= copied;
		pthread_mutex_unlock(&op->lock);
		return -1;
	}
	add_done(op, 1, 0);
	return 0;
}

static int copy_tree(lm_fileop *op, const char *from, const char *to)
{
	struct stat info;
	if (stat(from, &info) != 0)
		return fail(op, "can't read %s: %s", from);
	if (!S_ISDIR(info.st_mode))
		return copy_file(op, from, to);
	if (mkdir(to, 0755) != 0 && errno != EEXIST)
		return fail(op, "can't make %s: %s", to);
	DIR *dir = opendir(from);
	if (dir == NULL)
		return fail(op, "can't read %s: %s", from);
	int result = 0;
	struct dirent *entry;
	char child_from[LM_PATH_BYTES], child_to[LM_PATH_BYTES];
	while (result == 0 && (entry = readdir(dir)) != NULL) {
		if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0)
			continue;
		if (stopping(op)) {
			result = -1;
			break;
		}
		if (lm_path_join(child_from, sizeof child_from, from, entry->d_name) != 0 ||
			lm_path_join(child_to, sizeof child_to, to, entry->d_name) != 0) {
			fail_with(op, "a path is too long");
			result = -1;
			break;
		}
		result = copy_tree(op, child_from, child_to);
	}
	closedir(dir);
	return result;
}

/* The entry itself, not what a link on a PC points to, so deleting a link to a folder leaves the folder; FATX has no
 * links, and xsdk no lstat. */
static int stat_entry(const char *path, struct stat *info)
{
#ifdef __XSDK__
	return stat(path, info);
#else
	return lstat(path, info);
#endif
}

static int delete_tree(lm_fileop *op, const char *path)
{
	struct stat info;
	if (stat_entry(path, &info) != 0)
		return fail(op, "can't delete %s: %s", path);
	working_on(op, path);
	if (!S_ISDIR(info.st_mode)) {
		if (remove(path) != 0)
			return fail(op, "can't delete %s: %s", path);
		add_done(op, 1, (uint64_t)info.st_size);
		return 0;
	}
	DIR *dir = opendir(path);
	if (dir == NULL)
		return fail(op, "can't read %s: %s", path);
	int result = 0;
	struct dirent *entry;
	char child[LM_PATH_BYTES];
	while (result == 0 && (entry = readdir(dir)) != NULL) {
		if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0)
			continue;
		if (stopping(op)) {
			result = -1;
			break;
		}
		if (lm_path_join(child, sizeof child, path, entry->d_name) == 0)
			result = delete_tree(op, child);
	}
	closedir(dir);
	if (result == 0 && rmdir(path) != 0)
		return fail(op, "can't delete %s: %s", path);
	return result;
}

/* Where source goes in the destination: its name, or "name (2).ext" and so on when that's taken, kept within FATX's
 * 42 characters. */
static int destination_for(lm_fileop *op, const char *source, char *out, size_t out_bytes)
{
	const char *slash = strrchr(source, lm_sep);
	const char *name = slash && slash[1] ? slash + 1 : source;
	if (lm_path_join(out, out_bytes, op->destination, name) != 0)
		return -1;
	struct stat info;
	if (stat(out, &info) != 0)
		return 0;
	const char *dot = strrchr(name, '.');
	const size_t stem = dot && dot != name ? (size_t)(dot - name) : strlen(name);
	const char *ext = dot && dot != name ? dot : "";
	for (int n = 2; n < 1000; n++) {
		char suffix[16], candidate[NAME_MAX_BYTES * 2];
		snprintf(suffix, sizeof suffix, " (%d)", n);
		const size_t room = NAME_MAX_BYTES - strlen(suffix) - strlen(ext);
		snprintf(candidate, sizeof candidate, "%.*s%s%s", (int)(stem < room ? stem : room), name, suffix, ext);
		if (lm_path_join(out, out_bytes, op->destination, candidate) != 0)
			return -1;
		if (stat(out, &info) != 0)
			return 0;
	}
	return -1;
}

static void *run(void *arg)
{
	lm_fileop *op = arg;
	for (size_t i = 0; i < op->count && !stopping(op); i++)
		count(op, op->sources[i]);
	pthread_mutex_lock(&op->lock);
	op->progress.counting = 0;
	pthread_mutex_unlock(&op->lock);
	for (size_t i = 0; i < op->count && !stopping(op); i++) {
		const char *source = op->sources[i];
		if (op->kind == LM_FILEOP_DELETE) {
			if (delete_tree(op, source) != 0)
				break;
			continue;
		}
		/* Not into itself. */
		const size_t length = strlen(source);
		if (strncmp(op->destination, source, length) == 0 &&
			(op->destination[length] == '\0' || op->destination[length] == lm_sep)) {
			char text[LM_PATH_BYTES + 32];
			snprintf(text, sizeof text, "can't put %s inside itself", source);
			fail_with(op, text);
			break;
		}
		char target[LM_PATH_BYTES];
		if (destination_for(op, source, target, sizeof target) != 0) {
			char text[LM_PATH_BYTES + 32];
			snprintf(text, sizeof text, "no free name for %s there", source);
			fail_with(op, text);
			break;
		}
		if (op->kind == LM_FILEOP_MOVE && rename(source, target) == 0) {
			/* Within a drive: done at once, its files counted as done. */
			pthread_mutex_lock(&op->lock);
			op->progress.files_done = op->progress.files_total;
			op->progress.bytes_done = op->progress.bytes_total;
			pthread_mutex_unlock(&op->lock);
			continue;
		}
		if (copy_tree(op, source, target) != 0)
			break;
		if (op->kind == LM_FILEOP_MOVE) {
			/* The copy's files were counted; the deleting isn't. */
			pthread_mutex_lock(&op->lock);
			const size_t files = op->progress.files_done;
			const uint64_t bytes = op->progress.bytes_done;
			pthread_mutex_unlock(&op->lock);
			const int deleted = delete_tree(op, source);
			pthread_mutex_lock(&op->lock);
			op->progress.files_done = files;
			op->progress.bytes_done = bytes;
			pthread_mutex_unlock(&op->lock);
			if (deleted != 0)
				break;
		}
	}
	pthread_mutex_lock(&op->lock);
	op->progress.cancelled = op->stop;
	op->progress.done = 1;
	pthread_mutex_unlock(&op->lock);
	return NULL;
}

lm_fileop *lm_fileop_start(lm_fileop_kind kind, const char (*sources)[LM_PATH_BYTES], size_t count, const char *destination,
	char *error, size_t error_bytes)
{
	lm_fileop *op = calloc(1, sizeof *op);
	if (op == NULL || count == 0 || (op->sources = calloc(count, sizeof *op->sources)) == NULL ||
		(kind != LM_FILEOP_DELETE && (op->buffer = malloc(CHUNK_BYTES)) == NULL)) {
		snprintf(error, error_bytes, count ? "out of memory" : "nothing to do");
		if (op) {
			free(op->sources);
			free(op);
		}
		return NULL;
	}
	op->kind = kind;
	op->count = count;
	memcpy(op->sources, sources, count * sizeof *op->sources);
	snprintf(op->destination, sizeof op->destination, "%s", destination ? destination : "");
	op->progress.counting = 1;
	pthread_mutex_init(&op->lock, NULL);
	if (pthread_create(&op->thread, NULL, run, op) != 0) {
		snprintf(error, error_bytes, "can't start a thread for it");
		pthread_mutex_destroy(&op->lock);
		free(op->buffer);
		free(op->sources);
		free(op);
		return NULL;
	}
	return op;
}

void lm_fileop_progress_get(lm_fileop *op, lm_fileop_progress *progress)
{
	pthread_mutex_lock(&op->lock);
	*progress = op->progress;
	pthread_mutex_unlock(&op->lock);
}

void lm_fileop_cancel(lm_fileop *op)
{
	pthread_mutex_lock(&op->lock);
	op->stop = 1;
	pthread_mutex_unlock(&op->lock);
}

void lm_fileop_free(lm_fileop *op)
{
	if (op == NULL)
		return;
	pthread_join(op->thread, NULL);
	pthread_mutex_destroy(&op->lock);
	free(op->buffer);
	free(op->sources);
	free(op);
}
