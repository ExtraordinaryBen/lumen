/* open's flags, as Linux numbers them; open itself is in unistd.h's company (port/nxdk/posix.c). */
#ifndef LUMEN_NXDK_FCNTL_H
#define LUMEN_NXDK_FCNTL_H

#include <sys/types.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
	O_RDONLY = 0, O_WRONLY = 1, O_RDWR = 2, O_ACCMODE = 3,
	O_CREAT = 0x40, O_EXCL = 0x80, O_TRUNC = 0x200, O_APPEND = 0x400, O_NONBLOCK = 0x800, O_CLOEXEC = 0x80000,
};
/* fcntl's commands, for sockets (once the network is ported). */
enum { F_GETFL = 3, F_SETFL = 4, F_GETFD = 1, F_SETFD = 2, FD_CLOEXEC = 1 };

int open(const char *path, int flags, ...);

#ifdef __cplusplus
}
#endif

#endif
