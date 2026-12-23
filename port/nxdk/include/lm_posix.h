#ifndef LUMEN_NXDK_POSIX_H
#define LUMEN_NXDK_POSIX_H

/* What unistd.h would declare. nxdk's own unistd.h is empty and is found first (its include paths come before any -I), so
 * this header is forced into every nxdk target with -include (CMakeLists.txt); include/unistd.h is the same thing for
 * anyone who does find it. */
#include <stdio.h>

#include <fcntl.h>
#include <sys/types.h>

#ifdef __cplusplus
extern "C" {
#endif

enum { _SC_PAGESIZE = 30, _SC_NPROCESSORS_ONLN = 84, _SC_PHYS_PAGES = 85, _SC_AVPHYS_PAGES = 86 };

int close(int fd);
ssize_t read(int fd, void *buffer, size_t bytes);
ssize_t write(int fd, const void *buffer, size_t bytes);
ssize_t pread(int fd, void *buffer, size_t bytes, off_t offset);
ssize_t pwrite(int fd, const void *buffer, size_t bytes, off_t offset);
off_t lseek(int fd, off_t offset, int whence);
int ftruncate(int fd, off_t size);
int fsync(int fd);
int unlink(const char *path);
int rmdir(const char *path);
long sysconf(int name);
int usleep(unsigned usec);
int gethostname(char *name, size_t length);
int ioctl(int fd, long request, ...);

/* time.h's POSIX clocks, and nanosleep. */
#include <time.h>
enum { CLOCK_REALTIME = 0, CLOCK_MONOTONIC = 1 };
int clock_gettime(int clock, struct timespec *ts);
int nanosleep(const struct timespec *request, struct timespec *remaining);

/* stb_vorbis's MSVC file seeking; files here are far under 2 GB. */
int _fseeki64(FILE *file, long long offset, int whence);
long long _ftelli64(FILE *file);

/* The re-entrant time conversions. */
struct tm *localtime_r(const time_t *time, struct tm *result);
struct tm *gmtime_r(const time_t *time, struct tm *result);
/* mktime: local time as a time_t, its fields brought into range. */
time_t lm_mktime(struct tm *local);

/* string.h's and netdb.h's, which nxdk and lwIP lack. */
char *strtok_r(char *text, const char *delimiters, char **save);
const char *gai_strerror(int code);

/* strings.h's, which nxdk lacks. */
int strcasecmp(const char *a, const char *b);
int strncasecmp(const char *a, const char *b, size_t n);

/* The compiler says it's MSVC, so stb reaches for these. */
static inline int fopen_s(FILE **file, const char *path, const char *mode)
{
	*file = fopen(path, mode);
	return *file ? 0 : 1;
}
static inline int _wfopen_s(FILE **file, const unsigned short *path, const unsigned short *mode)
{
	(void)path; (void)mode;
	*file = NULL;
	return 1;
}

#ifdef __cplusplus
}
#endif

#endif
