/* opendir, readdir and closedir, over FindFirstFile (port/nxdk/posix.c). */
#ifndef LUMEN_NXDK_DIRENT_H
#define LUMEN_NXDK_DIRENT_H

#ifdef __cplusplus
extern "C" {
#endif

enum { DT_UNKNOWN = 0, DT_DIR = 4, DT_REG = 8 };

struct dirent {
	unsigned char d_type;
	char d_name[260];
};

typedef struct lm_nxdk_dir DIR;

DIR *opendir(const char *path);
struct dirent *readdir(DIR *dir);
int closedir(DIR *dir);

#ifdef __cplusplus
}
#endif

#endif
