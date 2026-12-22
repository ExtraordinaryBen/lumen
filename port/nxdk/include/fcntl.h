/* open's flags, as Linux numbers them; open itself is in unistd.h's company (port/nxdk/posix.c). */
#ifndef LUMEN_NXDK_FCNTL_H
#define LUMEN_NXDK_FCNTL_H

#include <sys/types.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Macros, not an enum: lwIP's sockets.h defines its own (O_RDONLY is 2 there, O_RDWR here) unless these are macros already.
 * lm_posix.h forces this header in first. */
#define O_RDONLY 0
#define O_WRONLY 1
#define O_RDWR 2
#define O_ACCMODE 3
#define O_CREAT 0x40
#define O_EXCL 0x80
#define O_TRUNC 0x200
#define O_APPEND 0x400
#define O_CLOEXEC 0x80000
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
