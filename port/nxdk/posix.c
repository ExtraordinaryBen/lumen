/* The POSIX Lumen's core calls and nxdk doesn't have, over its file and thread APIs: threads' entry point, directories,
 * stat, mkdir, statvfs, and file descriptors (open, read, pread, pwrite ...). port/nxdk/include/ has the headers.
 *
 * Descriptors from open() are numbered from LM_FD_BASE up, so a socket's small number (lwIP's) can't be mistaken for one
 * when close() is shared between them. */
#include <errno.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <threads.h>

#include <windows.h>
#include <xboxkrnl/xboxkrnl.h>

#include <dirent.h>
#include <fcntl.h>
#include <pthread.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/time.h>
#include <lwip/sockets.h>
#include <lwip/netdb.h>
#include <unistd.h>
#include <stdio.h>
#include <pdclib/_PDCLIB_glue.h>

/* ---- threads ---- */

int lm_nxdk_thread_main(void *start)
{
	lm_nxdk_thread_start s = *(lm_nxdk_thread_start *)start;
	free(start);
	s.function(s.argument);
	return 0;
}

/* ---- errors ---- */

static int to_errno(DWORD error)
{
	switch (error) {
	case ERROR_FILE_NOT_FOUND:
	case ERROR_PATH_NOT_FOUND:
	case ERROR_INVALID_DRIVE:
		return ENOENT;
	case ERROR_ACCESS_DENIED:
	case ERROR_SHARING_VIOLATION:
		return EACCES;
	case ERROR_ALREADY_EXISTS:
	case ERROR_FILE_EXISTS:
		return EEXIST;
	case ERROR_DISK_FULL:
	case ERROR_HANDLE_DISK_FULL:
		return ENOSPC;
	case ERROR_INVALID_NAME:
	case ERROR_BAD_PATHNAME:
		return EINVAL;
	default:
		return EIO;
	}
}

static int fail(void)
{
	errno = to_errno(GetLastError());
	return -1;
}

/* ---- paths ---- */

/* The path as nxdk's file system wants it: '\\' between names, and only one: Lumen's code joins "E:\\" and a name with a
 * separator of its own (E:\\\\Games), which the 360's drives accept and nxdk's don't. */
static const char *clean(const char *path, char *out, size_t bytes)
{
	size_t n = 0;
	for (const char *p = path; *p && n + 1 < bytes; p++) {
		const char c = *p == '/' ? '\\' : *p;
		if (c == '\\' && n && out[n - 1] == '\\')
			continue;
		out[n++] = c;
	}
	out[n] = 0;
	return out;
}

/* ---- stdio's paths ---- */

/* What pdclib's fopen, freopen, rename and remove call to reach the drives, here instead of its own so that their paths are
 * cleaned as open's and stat's are: "covers/4D530004.jpg" was found by stat and then refused by fopen. */
_PDCLIB_fd_t _PDCLIB_open(const char *const original, unsigned int mode)
{
	char cleaned[MAX_PATH];
	DWORD access, disposition;
	switch (mode & (_PDCLIB_FREAD | _PDCLIB_FWRITE | _PDCLIB_FAPPEND | _PDCLIB_FRW)) {
	case _PDCLIB_FREAD: access = GENERIC_READ; disposition = OPEN_EXISTING; break;
	case _PDCLIB_FWRITE: access = GENERIC_WRITE; disposition = CREATE_ALWAYS; break;
	case _PDCLIB_FAPPEND:
	case _PDCLIB_FWRITE | _PDCLIB_FAPPEND: access = GENERIC_WRITE; disposition = OPEN_ALWAYS; break;
	case _PDCLIB_FREAD | _PDCLIB_FRW: access = GENERIC_READ | GENERIC_WRITE; disposition = OPEN_EXISTING; break;
	case _PDCLIB_FWRITE | _PDCLIB_FRW: access = GENERIC_READ | GENERIC_WRITE; disposition = CREATE_ALWAYS; break;
	case _PDCLIB_FAPPEND | _PDCLIB_FRW:
	case _PDCLIB_FWRITE | _PDCLIB_FAPPEND | _PDCLIB_FRW:
		access = GENERIC_READ | GENERIC_WRITE; disposition = OPEN_ALWAYS; break;
	default: errno = EINVAL; return _PDCLIB_NOHANDLE;
	}
	HANDLE h = CreateFileA(clean(original, cleaned, sizeof cleaned), access, FILE_SHARE_READ | FILE_SHARE_DELETE, NULL,
		disposition, FILE_ATTRIBUTE_NORMAL, NULL);
	if (h == INVALID_HANDLE_VALUE) {
		fail();
		return _PDCLIB_NOHANDLE;
	}
	if (mode & _PDCLIB_FAPPEND) {
		const LARGE_INTEGER zero = { .QuadPart = 0 };
		if (!SetFilePointerEx(h, zero, NULL, FILE_END)) {
			fail();
			CloseHandle(h);
			return _PDCLIB_NOHANDLE;
		}
	}
	return h;
}

int _PDCLIB_rename(const char *from, const char *to)
{
	char cleaned_from[MAX_PATH], cleaned_to[MAX_PATH];
	return MoveFileA(clean(from, cleaned_from, sizeof cleaned_from), clean(to, cleaned_to, sizeof cleaned_to)) ? 0 : fail();
}

int remove(const char *path) { return unlink(path); }

/* ---- directories ---- */

struct lm_nxdk_dir {
	HANDLE find;
	WIN32_FIND_DATAA data;
	int first;
	struct dirent entry;
};

DIR *opendir(const char *original)
{
	char pattern[MAX_PATH], cleaned[MAX_PATH];
	const char *path = clean(original, cleaned, sizeof cleaned);
	size_t n = strlen(path);
	if (n + 3 > sizeof pattern) {
		errno = ENAMETOOLONG;
		return NULL;
	}
	memcpy(pattern, path, n);
	if (n && path[n - 1] != '\\' && path[n - 1] != '/')
		pattern[n++] = '\\';
	pattern[n++] = '*';
	pattern[n] = 0;
	DIR *dir = (DIR *)calloc(1, sizeof *dir);
	if (!dir)
		return NULL;
	dir->find = FindFirstFileA(pattern, &dir->data);
	if (dir->find == INVALID_HANDLE_VALUE) {
		/* An empty FATX folder has no "." or ".."; FindFirstFile then finds nothing, which isn't an error. */
		const DWORD error = GetLastError();
		if (error != ERROR_FILE_NOT_FOUND && error != ERROR_NO_MORE_FILES) {
			errno = to_errno(error);
			free(dir);
			return NULL;
		}
		dir->first = 0;
		return dir;
	}
	dir->first = 1;
	return dir;
}

struct dirent *readdir(DIR *dir)
{
	if (dir->find == INVALID_HANDLE_VALUE)
		return NULL;
	if (dir->first)
		dir->first = 0;
	else if (!FindNextFileA(dir->find, &dir->data))
		return NULL;
	strncpy(dir->entry.d_name, dir->data.cFileName, sizeof dir->entry.d_name - 1);
	dir->entry.d_name[sizeof dir->entry.d_name - 1] = 0;
	dir->entry.d_type = (dir->data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ? DT_DIR : DT_REG;
	return &dir->entry;
}

int closedir(DIR *dir)
{
	if (dir->find != INVALID_HANDLE_VALUE)
		FindClose(dir->find);
	free(dir);
	return 0;
}

/* ---- stat, mkdir, unlink, rmdir, statvfs ---- */

static time_t filetime_to_time(FILETIME ft)
{
	const uint64_t t = ((uint64_t)ft.dwHighDateTime << 32) | ft.dwLowDateTime;
	/* 100 ns ticks since 1601, to seconds since 1970. */
	return t < 116444736000000000ull ? 0 : (time_t)((t - 116444736000000000ull) / 10000000ull);
}

static void fill_stat(struct stat *st, DWORD attributes, DWORD size_high, DWORD size_low, FILETIME written, FILETIME accessed,
	FILETIME created)
{
	memset(st, 0, sizeof *st);
	st->st_mode = (attributes & FILE_ATTRIBUTE_DIRECTORY) ? (S_IFDIR | 0755) : (S_IFREG | 0644);
	st->st_size = (int64_t)(((uint64_t)size_high << 32) | size_low);
	st->st_mtime = filetime_to_time(written);
	st->st_atime = filetime_to_time(accessed);
	st->st_ctime = filetime_to_time(created);
}

int stat(const char *original, struct stat *st)
{
	char trimmed[MAX_PATH], cleaned[MAX_PATH];
	const char *path = clean(original, cleaned, sizeof cleaned);
	size_t n = strlen(path);
	if (n >= sizeof trimmed) {
		errno = ENAMETOOLONG;
		return -1;
	}
	memcpy(trimmed, path, n + 1);
	/* "E:\Games\" is the folder; "E:\" and "E:" are a drive's root, which has no entry of its own to ask about. */
	const int is_root = (n == 3 && trimmed[1] == ':' && (trimmed[2] == '\\' || trimmed[2] == '/')) || (n == 2 && trimmed[1] == ':');
	if (!is_root)
		while (n > 1 && (trimmed[n - 1] == '\\' || trimmed[n - 1] == '/'))
			trimmed[--n] = 0;
	if (is_root) {
		ULARGE_INTEGER avail, total, free_bytes;
		char root[4] = { trimmed[0], ':', '\\', 0 };
		if (!GetDiskFreeSpaceExA(root, &avail, &total, &free_bytes)) {
			errno = ENOENT;
			return -1;
		}
		FILETIME zero = { 0, 0 };
		fill_stat(st, FILE_ATTRIBUTE_DIRECTORY, 0, 0, zero, zero, zero);
		return 0;
	}
	WIN32_FILE_ATTRIBUTE_DATA data;
	if (!GetFileAttributesExA(trimmed, GetFileExInfoStandard, &data))
		return fail();
	fill_stat(st, data.dwFileAttributes, data.nFileSizeHigh, data.nFileSizeLow, data.ftLastWriteTime, data.ftLastAccessTime,
		data.ftCreationTime);
	return 0;
}

int lstat(const char *path, struct stat *st) { return stat(path, st); }

int mkdir(const char *path, mode_t mode)
{
	char cleaned[MAX_PATH];
	(void)mode;
	return CreateDirectoryA(clean(path, cleaned, sizeof cleaned), NULL) ? 0 : fail();
}

int unlink(const char *path)
{
	char cleaned[MAX_PATH];
	return DeleteFileA(clean(path, cleaned, sizeof cleaned)) ? 0 : fail();
}

int rmdir(const char *path)
{
	char cleaned[MAX_PATH];
	return RemoveDirectoryA(clean(path, cleaned, sizeof cleaned)) ? 0 : fail();
}

int statvfs(const char *path, struct statvfs *st)
{
	char cleaned[MAX_PATH];
	ULARGE_INTEGER avail, total, free_bytes;
	if (!GetDiskFreeSpaceExA(clean(path, cleaned, sizeof cleaned), &avail, &total, &free_bytes))
		return fail();
	/* FATX's usual cluster. */
	const unsigned long block = 16384;
	st->f_bsize = st->f_frsize = block;
	st->f_blocks = total.QuadPart / block;
	st->f_bfree = free_bytes.QuadPart / block;
	st->f_bavail = avail.QuadPart / block;
	return 0;
}

long sysconf(int name)
{
	switch (name) {
	case _SC_PAGESIZE: return 4096;
	case _SC_NPROCESSORS_ONLN: return 1;
	case _SC_PHYS_PAGES: return 64 * 1024 * 1024 / 4096;
	case _SC_AVPHYS_PAGES: return 16 * 1024 * 1024 / 4096;
	default: errno = EINVAL; return -1;
	}
}

int usleep(unsigned usec)
{
	Sleep(usec / 1000 + (usec % 1000 ? 1 : 0));
	return 0;
}

/* ---- file descriptors ---- */

enum { LM_FD_BASE = 128, LM_MAX_FILES = 64 };

static struct {
	HANDLE handle;
	int append;
} files[LM_MAX_FILES];
static mtx_t files_lock;
static once_flag files_once = ONCE_FLAG_INIT;

static void files_init(void) { mtx_init(&files_lock, mtx_plain); }

static HANDLE handle_of(int fd)
{
	const int i = fd - LM_FD_BASE;
	return i >= 0 && i < LM_MAX_FILES ? files[i].handle : NULL;
}

int open(const char *original, int flags, ...)
{
	char cleaned[MAX_PATH];
	const char *path = clean(original, cleaned, sizeof cleaned);
	call_once(&files_once, files_init);
	DWORD access = (flags & O_ACCMODE) == O_RDONLY ? GENERIC_READ : (flags & O_ACCMODE) == O_WRONLY ? GENERIC_WRITE : GENERIC_READ | GENERIC_WRITE;
	DWORD disposition = OPEN_EXISTING;
	if ((flags & O_CREAT) && (flags & O_EXCL)) disposition = CREATE_NEW;
	else if ((flags & O_CREAT) && (flags & O_TRUNC)) disposition = CREATE_ALWAYS;
	else if (flags & O_CREAT) disposition = OPEN_ALWAYS;
	else if (flags & O_TRUNC) disposition = TRUNCATE_EXISTING;
	HANDLE h = CreateFileA(path, access, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, disposition, FILE_ATTRIBUTE_NORMAL, NULL);
	if (h == INVALID_HANDLE_VALUE)
		return fail();
	mtx_lock(&files_lock);
	for (int i = 0; i < LM_MAX_FILES; i++) {
		if (!files[i].handle) {
			files[i].handle = h;
			files[i].append = (flags & O_APPEND) != 0;
			mtx_unlock(&files_lock);
			return LM_FD_BASE + i;
		}
	}
	mtx_unlock(&files_lock);
	CloseHandle(h);
	errno = EMFILE;
	return -1;
}

int close(int fd)
{
	call_once(&files_once, files_init);
	if (fd < LM_FD_BASE)
		return lwip_close(fd);
	const int i = fd - LM_FD_BASE;
	if (i < 0 || i >= LM_MAX_FILES || !files[i].handle) {
		errno = EBADF;
		return -1;
	}
	mtx_lock(&files_lock);
	HANDLE h = files[i].handle;
	files[i].handle = NULL;
	mtx_unlock(&files_lock);
	return CloseHandle(h) ? 0 : fail();
}

ssize_t read(int fd, void *buffer, size_t bytes)
{
	if (fd < LM_FD_BASE)
		return lwip_read(fd, buffer, bytes);
	HANDLE h = handle_of(fd);
	DWORD got = 0;
	if (!h) { errno = EBADF; return -1; }
	if (!ReadFile(h, buffer, (DWORD)bytes, &got, NULL))
		return fail();
	return (ssize_t)got;
}

ssize_t write(int fd, const void *buffer, size_t bytes)
{
	if (fd < LM_FD_BASE)
		return lwip_write(fd, buffer, bytes);
	HANDLE h = handle_of(fd);
	DWORD put = 0;
	if (!h) { errno = EBADF; return -1; }
	if (files[fd - LM_FD_BASE].append) {
		LARGE_INTEGER zero = { 0 };
		SetFilePointerEx(h, zero, NULL, FILE_END);
	}
	if (!WriteFile(h, buffer, (DWORD)bytes, &put, NULL))
		return fail();
	return (ssize_t)put;
}

off_t lseek(int fd, off_t offset, int whence)
{
	HANDLE h = handle_of(fd);
	LARGE_INTEGER to, now;
	if (!h) { errno = EBADF; return -1; }
	to.QuadPart = offset;
	if (!SetFilePointerEx(h, to, &now, whence == SEEK_SET ? FILE_BEGIN : whence == SEEK_CUR ? FILE_CURRENT : FILE_END))
		return fail();
	return (off_t)now.QuadPart;
}

/* A read or write at an offset leaves the file position where it was, as pread and pwrite do. */
ssize_t pread(int fd, void *buffer, size_t bytes, off_t offset)
{
	call_once(&files_once, files_init);
	mtx_lock(&files_lock);
	const off_t here = lseek(fd, 0, SEEK_CUR);
	ssize_t r = lseek(fd, offset, SEEK_SET) < 0 ? -1 : read(fd, buffer, bytes);
	if (here >= 0)
		lseek(fd, here, SEEK_SET);
	mtx_unlock(&files_lock);
	return r;
}

ssize_t pwrite(int fd, const void *buffer, size_t bytes, off_t offset)
{
	call_once(&files_once, files_init);
	mtx_lock(&files_lock);
	const off_t here = lseek(fd, 0, SEEK_CUR);
	const int append = files[fd - LM_FD_BASE].append;
	files[fd - LM_FD_BASE].append = 0;
	ssize_t r = lseek(fd, offset, SEEK_SET) < 0 ? -1 : write(fd, buffer, bytes);
	files[fd - LM_FD_BASE].append = append;
	if (here >= 0)
		lseek(fd, here, SEEK_SET);
	mtx_unlock(&files_lock);
	return r;
}

int ftruncate(int fd, off_t size)
{
	HANDLE h = handle_of(fd);
	if (!h) { errno = EBADF; return -1; }
	const off_t here = lseek(fd, 0, SEEK_CUR);
	int r = lseek(fd, size, SEEK_SET) < 0 || !SetEndOfFile(h) ? fail() : 0;
	if (here >= 0)
		lseek(fd, here, SEEK_SET);
	return r;
}

int fsync(int fd)
{
	HANDLE h = handle_of(fd);
	IO_STATUS_BLOCK status;
	if (!h) { errno = EBADF; return -1; }
	return NT_SUCCESS(NtFlushBuffersFile(h, &status)) ? 0 : (errno = EIO, -1);
}

int fstat(int fd, struct stat *st)
{
	HANDLE h = handle_of(fd);
	BY_HANDLE_FILE_INFORMATION info;
	if (!h) { errno = EBADF; return -1; }
	if (!GetFileInformationByHandle(h, &info))
		return fail();
	fill_stat(st, info.dwFileAttributes, info.nFileSizeHigh, info.nFileSizeLow, info.ftLastWriteTime, info.ftLastAccessTime,
		info.ftCreationTime);
	return 0;
}

/* ---- strings.h ---- */

static int fold(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }

int strcasecmp(const char *a, const char *b)
{
	for (; *a && fold((unsigned char)*a) == fold((unsigned char)*b); a++, b++)
		;
	return fold((unsigned char)*a) - fold((unsigned char)*b);
}

int strncasecmp(const char *a, const char *b, size_t n)
{
	for (; n && *a && fold((unsigned char)*a) == fold((unsigned char)*b); a++, b++, n--)
		;
	return n ? fold((unsigned char)*a) - fold((unsigned char)*b) : 0;
}

/* ---- sys/time.h ---- */

int gettimeofday(struct timeval *tv, void *tz)
{
	(void)tz;
	FILETIME ft;
	GetSystemTimeAsFileTime(&ft);
	const time_t seconds = filetime_to_time(ft);
	const uint64_t ticks = ((uint64_t)ft.dwHighDateTime << 32) | ft.dwLowDateTime;
	tv->tv_sec = (long)seconds;
	tv->tv_usec = (long)((ticks / 10) % 1000000);
	return 0;
}

/* ---- clocks, sleeping, 64-bit seeking ---- */

int clock_gettime(int clock, struct timespec *ts)
{
	if (clock == CLOCK_MONOTONIC) {
		/* The kernel's interrupt time: 100 ns units since boot. */
		const uint64_t t = (uint64_t)KeQueryInterruptTime();
		ts->tv_sec = (time_t)(t / 10000000u);
		ts->tv_nsec = (long)(t % 10000000u) * 100;
		return 0;
	}
	struct timeval tv;
	gettimeofday(&tv, NULL);
	ts->tv_sec = tv.tv_sec;
	ts->tv_nsec = tv.tv_usec * 1000;
	return 0;
}

int nanosleep(const struct timespec *request, struct timespec *remaining)
{
	(void)remaining;
	Sleep((DWORD)(request->tv_sec * 1000 + (request->tv_nsec + 999999) / 1000000));
	return 0;
}

int _fseeki64(FILE *file, long long offset, int whence) { return fseek(file, (long)offset, whence); }
long long _ftelli64(FILE *file) { return ftell(file); }

/* ---- time.h ---- */

/* nxdk's gmtime and localtime give nonsense for today's dates (the clock read 00:88), so these work the date out
 * themselves, from days since 1970 (Howard Hinnant's civil_from_days). */
struct tm *gmtime_r(const time_t *time, struct tm *result)
{
	int64_t t = (int64_t)*time;
	int64_t days = t / 86400;
	int64_t rest = t % 86400;
	if (rest < 0) {
		rest += 86400;
		days--;
	}
	result->tm_hour = (int)(rest / 3600);
	result->tm_min = (int)(rest % 3600 / 60);
	result->tm_sec = (int)(rest % 60);
	result->tm_wday = (int)((days + 4) % 7 + (((days + 4) % 7) < 0 ? 7 : 0)); /* 1970-01-01 was a Thursday */
	const int64_t z = days + 719468;
	const int64_t era = (z >= 0 ? z : z - 146096) / 146097;
	const int64_t doe = z - era * 146097;
	const int64_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
	const int64_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
	const int64_t mp = (5 * doy + 2) / 153;
	const int day = (int)(doy - (153 * mp + 2) / 5 + 1);
	const int month = (int)(mp < 10 ? mp + 3 : mp - 9);
	const int64_t year = yoe + era * 400 + (month <= 2);
	result->tm_year = (int)(year - 1900);
	result->tm_mon = month - 1;
	result->tm_mday = day;
	static const int before_month[] = { 0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334 };
	const int leap = (year % 4 == 0 && (year % 100 != 0 || year % 400 == 0)) && month > 2;
	result->tm_yday = before_month[month - 1] + day - 1 + leap;
	result->tm_isdst = 0;
	return result;
}

/* The console's time zone, as the difference between its local clock and UTC. */
static int64_t utc_offset_seconds(void)
{
	SYSTEMTIME local, utc;
	FILETIME local_ft, utc_ft;
	GetLocalTime(&local);
	GetSystemTime(&utc);
	SystemTimeToFileTime(&local, &local_ft);
	SystemTimeToFileTime(&utc, &utc_ft);
	const int64_t l = (int64_t)(((uint64_t)local_ft.dwHighDateTime << 32) | local_ft.dwLowDateTime);
	const int64_t u = (int64_t)(((uint64_t)utc_ft.dwHighDateTime << 32) | utc_ft.dwLowDateTime);
	/* To the minute, as the two are read a moment apart. */
	const int64_t minute = 600000000;
	return (l - u + (l < u ? -minute / 2 : minute / 2)) / minute * 60;
}

struct tm *localtime_r(const time_t *time, struct tm *result)
{
	const time_t shifted = (time_t)((int64_t)*time + utc_offset_seconds());
	return gmtime_r(&shifted, result);
}

/* By the offset from UTC now, as localtime_r is, so the two agree. */
time_t lm_mktime(struct tm *local)
{
	const int64_t months = (int64_t)local->tm_year * 12 + local->tm_mon + 1900 * 12;
	int64_t year = months / 12;
	int month = (int)(months % 12); /* 0 is January */
	if (month < 0) {
		month += 12;
		year--;
	}
	/* The days to the month's first (Howard Hinnant's days_from_civil), then the rest as it adds up. */
	const int64_t y = month < 2 ? year - 1 : year;
	const int64_t era = (y >= 0 ? y : y - 399) / 400;
	const int64_t yoe = y - era * 400;
	const int64_t doy = (153 * (month < 2 ? month + 10 : month - 2) + 2) / 5;
	const int64_t days = era * 146097 + yoe * 365 + yoe / 4 - yoe / 100 + doy - 719468 + local->tm_mday - 1;
	const time_t time = (time_t)(days * 86400 + (int64_t)local->tm_hour * 3600 + (int64_t)local->tm_min * 60 +
		local->tm_sec - utc_offset_seconds());
	localtime_r(&time, local);
	return time;
}

/* ---- fcntl and ioctl: sockets only ---- */

int fcntl(int fd, int command, ...)
{
	va_list args;
	va_start(args, command);
	const int value = va_arg(args, int);
	va_end(args);
	/* Nothing is inherited by a process here (there are no others), so close-on-exec is always as asked; lwIP refuses it. */
	if (command == F_GETFD)
		return 0;
	if (command == F_SETFD)
		return 0;
	return lwip_fcntl(fd, command, value);
}

int ioctl(int fd, long request, ...)
{
	va_list args;
	va_start(args, request);
	void *argument = va_arg(args, void *);
	va_end(args);
	return lwip_ioctl(fd, request, argument);
}

/* ---- string.h, netdb.h ---- */

char *strtok_r(char *text, const char *delimiters, char **save)
{
	char *start = text ? text : *save;
	if (!start)
		return NULL;
	start += strspn(start, delimiters);
	if (!*start) {
		*save = NULL;
		return NULL;
	}
	char *end = start + strcspn(start, delimiters);
	if (*end) {
		*end = 0;
		*save = end + 1;
	} else {
		*save = NULL;
	}
	return start;
}

/* lwIP's getaddrinfo gives codes (EAI_*) but no text for them. */
const char *gai_strerror(int code)
{
	switch (code) {
	case 0: return "no error";
	case EAI_NONAME: return "name not found";
	case EAI_SERVICE: return "service not found";
	case EAI_FAIL: return "name lookup failed";
	case EAI_MEMORY: return "out of memory";
	case EAI_FAMILY: return "address family not supported";
	default: return "name lookup failed";
	}
}

/* The console has no name of its own to give. */
int gethostname(char *name, size_t length)
{
	snprintf(name, length, "xbox");
	return 0;
}
