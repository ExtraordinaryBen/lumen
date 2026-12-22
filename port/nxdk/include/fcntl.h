/* open's flags, as Linux numbers them; open itself is in unistd.h's company (port/nxdk/posix.c). */
#ifndef LUMEN_NXDK_FCNTL_H
#define LUMEN_NXDK_FCNTL_H

#include <sys/types.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
	O_RDONLY = 0, O_WRONLY = 1, O_RDWR = 2, O_ACCMODE = 3,
	O_CREAT = 0x40, O_EXCL = 0x80, O_TRUNC = 0x200, O_APPEND = 0x400, O_CLOEXEC = 0x80000,
};
/* fcntl is for sockets, which are lwIP's, so these are its numbers (a socket's O_NONBLOCK is 1; no file is opened with it). */
#ifndef O_NONBLOCK
#define O_NONBLOCK 1
#endif
#ifndef F_GETFL
#define F_GETFL 3
#define F_SETFL 4
#endif
enum { F_GETFD = 1, F_SETFD = 2, FD_CLOEXEC = 1 };

int open(const char *path, int flags, ...);
int fcntl(int fd, int command, ...);

#ifdef __cplusplus
}
#endif

#endif
