#ifndef LGS_PLAT_H
#define LGS_PLAT_H

#include <stddef.h>
#include <stdint.h>

/* Everything the node needs from the operating system. lgs_plat_posix.c implements it on
 * POSIX sockets and files, a PC's and xsdk's on the console; the log and notifications are
 * the program's (src/core/lm_gameshare.c in Lumen, tests/gameshare/lgsd.c). Addresses and ports are in host byte
 * order. Sockets are non-blocking. */

typedef intptr_t lgs_sock;
typedef intptr_t lgs_fh;
typedef struct lgs_dir lgs_dir;

#define LGS_SOCK_NONE ((lgs_sock)-1)
#define LGS_FH_NONE ((lgs_fh)-1)

/* longest path the node builds: share folder + a 240-byte game path, with room to spare */
#define LGS_PATH_CAP 512

/* ---- time and logging ---- */

uint32_t lgs_plat_now_ms(void);
void lgs_plat_sleep_ms(unsigned ms);
/* One line of text without a trailing newline. */
void lgs_plat_log(const char *line);
/* Optional user-facing event, e.g. a notification on screen. May do nothing. */
void lgs_plat_notify(const char *text);

/* ---- sockets ---- */

lgs_sock lgs_udp_open(uint16_t port);
int lgs_udp_send(lgs_sock s, uint32_t ip, uint16_t port, const void *buf, size_t len);
/* >0 = datagram length, 0 = nothing pending, -1 = error. */
int lgs_udp_recv(lgs_sock s, void *buf, size_t cap, uint32_t *ip, uint16_t *port);

lgs_sock lgs_tcp_listen(uint32_t ip, uint16_t port);
/* LGS_SOCK_NONE when no connection is pending. */
lgs_sock lgs_tcp_accept(lgs_sock listener);
/* The same, with the connecting end's IPv4 address in *peer and the address it reached in *local, host order. */
lgs_sock lgs_tcp_accept_from(lgs_sock listener, uint32_t *peer, uint32_t *local);
/* Starts a non-blocking connect; completion is reported by lgs_poll as writable. */
lgs_sock lgs_tcp_connect(uint32_t ip, uint16_t port);
/* After the connecting socket polls writable: 0 = connected, -1 = failed. */
int lgs_tcp_connect_result(lgs_sock s);
/* >0 = bytes, 0 = would block, -1 = closed or error. */
long lgs_tcp_recv(lgs_sock s, void *buf, size_t cap);
/* >0 = bytes sent, 0 = would block, -1 = error. */
long lgs_tcp_send(lgs_sock s, const void *buf, size_t len);
void lgs_sock_close(lgs_sock s);

typedef struct {
    lgs_sock sock;
    uint8_t want_read;
    uint8_t want_write;
    uint8_t readable;
    uint8_t writable;
} lgs_pollent;

/* Waits until one entry is ready or the timeout passes. Errors and hang-ups are reported
 * as readable (the next read fails). Returns the number of ready entries, 0 or -1. */
int lgs_poll(lgs_pollent *ents, size_t count, unsigned timeout_ms);

/* ---- files ---- */

enum { LGS_OPEN_READ = 0, LGS_OPEN_WRITE = 1 };
enum { LGS_KIND_NONE = 0, LGS_KIND_FILE = 1, LGS_KIND_DIR = 2, LGS_KIND_OTHER = 3 };

/* Joins a directory and a '/'-separated relative path into a native path. -1 if too long. */
int lgs_path_join(char *out, size_t cap, const char *dir, const char *rel);

/* LGS_OPEN_WRITE creates the file if needed and never truncates it. */
lgs_fh lgs_file_open(const char *path, int mode);
/* Exact-length positioned I/O: 0 = all bytes transferred, -1 = error. */
int lgs_file_read_at(lgs_fh f, void *buf, size_t len, uint64_t offset);
int lgs_file_write_at(lgs_fh f, const void *buf, size_t len, uint64_t offset);
int lgs_file_set_size(lgs_fh f, uint64_t size);
void lgs_file_close(lgs_fh f);

/* Kind of the entry itself (symbolic links are LGS_KIND_OTHER); size for files. */
int lgs_path_kind(const char *path, uint64_t *size);
/* lgs_path_kind with the time the entry last changed (seconds), when mtime isn't NULL. */
int lgs_path_info(const char *path, uint64_t *size, int64_t *mtime);
/* 0 on success or when the directory already exists. */
int lgs_mkdir(const char *path);
int lgs_rmdir(const char *path);
int lgs_unlink(const char *path);
/* Fails if the destination exists. */
int lgs_rename(const char *from, const char *to);

lgs_dir *lgs_dir_open(const char *path);
/* Next entry name, skipping "." and "..": 1 = got one, 0 = end, -1 = error,
 * LGS_DIR_LONG_NAME = this entry's name does not fit `cap` (iteration can continue). */
#define LGS_DIR_LONG_NAME (-2)
int lgs_dir_next(lgs_dir *d, char *name, size_t cap);
void lgs_dir_close(lgs_dir *d);

#endif
