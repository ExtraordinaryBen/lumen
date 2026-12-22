#define _POSIX_C_SOURCE 200809L

/* lgs_plat.h for POSIX systems: Linux, and the console through xsdk's sockets and files.
 * lgs_plat_log and lgs_plat_notify are the program's. */

#include "lgs_plat.h"
#include "lgs_port.h"

#include <arpa/inet.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

/* ---- time and logging ---- */

uint32_t lgs_plat_now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint32_t)((uint64_t)ts.tv_sec * 1000u + (uint64_t)ts.tv_nsec / 1000000u);
}

void lgs_plat_sleep_ms(unsigned ms)
{
    struct timespec ts;
    ts.tv_sec = (time_t)(ms / 1000u);
    ts.tv_nsec = (long)(ms % 1000u) * 1000000L;
    nanosleep(&ts, NULL);
}

/* ---- sockets ---- */

#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif
#ifdef __XSDK__
/* xsdk has no links, so stat is lstat. */
#define lstat stat
#endif
#if defined(__XSDK__) || defined(LUMEN_OGXBOX)
/* The consoles' drives: Lumen's library has the same separator, which the names it knows games by are matched with. */
#define LGS_SEP "\\"
#else
#define LGS_SEP "/"
#endif

static void set_nonblock(int fd)
{
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags >= 0) {
        fcntl(fd, F_SETFL, flags | O_NONBLOCK);
    }
}

static void make_addr(struct sockaddr_in *addr, uint32_t ip, uint16_t port)
{
    memset(addr, 0, sizeof(*addr));
    addr->sin_family = AF_INET;
    addr->sin_port = htons(port);
    addr->sin_addr.s_addr = htonl(ip);
}

static int would_block(void)
{
    return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR;
}

lgs_sock lgs_udp_open(uint16_t port)
{
    struct sockaddr_in addr;
    int one = 1;
    int fd = socket(AF_INET, SOCK_DGRAM, 0);

    if (fd < 0) {
        return LGS_SOCK_NONE;
    }
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
    setsockopt(fd, SOL_SOCKET, SO_BROADCAST, &one, sizeof(one));
    make_addr(&addr, 0u, port);
    if (bind(fd, (struct sockaddr *)&addr, sizeof(addr)) != 0) {
        close(fd);
        return LGS_SOCK_NONE;
    }
    set_nonblock(fd);
    return fd;
}

int lgs_udp_send(lgs_sock s, uint32_t ip, uint16_t port, const void *buf, size_t len)
{
    struct sockaddr_in addr;

    make_addr(&addr, ip, port);
    return sendto((int)s, buf, len, 0, (struct sockaddr *)&addr, sizeof(addr)) == (ssize_t)len ?
           0 : -1;
}

int lgs_udp_recv(lgs_sock s, void *buf, size_t cap, uint32_t *ip, uint16_t *port)
{
    struct sockaddr_in from;
    socklen_t from_len = sizeof(from);
    ssize_t n = recvfrom((int)s, buf, cap, 0, (struct sockaddr *)&from, &from_len);

    if (n < 0) {
        return would_block() ? 0 : -1;
    }
    *ip = ntohl(from.sin_addr.s_addr);
    *port = ntohs(from.sin_port);
    return (int)n;
}

lgs_sock lgs_tcp_listen(uint32_t ip, uint16_t port)
{
    struct sockaddr_in addr;
    int one = 1;
    int fd = socket(AF_INET, SOCK_STREAM, 0);

    if (fd < 0) {
        return LGS_SOCK_NONE;
    }
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
    make_addr(&addr, ip, port);
    if (bind(fd, (struct sockaddr *)&addr, sizeof(addr)) != 0 || listen(fd, 16) != 0) {
        close(fd);
        return LGS_SOCK_NONE;
    }
    set_nonblock(fd);
    return fd;
}

lgs_sock lgs_tcp_accept_from(lgs_sock listener, uint32_t *peer, uint32_t *local)
{
    struct sockaddr_in addr;
    socklen_t addr_len = sizeof(addr);
    int fd;

    memset(&addr, 0, sizeof(addr));
    fd = accept((int)listener, (struct sockaddr *)&addr, &addr_len);
    if (fd < 0) {
        return LGS_SOCK_NONE;
    }
    set_nonblock(fd);
    *peer = ntohl(addr.sin_addr.s_addr);
    memset(&addr, 0, sizeof(addr));
    addr_len = sizeof(addr);
    *local = getsockname(fd, (struct sockaddr *)&addr, &addr_len) == 0 ? ntohl(addr.sin_addr.s_addr) : 0u;
    return fd;
}

lgs_sock lgs_tcp_accept(lgs_sock listener)
{
    uint32_t peer, local;

    return lgs_tcp_accept_from(listener, &peer, &local);
}

lgs_sock lgs_tcp_connect(uint32_t ip, uint16_t port)
{
    struct sockaddr_in addr;
    int fd = socket(AF_INET, SOCK_STREAM, 0);

    if (fd < 0) {
        return LGS_SOCK_NONE;
    }
    set_nonblock(fd);
    make_addr(&addr, ip, port);
    if (connect(fd, (struct sockaddr *)&addr, sizeof(addr)) != 0 && errno != EINPROGRESS) {
        close(fd);
        return LGS_SOCK_NONE;
    }
    return fd;
}

int lgs_tcp_connect_result(lgs_sock s)
{
    int error = 0;
    socklen_t len = sizeof(error);

    return getsockopt((int)s, SOL_SOCKET, SO_ERROR, &error, &len) == 0 && error == 0 ? 0 : -1;
}

long lgs_tcp_recv(lgs_sock s, void *buf, size_t cap)
{
    ssize_t n = recv((int)s, buf, cap, 0);

    if (n == 0) {
        return -1;
    }
    if (n < 0) {
        return would_block() ? 0 : -1;
    }
    return (long)n;
}

long lgs_tcp_send(lgs_sock s, const void *buf, size_t len)
{
    ssize_t n = send((int)s, buf, len, MSG_NOSIGNAL);

    if (n < 0) {
        return would_block() ? 0 : -1;
    }
    return (long)n;
}

void lgs_sock_close(lgs_sock s)
{
    if (s != LGS_SOCK_NONE) {
        close((int)s);
    }
}

int lgs_poll(lgs_pollent *ents, size_t count, unsigned timeout_ms)
{
    struct pollfd fds[64];
    size_t i;
    int rc;

    if (count > sizeof(fds) / sizeof(fds[0])) {
        return -1;
    }
    for (i = 0; i < count; i++) {
        fds[i].fd = (int)ents[i].sock;
        fds[i].events = (short)((ents[i].want_read ? POLLIN : 0) |
                                (ents[i].want_write ? POLLOUT : 0));
        fds[i].revents = 0;
        ents[i].readable = 0;
        ents[i].writable = 0;
    }
    rc = poll(fds, (nfds_t)count, (int)timeout_ms);
    if (rc <= 0) {
        return rc < 0 && errno == EINTR ? 0 : rc;
    }
    for (i = 0; i < count; i++) {
        short ev = fds[i].revents;
        ents[i].writable = (ev & POLLOUT) != 0;
        ents[i].readable = (ev & (POLLIN | POLLERR | POLLHUP | POLLNVAL)) != 0;
        /* a failed connect reports POLLERR without POLLOUT: surface it as writable */
        if (ents[i].want_write && (ev & (POLLERR | POLLHUP)) != 0) {
            ents[i].writable = 1;
        }
    }
    return rc;
}

/* ---- files ---- */

int lgs_path_join(char *out, size_t cap, const char *dir, const char *rel)
{
    size_t i;
    size_t dir_len = strlen(dir);
    int n = lgs_snprintf(out, cap, "%s%s%s", dir,
                         dir_len > 0u && (dir[dir_len - 1u] == '/' || dir[dir_len - 1u] == '\\') ? "" : LGS_SEP,
                         rel);
    if (n < 0 || (size_t)n >= cap) {
        return -1;
    }
    for (i = dir_len; out[i] != '\0'; i++) {
        if (out[i] == '/') {
            out[i] = LGS_SEP[0];
        }
    }
    return 0;
}

lgs_fh lgs_file_open(const char *path, int mode)
{
    int fd = open(path, mode == LGS_OPEN_WRITE ? O_WRONLY | O_CREAT : O_RDONLY, 0644);
    return fd < 0 ? LGS_FH_NONE : (lgs_fh)fd;
}

int lgs_file_read_at(lgs_fh f, void *buf, size_t len, uint64_t offset)
{
    uint8_t *p = (uint8_t *)buf;

    while (len > 0u) {
        ssize_t n = pread((int)f, p, len, (off_t)offset);
        if (n <= 0) {
            if (n < 0 && errno == EINTR) {
                continue;
            }
            return -1;
        }
        p += n;
        len -= (size_t)n;
        offset += (uint64_t)n;
    }
    return 0;
}

int lgs_file_write_at(lgs_fh f, const void *buf, size_t len, uint64_t offset)
{
    const uint8_t *p = (const uint8_t *)buf;

    while (len > 0u) {
        ssize_t n = pwrite((int)f, p, len, (off_t)offset);
        if (n <= 0) {
            if (n < 0 && errno == EINTR) {
                continue;
            }
            return -1;
        }
        p += n;
        len -= (size_t)n;
        offset += (uint64_t)n;
    }
    return 0;
}

int lgs_file_set_size(lgs_fh f, uint64_t size)
{
    return ftruncate((int)f, (off_t)size) == 0 ? 0 : -1;
}

void lgs_file_close(lgs_fh f)
{
    if (f != LGS_FH_NONE) {
        close((int)f);
    }
}

int lgs_path_info(const char *path, uint64_t *size, int64_t *mtime)
{
    struct stat st;

    if (lstat(path, &st) != 0) {
        return LGS_KIND_NONE;
    }
    if (mtime != NULL) {
        *mtime = (int64_t)st.st_mtime;
    }
    if (S_ISDIR(st.st_mode)) {
        return LGS_KIND_DIR;
    }
    if (S_ISREG(st.st_mode)) {
        if (size != NULL) {
            *size = (uint64_t)st.st_size;
        }
        return LGS_KIND_FILE;
    }
    return LGS_KIND_OTHER;
}

int lgs_path_kind(const char *path, uint64_t *size)
{
    return lgs_path_info(path, size, NULL);
}

int lgs_mkdir(const char *path)
{
    return mkdir(path, 0755) == 0 || errno == EEXIST ? 0 : -1;
}

int lgs_rmdir(const char *path)
{
    return rmdir(path) == 0 ? 0 : -1;
}

int lgs_unlink(const char *path)
{
    return unlink(path) == 0 ? 0 : -1;
}

int lgs_rename(const char *from, const char *to)
{
    struct stat st;

    if (lstat(to, &st) == 0) {
        return -1;
    }
    return rename(from, to) == 0 ? 0 : -1;
}

struct lgs_dir {
    DIR *dir;
};

lgs_dir *lgs_dir_open(const char *path)
{
    lgs_dir *d;
    DIR *dir = opendir(path);

    if (dir == NULL) {
        return NULL;
    }
    d = (lgs_dir *)malloc(sizeof(*d));
    if (d == NULL) {
        closedir(dir);
        return NULL;
    }
    d->dir = dir;
    return d;
}

int lgs_dir_next(lgs_dir *d, char *name, size_t cap)
{
    for (;;) {
        struct dirent *e;
        size_t n;

        errno = 0;
        e = readdir(d->dir);
        if (e == NULL) {
            return errno == 0 ? 0 : -1;
        }
        if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0) {
            continue;
        }
        n = strlen(e->d_name);
        if (n >= cap) {
            return LGS_DIR_LONG_NAME;
        }
        memcpy(name, e->d_name, n + 1u);
        return 1;
    }
}

void lgs_dir_close(lgs_dir *d)
{
    if (d != NULL) {
        closedir(d->dir);
        free(d);
    }
}
