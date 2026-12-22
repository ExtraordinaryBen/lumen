/* stat, fstat and mkdir, over the file APIs (port/nxdk/posix.c). nxdk's own stat.h only declares mode_t. */
#ifndef LUMEN_NXDK_SYS_STAT_H
#define LUMEN_NXDK_SYS_STAT_H

#include <sys/types.h>
#include <time.h>

#ifdef __cplusplus
extern "C" {
#endif

#define S_IFMT 0170000
#define S_IFDIR 0040000
#define S_IFREG 0100000
#define S_ISDIR(m) (((m) & S_IFMT) == S_IFDIR)
#define S_ISREG(m) (((m) & S_IFMT) == S_IFREG)

struct stat {
	uint32_t st_mode;
	int64_t st_size;
	time_t st_mtime;
	time_t st_atime;
	time_t st_ctime;
};

int stat(const char *path, struct stat *st);
int lstat(const char *path, struct stat *st);
int fstat(int fd, struct stat *st);
int mkdir(const char *path, mode_t mode);

#ifdef __cplusplus
}
#endif

#endif
