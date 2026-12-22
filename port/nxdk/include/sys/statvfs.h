#ifndef LUMEN_NXDK_SYS_STATVFS_H
#define LUMEN_NXDK_SYS_STATVFS_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

struct statvfs {
	unsigned long f_bsize;
	unsigned long f_frsize;
	uint64_t f_blocks;
	uint64_t f_bfree;
	uint64_t f_bavail;
};

int statvfs(const char *path, struct statvfs *st);

#ifdef __cplusplus
}
#endif

#endif
