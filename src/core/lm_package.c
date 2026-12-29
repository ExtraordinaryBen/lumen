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

#include "7z.h"
#include "7zCrc.h"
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
	/* A 7z's files are packed together in blocks, often one for them all, and a block is unpacked in memory. */
	MAX_7Z_BLOCK = 200 * 1024 * 1024,
};

typedef enum job_kind {
	JOB_VERIFY,
	JOB_SHA256,
	JOB_UNZIP,
} job_kind;

typedef struct job_file {
	char *path;
	/* Its name in the zip, and in a 7z which file that is. */
	char *from;
	uint32_t index;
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

/* One of the files, to be written beside its place as <name>.part; whether it could be opened. */
static int open_part(lm_package_job *job, const job_file *file, char *part, size_t part_bytes, sink *to)
{
	char target[LM_PATH_BYTES];
	if (target_path(target, sizeof target, job->folder, file->path) != 0) {
		snprintf(job->error, sizeof job->error, "%s is too long a path", file->path);
		return 0;
	}
	snprintf(part, part_bytes, "%s.part", target);
	make_parents(job->folder, file->path);
	*to = (sink){ .job = job, .file = fopen(part, "wb"), .left = file->size };
	if (to->file == NULL) {
		snprintf(job->error, sizeof job->error, "can't write %s", part);
		return 0;
	}
	mbedtls_sha256_init(&to->sha);
	return 1;
}

/* It closed and checked; whether it's as it should be. unpacked is whether all of it came, and why is said when not. */
static int close_part(lm_package_job *job, const job_file *file, const char *part, sink *to, int unpacked, const char *why)
{
	unsigned char hash[SHA256_BYTES];
	char hex[HEX_BYTES];
	unpacked = unpacked && to->left == 0 && mbedtls_sha256_finish(&to->sha, hash) == 0;
	mbedtls_sha256_free(&to->sha);
	const int full = ferror(to->file);
	const int closed = fclose(to->file) == 0;
	if (job->error[0])
		return 0;
	if (full || !closed) {
		snprintf(job->error, sizeof job->error, "can't write %s: is the disk full?", part);
		return 0;
	}
	if (!unpacked) {
		snprintf(job->error, sizeof job->error, "%s didn't unpack: %s", file->path, why);
		return 0;
	}
	to_hex(hash, hex);
	if (strcasecmp(hex, file->sha256) != 0) {
		snprintf(job->error, sizeof job->error, "%s isn't the file it should be: its checksum differs", file->path);
		return 0;
	}
	return 1;
}

static void not_there(lm_package_job *job, const job_file *file)
{
	snprintf(job->error, sizeof job->error, "the package hasn't %s at the size it should be", file->from);
}

static int unpack(lm_package_job *job, mz_zip_archive *zip, const job_file *file)
{
	const int index = mz_zip_reader_locate_file(zip, file->from, NULL, MZ_ZIP_FLAG_CASE_SENSITIVE);
	mz_zip_archive_file_stat info;
	if (index < 0 || !mz_zip_reader_file_stat(zip, (mz_uint)index, &info) || info.m_is_directory ||
		info.m_uncomp_size != file->size) {
		not_there(job, file);
		return 0;
	}
	char part[LM_PATH_BYTES + 8];
	sink to;
	if (!open_part(job, file, part, sizeof part, &to))
		return 0;
	const int unpacked = mbedtls_sha256_starts(&to.sha, 0) == 0 &&
		mz_zip_reader_extract_to_callback(zip, (mz_uint)index, write_file, &to, 0);
	return close_part(job, file, part, &to, unpacked, mz_zip_get_error_string(mz_zip_get_last_error(zip)));
}

/* The files out of a zip, as .part; written counts those tried. Whether all are right. */
static int unpack_zip(lm_package_job *job, FILE *file, uint64_t bytes, size_t *written)
{
	mz_zip_archive zip;
	memset(&zip, 0, sizeof zip);
	zip.m_pRead = read_zip;
	zip.m_pIO_opaque = file;
	int good = mz_zip_reader_init(&zip, (mz_uint64)bytes, 0) != 0;
	if (!good)
		snprintf(job->error, sizeof job->error, "not a zip or 7z: %s",
			mz_zip_get_error_string(mz_zip_get_last_error(&zip)));
	while (good && *written < job->count)
		good = unpack(job, &zip, &job->files[(*written)++]);
	mz_zip_reader_end(&zip);
	return good;
}

/* A 7z's bytes, for the LZMA SDK, which reads them through this. */
typedef struct source_7z {
	ISeekInStream stream;
	lm_package_job *job;
	FILE *file;
	/* Whether what's read counts as done, as the files' blocks do. */
	int counts;
} source_7z;

static SRes read_7z(ISeekInStreamPtr stream, void *buffer, size_t *bytes)
{
	const source_7z *source = Z7_CONTAINER_FROM_VTBL(stream, source_7z, stream);
	/* A block takes seconds to unpack: this is where that can be stopped. */
	if (!advance(source->job, 0))
		return SZ_ERROR_PROGRESS;
	*bytes = fread(buffer, 1, *bytes, source->file);
	advance(source->job, source->counts ? *bytes : 0);
	return ferror(source->file) ? SZ_ERROR_READ : SZ_OK;
}

static SRes seek_7z(ISeekInStreamPtr stream, Int64 *position, ESzSeek origin)
{
	const source_7z *source = Z7_CONTAINER_FROM_VTBL(stream, source_7z, stream);
	const int from = origin == SZ_SEEK_SET ? SEEK_SET : origin == SZ_SEEK_CUR ? SEEK_CUR : SEEK_END;
	if (fseek(source->file, (long)*position, from) != 0)
		return SZ_ERROR_READ;
	const long at = ftell(source->file);
	*position = at;
	return at < 0 ? SZ_ERROR_READ : SZ_OK;
}

static void *alloc_7z(ISzAllocPtr allocator, size_t bytes)
{
	(void)allocator;
	return bytes == 0 || bytes > MAX_7Z_BLOCK ? NULL : malloc(bytes);
}

static void free_7z(ISzAllocPtr allocator, void *memory)
{
	(void)allocator;
	free(memory);
}

static const char *why_7z(SRes result)
{
	switch (result) {
	case SZ_ERROR_MEM:
		return "not enough memory";
	case SZ_ERROR_UNSUPPORTED:
		return "it's packed in a way Lumen can't unpack, or has a password";
	case SZ_ERROR_READ:
		return "it can't be read";
	default:
		return "it's damaged";
	}
}

/* Whether a name in a 7z, UTF-16, is name, UTF-8. */
static int same_name(const UInt16 *wide, const char *name)
{
	const unsigned char *at = (const unsigned char *)name;
	for (; *wide; wide++) {
		uint32_t c = *wide;
		if (c >= 0xd800 && c < 0xdc00 && wide[1] >= 0xdc00 && wide[1] < 0xe000)
			c = 0x10000 + ((c - 0xd800) << 10) + (*++wide - 0xdc00u);
		unsigned char utf8[4];
		size_t length = 1;
		if (c < 0x80) {
			utf8[0] = (unsigned char)c;
		} else {
			length = c < 0x800 ? 2 : c < 0x10000 ? 3 : 4;
			for (size_t i = length - 1; i > 0; i--, c >>= 6)
				utf8[i] = (unsigned char)(0x80 | (c & 0x3f));
			utf8[0] = (unsigned char)((0xf00 >> length & 0xff) | c);
		}
		/* A shorter name's end differs from any of these, so nothing past it is read. */
		for (size_t i = 0; i < length; i++)
			if (*at++ != utf8[i])
				return 0;
	}
	return *at == '\0';
}

/* Each file wanted found in the 7z, at its size and in a block that isn't too big; whether all are. */
static int find_7z(lm_package_job *job, const CSzArEx *archive)
{
	for (size_t i = 0; i < job->count; i++)
		job->files[i].index = UINT32_MAX;
	UInt16 *name = NULL;
	size_t room = 0;
	for (UInt32 i = 0; i < archive->NumFiles; i++) {
		if (SzArEx_IsDir(archive, i))
			continue;
		const size_t length = SzArEx_GetFileNameUtf16(archive, i, NULL);
		if (length > room) {
			UInt16 *more = realloc(name, length * sizeof *name);
			if (more == NULL) {
				snprintf(job->error, sizeof job->error, "not enough memory");
				free(name);
				return 0;
			}
			name = more;
			room = length;
		}
		SzArEx_GetFileNameUtf16(archive, i, name);
		for (size_t j = 0; j < job->count; j++)
			if (job->files[j].index == UINT32_MAX && same_name(name, job->files[j].from))
				job->files[j].index = i;
	}
	free(name);
	for (size_t i = 0; i < job->count; i++) {
		const job_file *file = &job->files[i];
		if (file->index == UINT32_MAX || SzArEx_GetFileSize(archive, file->index) != file->size) {
			not_there(job, file);
			return 0;
		}
		const UInt32 block = archive->FileToFolder[file->index];
		if (block != (UInt32)-1 && SzAr_GetFolderUnpackSize(&archive->db, block) > MAX_7Z_BLOCK) {
			snprintf(job->error, sizeof job->error, "it's too big a 7z: it takes more than %d MB of memory to unpack",
				MAX_7Z_BLOCK / (1024 * 1024));
			return 0;
		}
	}
	return 1;
}

static int by_index(const void *a, const void *b)
{
	const uint32_t left = ((const job_file *)a)->index, right = ((const job_file *)b)->index;
	return (left > right) - (left < right);
}

/* As unpack_zip, for a 7z. */
static int unpack_7z(lm_package_job *job, FILE *file, uint64_t bytes_7z, size_t *written)
{
	const ISzAlloc allocator = { alloc_7z, free_7z };
	source_7z source = { .stream = { read_7z, seek_7z }, .job = job, .file = file };
	CLookToRead2 look;
	LookToRead2_CreateVTable(&look, False);
	look.realStream = &source.stream;
	look.bufSize = READ_BYTES;
	look.buf = malloc(READ_BYTES);
	LookToRead2_INIT(&look)
	CSzArEx archive;
	SzArEx_Init(&archive);
	SRes result = look.buf ? SzArEx_Open(&archive, &look.vt, &allocator, &allocator) : SZ_ERROR_MEM;
	if (result != SZ_OK && job->error[0] == '\0')
		snprintf(job->error, sizeof job->error, "the 7z didn't open: %s", why_7z(result));
	int good = result == SZ_OK && find_7z(job, &archive);
	/* In the archive's order, so each block is unpacked once: the last one stays in memory. */
	if (good)
		qsort(job->files, job->count, sizeof *job->files, by_index);
	/* Nothing is written while a block is unpacked, so how much of the 7z was read counts too. */
	pthread_mutex_lock(&job->lock);
	job->total += bytes_7z;
	pthread_mutex_unlock(&job->lock);
	source.counts = 1;
	UInt32 block = UINT32_MAX;
	Byte *unpacked = NULL;
	size_t unpacked_bytes = 0;
	while (good && *written < job->count) {
		const job_file *wanted = &job->files[(*written)++];
		char part[LM_PATH_BYTES + 8];
		sink to;
		if (!open_part(job, wanted, part, sizeof part, &to)) {
			good = 0;
			break;
		}
		size_t offset = 0, bytes = 0;
		result = SzArEx_Extract(&archive, &look.vt, wanted->index, &block, &unpacked, &unpacked_bytes, &offset, &bytes,
			&allocator, &allocator);
		int came = result == SZ_OK && mbedtls_sha256_starts(&to.sha, 0) == 0;
		for (size_t at = 0; came && at < bytes;) {
			const size_t piece = bytes - at < READ_BYTES ? bytes - at : READ_BYTES;
			came = write_file(&to, at, unpacked + offset + at, piece) == piece;
			at += piece;
		}
		good = close_part(job, wanted, part, &to, came, why_7z(result));
	}
	free(unpacked);
	SzArEx_Free(&archive, &allocator);
	free(look.buf);
	return good;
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
	unsigned char start[k7zSignatureSize];
	const int is_7z = fread(start, 1, sizeof start, file) == sizeof start && memcmp(start, k7zSignature, sizeof start) == 0;
	rewind(file);
	mkdir(job->folder, 0777);
	size_t written = 0;
	int good = is_7z ? unpack_7z(job, file, (uint64_t)info.st_size, &written) :
		unpack_zip(job, file, (uint64_t)info.st_size, &written);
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
	/* The LZMA SDK's table, made before any thread that reads it. */
	static int table_made = 0;
	if (!table_made) {
		CrcGenerateTable();
		table_made = 1;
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
