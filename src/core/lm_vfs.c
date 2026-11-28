/* SQLite's file layer for Lumen, on POSIX files (open, pread, pwrite, ftruncate, fsync), which both xsdk and a PC
 * have. SQLite is built with SQLITE_OS_OTHER, so this is its only one, on the PC as on the console, and the tests
 * run the code the console runs. Lumen is the one process using its database, so there's no locking; the journal
 * stays the default rollback journal, as WAL needs shared memory. */
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

#include "sqlite3.h"

typedef struct lm_file {
	sqlite3_file base;
	int fd;
	/* For SQLITE_OPEN_DELETEONCLOSE, the name to remove; malloc'd. */
	char *delete_name;
} lm_file;

static int file_close(sqlite3_file *file)
{
	lm_file *f = (lm_file *)file;
	close(f->fd);
	if (f->delete_name) {
		unlink(f->delete_name);
		free(f->delete_name);
	}
	return SQLITE_OK;
}

static int file_read(sqlite3_file *file, void *out, int bytes, sqlite3_int64 offset)
{
	lm_file *f = (lm_file *)file;
	char *p = out;
	int got = 0;
	while (got < bytes) {
		const ssize_t n = pread(f->fd, p + got, (size_t)(bytes - got), (off_t)(offset + got));
		if (n < 0) {
			if (errno == EINTR)
				continue;
			return SQLITE_IOERR_READ;
		}
		if (n == 0)
			break;
		got += (int)n;
	}
	if (got < bytes) {
		/* SQLite wants the rest zeroed when the file is shorter. */
		memset(p + got, 0, (size_t)(bytes - got));
		return SQLITE_IOERR_SHORT_READ;
	}
	return SQLITE_OK;
}

static int file_write(sqlite3_file *file, const void *data, int bytes, sqlite3_int64 offset)
{
	lm_file *f = (lm_file *)file;
	const char *p = data;
	int put = 0;
	while (put < bytes) {
		const ssize_t n = pwrite(f->fd, p + put, (size_t)(bytes - put), (off_t)(offset + put));
		if (n < 0 && errno == EINTR)
			continue;
		if (n <= 0)
			return errno == ENOSPC ? SQLITE_FULL : SQLITE_IOERR_WRITE;
		put += (int)n;
	}
	return SQLITE_OK;
}

static int file_truncate(sqlite3_file *file, sqlite3_int64 size)
{
	return ftruncate(((lm_file *)file)->fd, (off_t)size) == 0 ? SQLITE_OK : SQLITE_IOERR_TRUNCATE;
}

static int file_sync(sqlite3_file *file, int flags)
{
	(void)flags;
	return fsync(((lm_file *)file)->fd) == 0 ? SQLITE_OK : SQLITE_IOERR_FSYNC;
}

static int file_size(sqlite3_file *file, sqlite3_int64 *size)
{
	struct stat info;
	if (fstat(((lm_file *)file)->fd, &info) != 0)
		return SQLITE_IOERR_FSTAT;
	*size = info.st_size;
	return SQLITE_OK;
}

static int file_lock(sqlite3_file *file, int level)
{
	(void)file, (void)level;
	return SQLITE_OK;
}

static int file_check_reserved(sqlite3_file *file, int *reserved)
{
	(void)file;
	*reserved = 0;
	return SQLITE_OK;
}

static int file_control(sqlite3_file *file, int op, void *arg)
{
	(void)file, (void)op, (void)arg;
	return SQLITE_NOTFOUND;
}

static int file_sector_size(sqlite3_file *file)
{
	(void)file;
	return 512;
}

static int file_characteristics(sqlite3_file *file)
{
	(void)file;
	return 0;
}

static const sqlite3_io_methods file_methods = {
	1,
	file_close,
	file_read,
	file_write,
	file_truncate,
	file_sync,
	file_size,
	file_lock,
	file_lock,
	file_check_reserved,
	file_control,
	file_sector_size,
	file_characteristics,
	NULL,
	NULL,
	NULL,
	NULL,
	NULL,
	NULL,
};

static int vfs_open(sqlite3_vfs *vfs, sqlite3_filename name, sqlite3_file *file, int flags, int *out_flags)
{
	(void)vfs;
	lm_file *f = (lm_file *)file;
	memset(f, 0, sizeof *f);
	/* Temporary files have no name; SQLITE_TEMP_STORE=3 keeps them in memory, so none should come here. */
	if (name == NULL)
		return SQLITE_CANTOPEN;
	int open_flags = flags & SQLITE_OPEN_READWRITE ? O_RDWR : O_RDONLY;
	if (flags & SQLITE_OPEN_CREATE)
		open_flags |= O_CREAT;
	if (flags & SQLITE_OPEN_EXCLUSIVE)
		open_flags |= O_EXCL;
	f->fd = open(name, open_flags, 0644);
	if (f->fd < 0)
		return SQLITE_CANTOPEN;
	if (flags & SQLITE_OPEN_DELETEONCLOSE) {
		f->delete_name = malloc(strlen(name) + 1);
		if (f->delete_name)
			strcpy(f->delete_name, name);
	}
	if (out_flags)
		*out_flags = flags;
	f->base.pMethods = &file_methods;
	return SQLITE_OK;
}

static int vfs_delete(sqlite3_vfs *vfs, const char *name, int sync_dir)
{
	(void)vfs, (void)sync_dir;
	if (unlink(name) == 0)
		return SQLITE_OK;
	return errno == ENOENT ? SQLITE_IOERR_DELETE_NOENT : SQLITE_IOERR_DELETE;
}

static int vfs_access(sqlite3_vfs *vfs, const char *name, int flags, int *result)
{
	(void)vfs;
	struct stat info;
	const int exists = stat(name, &info) == 0;
	/* Everything Lumen can see it can read, and the journal and database sit in its own folder. */
	*result = flags == SQLITE_ACCESS_EXISTS ? exists && (S_ISDIR(info.st_mode) || info.st_size > 0) : exists;
	return SQLITE_OK;
}

static int vfs_full_pathname(sqlite3_vfs *vfs, const char *name, int out_bytes, char *out)
{
	(void)vfs;
	const size_t length = strlen(name);
	if (length + 1 > (size_t)out_bytes)
		return SQLITE_CANTOPEN;
	memcpy(out, name, length + 1);
	return SQLITE_OK;
}

static int vfs_randomness(sqlite3_vfs *vfs, int bytes, char *out)
{
	(void)vfs;
	/* Only for temporary names and the like; the time is enough. */
	struct timeval now;
	gettimeofday(&now, NULL);
	uint64_t state = (uint64_t)now.tv_sec * 1000003u ^ (uint64_t)now.tv_usec;
	for (int i = 0; i < bytes; i++) {
		state ^= state << 13, state ^= state >> 7, state ^= state << 17;
		out[i] = (char)state;
	}
	return bytes;
}

static int vfs_sleep(sqlite3_vfs *vfs, int microseconds)
{
	(void)vfs;
	const struct timespec wait = { microseconds / 1000000, (long)(microseconds % 1000000) * 1000 };
	nanosleep(&wait, NULL);
	return microseconds;
}

static int vfs_current_time_int64(sqlite3_vfs *vfs, sqlite3_int64 *now)
{
	(void)vfs;
	struct timeval tv;
	gettimeofday(&tv, NULL);
	/* Milliseconds since noon in Greenwich on November 24, 4714 BC, as SQLite counts. */
	*now = (sqlite3_int64)210866760000000 + (sqlite3_int64)tv.tv_sec * 1000 + tv.tv_usec / 1000;
	return SQLITE_OK;
}

static int vfs_current_time(sqlite3_vfs *vfs, double *now)
{
	sqlite3_int64 ms;
	vfs_current_time_int64(vfs, &ms);
	*now = (double)ms / 86400000.0;
	return SQLITE_OK;
}

static int vfs_last_error(sqlite3_vfs *vfs, int bytes, char *out)
{
	(void)vfs;
	if (bytes > 0)
		out[0] = '\0';
	return errno;
}

static sqlite3_vfs lumen_vfs = {
	2,
	sizeof(lm_file),
	512,
	NULL,
	"lumen",
	NULL,
	vfs_open,
	vfs_delete,
	vfs_access,
	vfs_full_pathname,
	NULL,
	NULL,
	NULL,
	NULL,
	vfs_randomness,
	vfs_sleep,
	vfs_current_time,
	vfs_last_error,
	vfs_current_time_int64,
	NULL,
	NULL,
	NULL,
};

int sqlite3_os_init(void)
{
	return sqlite3_vfs_register(&lumen_vfs, 1);
}

int sqlite3_os_end(void)
{
	return SQLITE_OK;
}
