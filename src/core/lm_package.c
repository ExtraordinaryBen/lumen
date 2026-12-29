#include "lm_package.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#include <mbedtls/md.h>
#include <mbedtls/pk.h>
#include <mbedtls/sha256.h>

#include "miniz.h"

#include "lm_app.h"
#include "lm_platform.h"

enum {
	READ_BYTES = 64 * 1024,
	/* FATX names have 42 characters at most, and each file is <name>.part first. */
	MAX_NAME = 42 - 5,
	MAX_PATH_CHARS = 200,
	SHA256_BYTES = 32,
	HEX_BYTES = 2 * SHA256_BYTES + 1,
};

typedef enum job_kind {
	JOB_VERIFY,
	JOB_SHA256,
	JOB_UNZIP,
} job_kind;

typedef struct job_file {
	char *path;
	/* Its name in the zip. */
	char *from;
	uint64_t size;
	char sha256[HEX_BYTES];
} job_file;

struct lm_package_job {
	job_kind kind;
	pthread_t thread;
	int thread_started;
	/* data and signature, or the file's path in path and the folder. */
	unsigned char *data;
	size_t bytes;
	unsigned char *signature;
	size_t signature_bytes;
	char *key;
	char *path;
	char *folder;
	job_file *files;
	size_t count, room;
	/* Under the lock. */
	pthread_mutex_t lock;
	uint64_t done, total;
	int cancelled;
	int finished;
	/* The thread's until finished. */
	int ok;
	char error[256];
	char digest[HEX_BYTES];
};

/* On the thread: bytes more done; whether to go on. */
static int advance(lm_package_job *job, uint64_t bytes)
{
	pthread_mutex_lock(&job->lock);
	job->done += bytes;
	const int go_on = !job->cancelled;
	pthread_mutex_unlock(&job->lock);
	if (!go_on)
		snprintf(job->error, sizeof job->error, "cancelled");
	return go_on;
}

static void to_hex(const unsigned char hash[SHA256_BYTES], char hex[HEX_BYTES])
{
	for (int i = 0; i < SHA256_BYTES; i++)
		snprintf(hex + 2 * i, 3, "%02x", hash[i]);
}

int lm_package_path_ok(const char *path)
{
	if (strlen(path) > MAX_PATH_CHARS)
		return 0;
	for (const char *name = path;;) {
		const size_t length = strcspn(name, "/");
		/* A name of dots alone is this folder or the one above; one ending in a dot or a space loses it on some disks. */
		if (length == 0 || length > MAX_NAME || name[length - 1] == '.' || name[length - 1] == ' ')
			return 0;
		for (size_t i = 0; i < length; i++)
			if ((unsigned char)name[i] < 0x20 || (unsigned char)name[i] > 0x7e || strchr("\\:*?\"<>|", name[i]))
				return 0;
		if (name[length] == '\0')
			return 1;
		name += length + 1;
	}
}

/* folder and path as this platform writes them; 0 when it fits. */
static int target_path(char *out, size_t out_bytes, const char *folder, const char *path)
{
	const size_t start = strlen(folder) + 1;
	if (lm_path_join(out, out_bytes, folder, path) != 0)
		return -1;
	for (char *c = out + start - 1; *c; c++)
		if (*c == '/')
			*c = lm_sep;
	return 0;
}

/* The folders above a file in folder: made, or, those left empty, removed, the deepest first. */
static void make_parents(const char *folder, const char *path)
{
	char parent[LM_PATH_BYTES], part[LM_PATH_BYTES];
	for (const char *slash = strchr(path, '/'); slash; slash = strchr(slash + 1, '/')) {
		snprintf(part, sizeof part, "%.*s", (int)(slash - path), path);
		if (target_path(parent, sizeof parent, folder, part) == 0)
			mkdir(parent, 0777);
	}
}

static void remove_parents(const char *folder, const char *path)
{
	char parent[LM_PATH_BYTES], part[LM_PATH_BYTES];
	snprintf(part, sizeof part, "%s", path);
	for (char *slash; (slash = strrchr(part, '/')) != NULL;) {
		*slash = '\0';
		/* remove takes a folder only while it's empty. */
		if (target_path(parent, sizeof parent, folder, part) == 0)
			remove(parent);
	}
}

static void run_verify(lm_package_job *job)
{
	unsigned char hash[SHA256_BYTES];
	mbedtls_pk_context key;
	mbedtls_pk_init(&key);
	if (mbedtls_pk_parse_public_key(&key, (const unsigned char *)job->key, strlen(job->key) + 1) != 0)
		snprintf(job->error, sizeof job->error, "the key isn't a public key in PEM");
	else if (mbedtls_sha256(job->data, job->bytes, hash, 0) != 0 ||
		mbedtls_pk_verify(&key, MBEDTLS_MD_SHA256, hash, sizeof hash, job->signature, job->signature_bytes) != 0)
		snprintf(job->error, sizeof job->error, "the signature isn't the key's");
	else
		job->ok = 1;
	mbedtls_pk_free(&key);
}

static void run_sha256(lm_package_job *job)
{
	FILE *file = fopen(job->path, "rb");
	unsigned char *buffer = malloc(READ_BYTES);
	mbedtls_sha256_context sha;
	mbedtls_sha256_init(&sha);
	struct stat info;
	if (stat(job->path, &info) == 0) {
		pthread_mutex_lock(&job->lock);
		job->total = (uint64_t)info.st_size;
		pthread_mutex_unlock(&job->lock);
	}
	int good = file && buffer && mbedtls_sha256_starts(&sha, 0) == 0;
	size_t bytes;
	while (good && (bytes = fread(buffer, 1, READ_BYTES, file)) > 0)
		good = mbedtls_sha256_update(&sha, buffer, bytes) == 0 && advance(job, bytes);
	unsigned char hash[SHA256_BYTES];
	if (good && !ferror(file) && mbedtls_sha256_finish(&sha, hash) == 0) {
		to_hex(hash, job->digest);
		job->ok = 1;
	} else if (job->error[0] == '\0') {
		snprintf(job->error, sizeof job->error, "can't read %s", job->path);
	}
	mbedtls_sha256_free(&sha);
	free(buffer);
	if (file)
		fclose(file);
}

static size_t read_zip(void *user, mz_uint64 offset, void *buffer, size_t bytes)
{
	FILE *file = user;
	return fseek(file, (long)offset, SEEK_SET) == 0 ? fread(buffer, 1, bytes, file) : 0;
}

typedef struct sink {
	lm_package_job *job;
	FILE *file;
	mbedtls_sha256_context sha;
	uint64_t left;
} sink;

static size_t write_file(void *user, mz_uint64 offset, const void *data, size_t bytes)
{
	sink *to = user;
	(void)offset;
	if (bytes > to->left || fwrite(data, 1, bytes, to->file) != bytes ||
		mbedtls_sha256_update(&to->sha, data, bytes) != 0 || !advance(to->job, bytes))
		return 0;
	to->left -= bytes;
	return bytes;
}

/* One of the files written beside its place as <name>.part, and checked; whether it's as it should be. */
static int unpack(lm_package_job *job, mz_zip_archive *zip, const job_file *file)
{
	char target[LM_PATH_BYTES], part[LM_PATH_BYTES + 8];
	const int index = mz_zip_reader_locate_file(zip, file->from, NULL, MZ_ZIP_FLAG_CASE_SENSITIVE);
	mz_zip_archive_file_stat info;
	if (index < 0 || !mz_zip_reader_file_stat(zip, (mz_uint)index, &info) || info.m_is_directory ||
		info.m_uncomp_size != file->size) {
		snprintf(job->error, sizeof job->error, "the zip hasn't %s at the size it should be", file->from);
		return 0;
	}
	if (target_path(target, sizeof target, job->folder, file->path) != 0) {
		snprintf(job->error, sizeof job->error, "%s is too long a path", file->path);
		return 0;
	}
	snprintf(part, sizeof part, "%s.part", target);
	make_parents(job->folder, file->path);
	sink to = { .job = job, .file = fopen(part, "wb"), .left = file->size };
	if (to.file == NULL) {
		snprintf(job->error, sizeof job->error, "can't write %s", part);
		return 0;
	}
	unsigned char hash[SHA256_BYTES];
	char hex[HEX_BYTES];
	mbedtls_sha256_init(&to.sha);
	const int unpacked = mbedtls_sha256_starts(&to.sha, 0) == 0 &&
		mz_zip_reader_extract_to_callback(zip, (mz_uint)index, write_file, &to, 0) && to.left == 0 &&
		mbedtls_sha256_finish(&to.sha, hash) == 0;
	mbedtls_sha256_free(&to.sha);
	const int full = ferror(to.file);
	const int closed = fclose(to.file) == 0;
	if (job->error[0])
		return 0;
	if (full || !closed) {
		snprintf(job->error, sizeof job->error, "can't write %s: is the disk full?", part);
		return 0;
	}
	if (!unpacked) {
		snprintf(job->error, sizeof job->error, "%s didn't unpack: %s", file->path,
			mz_zip_get_error_string(mz_zip_get_last_error(zip)));
		return 0;
	}
	to_hex(hash, hex);
	if (strcasecmp(hex, file->sha256) != 0) {
		snprintf(job->error, sizeof job->error, "%s isn't the file it should be: its checksum differs", file->path);
		return 0;
	}
	return 1;
}

static void run_unzip(lm_package_job *job)
{
	FILE *file = fopen(job->path, "rb");
	struct stat info;
	if (file == NULL || stat(job->path, &info) != 0) {
		snprintf(job->error, sizeof job->error, "can't read %s", job->path);
		if (file)
			fclose(file);
		return;
	}
	mz_zip_archive zip;
	memset(&zip, 0, sizeof zip);
	zip.m_pRead = read_zip;
	zip.m_pIO_opaque = file;
	int good = mz_zip_reader_init(&zip, (mz_uint64)info.st_size, 0) != 0;
	if (!good)
		snprintf(job->error, sizeof job->error, "not a zip: %s", mz_zip_get_error_string(mz_zip_get_last_error(&zip)));
	mkdir(job->folder, 0777);
	size_t written = 0;
	while (good && written < job->count)
		good = unpack(job, &zip, &job->files[written++]);
	mz_zip_reader_end(&zip);
	fclose(file);
	/* Every file is there and right: each put in place. */
	char target[LM_PATH_BYTES], part[LM_PATH_BYTES + 8];
	const int checked = good;
	for (size_t i = 0; i < written; i++) {
		if (target_path(target, sizeof target, job->folder, job->files[i].path) != 0)
			continue;
		snprintf(part, sizeof part, "%s.part", target);
		if (checked) {
			/* FATX won't rename over a file. */
			remove(target);
			if (rename(part, target) == 0)
				continue;
			if (good)
				snprintf(job->error, sizeof job->error, "can't put %s in place", target);
			good = 0;
		}
		remove(part);
		remove_parents(job->folder, job->files[i].path);
	}
	if (!good)
		remove(job->folder);
	job->ok = good;
}

static void *run(void *arg)
{
	lm_package_job *job = arg;
	lm_thread_background();
	if (job->kind == JOB_VERIFY)
		run_verify(job);
	else if (job->kind == JOB_SHA256)
		run_sha256(job);
	else
		run_unzip(job);
	pthread_mutex_lock(&job->lock);
	job->finished = 1;
	pthread_mutex_unlock(&job->lock);
	return NULL;
}

static lm_package_job *make_job(job_kind kind)
{
	lm_package_job *job = calloc(1, sizeof *job);
	if (job) {
		job->kind = kind;
		pthread_mutex_init(&job->lock, NULL);
	}
	return job;
}

/* Starts job when good, else frees it, with why. */
static lm_package_job *start(lm_package_job *job, int good, char *error, size_t error_bytes)
{
	if (job && good && pthread_create(&job->thread, NULL, run, job) == 0) {
		job->thread_started = 1;
		return job;
	}
	snprintf(error, error_bytes, "no memory or thread for it");
	lm_package_free(job);
	return NULL;
}

static void *copy_of(const void *data, size_t bytes)
{
	void *copy = malloc(bytes ? bytes : 1);
	if (copy)
		memcpy(copy, data, bytes);
	return copy;
}

lm_package_job *lm_package_verify(const void *data, size_t bytes, const void *signature, size_t signature_bytes,
	const char *key_pem, char *error, size_t error_bytes)
{
	lm_package_job *job = make_job(JOB_VERIFY);
	int good = 0;
	if (job) {
		job->data = copy_of(data, bytes);
		job->bytes = bytes;
		job->signature = copy_of(signature, signature_bytes);
		job->signature_bytes = signature_bytes;
		job->key = strdup(key_pem);
		good = job->data && job->signature && job->key;
	}
	return start(job, good, error, error_bytes);
}

lm_package_job *lm_package_sha256(const char *path, char *error, size_t error_bytes)
{
	lm_package_job *job = make_job(JOB_SHA256);
	return start(job, job && (job->path = strdup(path)) != NULL, error, error_bytes);
}

lm_package_job *lm_package_unzip(const char *zip, const char *folder, const lm_package_file *files, size_t count,
	char *error, size_t error_bytes)
{
	for (size_t i = 0; i < count; i++) {
		if (!lm_package_path_ok(files[i].path) || strlen(files[i].sha256) != HEX_BYTES - 1) {
			snprintf(error, error_bytes, "%.200s isn't a path a folder takes, or has no SHA-256", files[i].path);
			return NULL;
		}
	}
	lm_package_job *job = make_job(JOB_UNZIP);
	int good = 0;
	if (job) {
		job->path = strdup(zip);
		job->folder = strdup(folder);
		job->files = calloc(count ? count : 1, sizeof *job->files);
		job->room = count;
		good = job->path && job->folder && job->files;
		for (; good && job->count < count; job->count++) {
			job_file *file = &job->files[job->count];
			file->size = files[job->count].size;
			job->total += file->size;
			snprintf(file->sha256, sizeof file->sha256, "%s", files[job->count].sha256);
			const char *from = files[job->count].from ? files[job->count].from : files[job->count].path;
			file->path = strdup(files[job->count].path);
			file->from = strdup(from);
			good = file->path && file->from;
		}
	}
	return start(job, good, error, error_bytes);
}

int lm_package_poll(lm_package_job *job, const char **error)
{
	pthread_mutex_lock(&job->lock);
	const int finished = job->finished;
	pthread_mutex_unlock(&job->lock);
	if (!finished)
		return 0;
	*error = job->error;
	return job->ok ? 1 : -1;
}

const char *lm_package_digest(const lm_package_job *job)
{
	return job->digest;
}

void lm_package_progress(lm_package_job *job, uint64_t *done, uint64_t *total)
{
	pthread_mutex_lock(&job->lock);
	*done = job->done;
	*total = job->total;
	pthread_mutex_unlock(&job->lock);
}

void lm_package_cancel(lm_package_job *job)
{
	pthread_mutex_lock(&job->lock);
	job->cancelled = 1;
	pthread_mutex_unlock(&job->lock);
}

void lm_package_free(lm_package_job *job)
{
	if (job == NULL)
		return;
	if (job->thread_started) {
		lm_package_cancel(job);
		pthread_join(job->thread, NULL);
	}
	pthread_mutex_destroy(&job->lock);
	for (size_t i = 0; job->files && i < job->room; i++) {
		free(job->files[i].path);
		free(job->files[i].from);
	}
	free(job->files);
	free(job->data);
	free(job->signature);
	free(job->key);
	free(job->path);
	free(job->folder);
	free(job);
}
