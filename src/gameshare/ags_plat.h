#ifndef AGS_PLAT_H
#define AGS_PLAT_H

#include <stddef.h>
#include <stdint.h>

/* Everything the node needs from the operating system. ags_plat_posix.c implements it on
 * POSIX sockets and files, a PC's and xsdk's on the console; the log and notifications are
 * the program's (src/core/lm_gameshare.c in Lumen, tests/gameshare/agsd.c). Addresses and ports are in host byte
 * order. Sockets are non-blocking. */

typedef intptr_t ags_sock;
typedef intptr_t ags_fh;
typedef struct ags_dir ags_dir;

#define AGS_SOCK_NONE ((ags_sock)-1)
#define AGS_FH_NONE ((ags_fh)-1)

/* longest path the node builds: share folder + a 240-byte game path, with room to spare */
#define AGS_PATH_CAP 512

/* ---- time and logging ---- */

uint32_t ags_plat_now_ms(void);
void ags_plat_sleep_ms(unsigned ms);
/* One line of text without a trailing newline. */
void ags_plat_log(const char *line);
/* Optional user-facing event, e.g. a notification on screen. May do nothing. */
void ags_plat_notify(const char *text);

/* ---- sockets ---- */

ags_sock ags_udp_open(uint16_t port);
int ags_udp_send(ags_sock s, uint32_t ip, uint16_t port, const void *buf, size_t len);
/* >0 = datagram length, 0 = nothing pending, -1 = error. */
int ags_udp_recv(ags_sock s, void *buf, size_t cap, uint32_t *ip, uint16_t *port);

ags_sock ags_tcp_listen(uint32_t ip, uint16_t port);
/* AGS_SOCK_NONE when no connection is pending. */
ags_sock ags_tcp_accept(ags_sock listener);
/* The same, with the connecting end's IPv4 address in *peer and the address it reached in *local, host order. */
ags_sock ags_tcp_accept_from(ags_sock listener, uint32_t *peer, uint32_t *local);
/* Starts a non-blocking connect; completion is reported by ags_poll as writable. */
ags_sock ags_tcp_connect(uint32_t ip, uint16_t port);
/* After the connecting socket polls writable: 0 = connected, -1 = failed. */
int ags_tcp_connect_result(ags_sock s);
/* >0 = bytes, 0 = would block, -1 = closed or error. */
long ags_tcp_recv(ags_sock s, void *buf, size_t cap);
/* >0 = bytes sent, 0 = would block, -1 = error. */
long ags_tcp_send(ags_sock s, const void *buf, size_t len);
void ags_sock_close(ags_sock s);

typedef struct {
    ags_sock sock;
    uint8_t want_read;
    uint8_t want_write;
    uint8_t readable;
    uint8_t writable;
} ags_pollent;

/* Waits until one entry is ready or the timeout passes. Errors and hang-ups are reported
 * as readable (the next read fails). Returns the number of ready entries, 0 or -1. */
int ags_poll(ags_pollent *ents, size_t count, unsigned timeout_ms);

/* ---- files ---- */

enum { AGS_OPEN_READ = 0, AGS_OPEN_WRITE = 1 };
enum { AGS_KIND_NONE = 0, AGS_KIND_FILE = 1, AGS_KIND_DIR = 2, AGS_KIND_OTHER = 3 };

/* Joins a directory and a '/'-separated relative path into a native path. -1 if too long. */
int ags_path_join(char *out, size_t cap, const char *dir, const char *rel);

/* AGS_OPEN_WRITE creates the file if needed and never truncates it. */
ags_fh ags_file_open(const char *path, int mode);
/* Exact-length positioned I/O: 0 = all bytes transferred, -1 = error. */
int ags_file_read_at(ags_fh f, void *buf, size_t len, uint64_t offset);
int ags_file_write_at(ags_fh f, const void *buf, size_t len, uint64_t offset);
int ags_file_set_size(ags_fh f, uint64_t size);
void ags_file_close(ags_fh f);

/* Kind of the entry itself (symbolic links are AGS_KIND_OTHER); size for files. */
int ags_path_kind(const char *path, uint64_t *size);
/* ags_path_kind with the time the entry last changed (seconds), when mtime isn't NULL. */
int ags_path_info(const char *path, uint64_t *size, int64_t *mtime);
/* 0 on success or when the directory already exists. */
int ags_mkdir(const char *path);
int ags_rmdir(const char *path);
int ags_unlink(const char *path);
/* Fails if the destination exists. */
int ags_rename(const char *from, const char *to);

ags_dir *ags_dir_open(const char *path);
/* Next entry name, skipping "." and "..": 1 = got one, 0 = end, -1 = error,
 * AGS_DIR_LONG_NAME = this entry's name does not fit `cap` (iteration can continue). */
#define AGS_DIR_LONG_NAME (-2)
int ags_dir_next(ags_dir *d, char *name, size_t cap);
void ags_dir_close(ags_dir *d);

#endif
