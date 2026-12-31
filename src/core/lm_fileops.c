#include "lm_fileops.h"

#include <dirent.h>
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>

#include "lm_app.h"
#include "lm_platform.h"

enum {
	/* Read and written at a time, between looks at whether to stop. */
	CHUNK_BYTES = 1024 * 1024,
	/* FATX's longest name. */
	NAME_MAX_BYTES = 42,
};

/* A file on its way into the place of another, in the same folder until it's whole. */
static const char PART_NAME[] = "~lumen-copy.part";

struct lm_fileop {
	lm_fileop_kind kind;
	lm_fileop_clash clash;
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
	pthread_mutex_lock(&op->lock);
	op->progress.folders_total++;
	pthread_mutex_unlock(&op->lock);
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

static int copy_bytes(lm_fileop *op, const char *from, const char *to)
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

/* The whole file at part put in place of the one at to, which goes only now. FATX won't rename over a file. */
static int swap_in(lm_fileop *op, const char *part, const char *to)
{
	if (remove(to) != 0)
		return fail(op, "can't replace %s: %s", to);
	if (rename(part, to) != 0)
		return fail(op, "can't replace %s: %s", to);
	return 0;
}

static int part_beside(const char *path, char *out, size_t out_bytes)
{
	char folder[LM_PATH_BYTES];
	return lm_path_parent(path, folder, sizeof folder, NULL, 0) == 0 && lm_path_join(out, out_bytes, folder, PART_NAME) == 0 ? 0 : -1;
}

/* Says why when what's at to can't make way for a file or, with dir, take a folder's files. */
static int types_differ(lm_fileop *op, const struct stat *there, int dir, const char *to)
{
	if (!S_ISDIR(there->st_mode) == !dir)
		return 0;
	char text[LM_PATH_BYTES + 64];
	snprintf(text, sizeof text, dir ? "%s is a file, not a folder" : "%s is a folder, not a file", to);
	fail_with(op, text);
	return 1;
}

static int copy_file(lm_fileop *op, const char *from, const char *to)
{
	struct stat there;
	char part[LM_PATH_BYTES];
	if (stat(to, &there) != 0)
		return copy_bytes(op, from, to);
	if (types_differ(op, &there, 0, to))
		return -1;
	if (part_beside(to, part, sizeof part) != 0) {
		fail_with(op, "a path is too long");
		return -1;
	}
	if (copy_bytes(op, from, part) != 0)
		return -1;
	if (swap_in(op, part, to) != 0) {
		/* Kept if the old one has gone already: it's the only one then. */
		if (stat(to, &there) == 0)
			remove(part);
		return -1;
	}
	return 0;
}

static int copy_tree(lm_fileop *op, const char *from, const char *to)
{
	struct stat info;
	if (stat(from, &info) != 0)
		return fail(op, "can't read %s: %s", from);
	if (!S_ISDIR(info.st_mode))
		return copy_file(op, from, to);
	struct stat there;
	if (stat(to, &there) == 0) {
		if (types_differ(op, &there, 1, to))
			return -1;
	} else if (mkdir(to, 0755) != 0) {
		return fail(op, "can't make %s: %s", to);
	}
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

static int delete_tree(lm_fileop *op, const char *path, int counted)
{
	struct stat info;
	if (stat_entry(path, &info) != 0)
		return fail(op, "can't delete %s: %s", path);
	working_on(op, path);
	if (!S_ISDIR(info.st_mode)) {
		if (remove(path) != 0)
			return fail(op, "can't delete %s: %s", path);
		if (counted)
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
			result = delete_tree(op, child, counted);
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

int lm_fileop_same_path(const char *a, const char *b)
{
	return strcmp(lm_platform_name, "host") != 0 ? strcasecmp(a, b) == 0 : strcmp(a, b) == 0;
}

/* Whether path is folder or something in it. */
static int within(const char *path, const char *folder)
{
	const size_t length = strlen(folder);
	const int same = strcmp(lm_platform_name, "host") != 0 ? strncasecmp(path, folder, length) == 0 :
		strncmp(path, folder, length) == 0;
	return same && (path[length] == '\0' || path[length] == lm_sep || (length && folder[length - 1] == lm_sep));
}

/* Where source goes by its own name, whether something is there, and whether that's source itself. */
static int place_of(const char *source, const char *destination, char *out, size_t out_bytes, int *taken, int *itself)
{
	const char *slash = strrchr(source, lm_sep);
	struct stat info;
	*taken = *itself = 0;
	if (lm_path_join(out, out_bytes, destination, slash && slash[1] ? slash + 1 : source) != 0)
		return -1;
	*itself = lm_fileop_same_path(source, out);
	*taken = stat(out, &info) == 0;
	return 0;
}

size_t lm_fileop_clashes(const char (*sources)[LM_PATH_BYTES], size_t count, const char *destination, size_t *first)
{
	size_t clashes = 0;
	for (size_t i = 0; i < count; i++) {
		char place[LM_PATH_BYTES];
		int taken, itself;
		if (place_of(sources[i], destination, place, sizeof place, &taken, &itself) != 0 || !taken || itself)
			continue;
		if (clashes++ == 0 && first)
			*first = i;
	}
	return clashes;
}

/* Whether the destination's drive has room for bytes more; it says so when it hasn't. Unknown counts as room. */
static int room_for(lm_fileop *op, uint64_t bytes)
{
	struct statvfs info;
	if (statvfs(op->destination, &info) != 0 || info.f_blocks == 0)
		return 1;
	const uint64_t room = (uint64_t)info.f_bavail * (info.f_frsize ? info.f_frsize : info.f_bsize);
	if (bytes <= room)
		return 1;
	char need[32], have[32], text[128];
	lm_size_text(bytes, need, sizeof need);
	lm_size_text(room, have, sizeof have);
	snprintf(text, sizeof text, "not enough room: it takes %s, and %s is free", need, have);
	fail_with(op, text);
	return 0;
}

/* The files and bytes under path counted as done, before a rename moves them all at once. */
static void tally(const char *path, size_t *files, uint64_t *bytes)
{
	struct stat info;
	if (stat(path, &info) != 0)
		return;
	if (!S_ISDIR(info.st_mode)) {
		(*files)++;
		*bytes += (uint64_t)info.st_size;
		return;
	}
	DIR *dir = opendir(path);
	if (dir == NULL)
		return;
	struct dirent *entry;
	char child[LM_PATH_BYTES];
	while ((entry = readdir(dir)) != NULL)
		if (strcmp(entry->d_name, ".") != 0 && strcmp(entry->d_name, "..") != 0 &&
			lm_path_join(child, sizeof child, path, entry->d_name) == 0)
			tally(child, files, bytes);
	closedir(dir);
}

/* from moved to to: a rename within a drive, a copy and a delete to another. A folder that's there is merged into, and a
 * file there replaced. */
static int move_tree(lm_fileop *op, const char *from, const char *to)
{
	struct stat info, there;
	if (stat(from, &info) != 0)
		return fail(op, "can't read %s: %s", from);
	const int dir = S_ISDIR(info.st_mode) != 0;
	working_on(op, from);
	size_t files = 0;
	uint64_t bytes = 0;
	if (stat(to, &there) != 0) {
		tally(from, &files, &bytes);
		if (rename(from, to) == 0) {
			add_done(op, files, bytes);
			return 0;
		}
		/* To another drive. */
		return room_for(op, bytes) && copy_tree(op, from, to) == 0 ? delete_tree(op, from, 0) : -1;
	}
	if (types_differ(op, &there, dir, to))
		return -1;
	if (!dir) {
		char part[LM_PATH_BYTES];
		if (part_beside(to, part, sizeof part) != 0) {
			fail_with(op, "a path is too long");
			return -1;
		}
		remove(part);
		if (rename(from, part) != 0)
			return copy_file(op, from, to) == 0 ? delete_tree(op, from, 0) : -1;
		if (swap_in(op, part, to) != 0) {
			/* Back where it was. */
			rename(part, from);
			return -1;
		}
		add_done(op, 1, (uint64_t)info.st_size);
		return 0;
	}
	DIR *entries = opendir(from);
	if (entries == NULL)
		return fail(op, "can't read %s: %s", from);
	int result = 0;
	struct dirent *entry;
	char child_from[LM_PATH_BYTES], child_to[LM_PATH_BYTES];
	while (result == 0 && (entry = readdir(entries)) != NULL) {
		if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0)
			continue;
		if (stopping(op)) {
			result = -1;
		} else if (lm_path_join(child_from, sizeof child_from, from, entry->d_name) != 0 ||
			lm_path_join(child_to, sizeof child_to, to, entry->d_name) != 0) {
			fail_with(op, "a path is too long");
			result = -1;
		} else {
			result = move_tree(op, child_from, child_to);
		}
	}
	closedir(entries);
	if (result == 0 && rmdir(from) != 0)
		return fail(op, "can't delete %s: %s", from);
	return result;
}

/* One source copied or moved. */
static int put(lm_fileop *op, const char *source)
{
	char target[LM_PATH_BYTES], text[LM_PATH_BYTES + 32];
	int taken = 0, itself = 0;
	if (within(op->destination, source)) {
		snprintf(text, sizeof text, "can't put %s inside itself", source);
		fail_with(op, text);
		return -1;
	}
	int placed = place_of(source, op->destination, target, sizeof target, &taken, &itself);
	if (placed == 0 && itself && op->kind == LM_FILEOP_MOVE) {
		size_t files = 0;
		uint64_t bytes = 0;
		tally(source, &files, &bytes);
		add_done(op, files, bytes);
		return 0;
	}
	if (placed == 0 && taken) {
		struct stat from, there;
		/* Replaced only like by like, and never the folder the source is in. */
		const int replace = op->clash == LM_CLASH_REPLACE && !itself && stat(source, &from) == 0 && stat(target, &there) == 0 &&
			!S_ISDIR(from.st_mode) == !S_ISDIR(there.st_mode) && !within(source, target);
		if (!replace)
			placed = destination_for(op, source, target, sizeof target);
	}
	if (placed != 0) {
		snprintf(text, sizeof text, "no free name for %s there", source);
		fail_with(op, text);
		return -1;
	}
	return op->kind == LM_FILEOP_MOVE ? move_tree(op, source, target) : copy_tree(op, source, target);
}

/* Whether a source is left out, its name being taken. */
static int left_out(const lm_fileop *op, const char *source)
{
	return op->clash == LM_CLASH_SKIP && op->destination[0] &&
		lm_fileop_clashes((const char(*)[LM_PATH_BYTES])source, 1, op->destination, NULL) != 0;
}

static void *run(void *arg)
{
	lm_fileop *op = arg;
	/* Those left out go first, so they're neither counted nor, once something of their name is made, looked at again. */
	size_t kept = 0;
	for (size_t i = 0; i < op->count; i++) {
		if (left_out(op, op->sources[i]))
			continue;
		if (kept != i)
			memcpy(op->sources[kept], op->sources[i], sizeof op->sources[0]);
		kept++;
	}
	pthread_mutex_lock(&op->lock);
	op->progress.skipped = op->count - kept;
	pthread_mutex_unlock(&op->lock);
	op->count = kept;
	for (size_t i = 0; i < op->count && !stopping(op); i++)
		count(op, op->sources[i]);
	pthread_mutex_lock(&op->lock);
	op->progress.counting = 0;
	const uint64_t total = op->progress.bytes_total;
	pthread_mutex_unlock(&op->lock);
	/* Replacing may give back as much as it takes, so only the drive can say then. */
	const int fits = op->kind != LM_FILEOP_COPY || op->clash == LM_CLASH_REPLACE || room_for(op, total);
	for (size_t i = 0; fits && op->kind != LM_FILEOP_MEASURE && i < op->count && !stopping(op); i++)
		if ((op->kind == LM_FILEOP_DELETE ? delete_tree(op, op->sources[i], 1) : put(op, op->sources[i])) != 0)
			break;
	pthread_mutex_lock(&op->lock);
	op->progress.cancelled = op->stop;
	op->progress.done = 1;
	pthread_mutex_unlock(&op->lock);
	return NULL;
}

lm_fileop *lm_fileop_start(lm_fileop_kind kind, const char (*sources)[LM_PATH_BYTES], size_t count, const char *destination,
	lm_fileop_clash clash, char *error, size_t error_bytes)
{
	lm_fileop *op = calloc(1, sizeof *op);
	if (op == NULL || count == 0 || (op->sources = calloc(count, sizeof *op->sources)) == NULL ||
		((kind == LM_FILEOP_COPY || kind == LM_FILEOP_MOVE) && (op->buffer = malloc(CHUNK_BYTES)) == NULL)) {
		snprintf(error, error_bytes, count ? "out of memory" : "nothing to do");
		if (op) {
			free(op->sources);
			free(op);
		}
		return NULL;
	}
	op->kind = kind;
	op->clash = clash;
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
