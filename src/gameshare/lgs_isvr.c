#include "lgs_isvr.h"

#include <string.h>

#include "lgs_node.h"
#include "lgs_port.h"

#define ISVR_REQUEST 20u
#define ISVR_SECTOR 2048u
#define ISVR_MAX_ISOS 1024u
#define ISVR_NAME_CAP 256u
#define ISVR_DEPTH 3
/* A read is answered through a buffer this big, filled from the ISO as the socket takes it. */
#define ISVR_CHUNK (64u * 1024u)
#define ISVR_IDLE_MS 120000u

enum { CMD_PING = 0, CMD_SIZE = 1, CMD_TYPE1 = 2, CMD_READ = 3, CMD_NAME = 4, CMD_MOUNT = 5 };

typedef struct {
    char path[LGS_PATH_CAP];
    char name[ISVR_NAME_CAP];
    uint64_t size;
} isvr_iso;

typedef struct {
    lgs_sock sock;
    uint8_t in[ISVR_REQUEST];
    size_t in_len;
    /* A mount's name, its length from the request, as it comes. */
    char mount[ISVR_NAME_CAP];
    size_t mount_len;
    size_t mount_got;
    int mounting;
    /* The ISO this connection has mounted. */
    lgs_fh iso;
    uint64_t iso_size;
    /* The reply going out: small ones whole in out; a read's bytes come from the ISO, a chunk at a time. */
    uint8_t *out;
    size_t out_len;
    size_t out_off;
    uint64_t read_offset;
    uint64_t read_left;
    uint32_t last_ms;
} isvr_conn;

struct lgs_isvr {
    char folders[LGS_ISVR_MAX_FOLDERS][LGS_PATH_CAP];
    size_t folder_count;
    lgs_sock listener;
    isvr_iso *isos;
    size_t iso_count;
    isvr_conn *conns[LGS_ISVR_MAX_CONNS];
};

static void put_u32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)v;
}

static uint32_t get_u32(const uint8_t *p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

static int is_iso(const char *name)
{
    size_t n = strlen(name);
    if (n < 5u) {
        return 0;
    }
    name += n - 4u;
    return name[0] == '.' && (name[1] | 0x20) == 'i' && (name[2] | 0x20) == 's' && (name[3] | 0x20) == 'o';
}

/* The ISOs under dir, depth folders deep, appended to the list. */
static void scan_dir(lgs_isvr *s, const char *dir, int depth)
{
    lgs_dir *d = lgs_dir_open(dir);
    char name[ISVR_NAME_CAP];
    int rc;

    if (d == NULL) {
        return;
    }
    while ((rc = lgs_dir_next(d, name, sizeof(name))) != 0) {
        char path[LGS_PATH_CAP];
        uint64_t size = 0;
        int kind;

        if (rc < 0 || name[0] == '.' || lgs_path_join(path, sizeof(path), dir, name) != 0) {
            if (rc == -1) {
                break;
            }
            continue;
        }
        kind = lgs_path_kind(path, &size);
        if (kind == LGS_KIND_DIR && depth < ISVR_DEPTH) {
            scan_dir(s, path, depth + 1);
        } else if (kind == LGS_KIND_FILE && is_iso(name) && s->iso_count < ISVR_MAX_ISOS) {
            isvr_iso *iso = &s->isos[s->iso_count++];
            memcpy(iso->path, path, sizeof(iso->path));
            lgs_snprintf(iso->name, sizeof(iso->name), "%s", name);
            iso->size = size;
        }
    }
    lgs_dir_close(d);
}

/* The ISO list made again, for games added to or taken from the folders; at each connection, as netiso-srv does. */
static void rescan(lgs_isvr *s)
{
    size_t i;

    s->iso_count = 0;
    for (i = 0; i < s->folder_count; i++) {
        scan_dir(s, s->folders[i], 0);
    }
}

lgs_isvr *lgs_isvr_open(const char (*folders)[LGS_PATH_CAP], size_t count, uint32_t ip, uint16_t port)
{
    size_t i;
    lgs_isvr *s = (lgs_isvr *)lgs_calloc(1, sizeof(*s));

    if (s == NULL) {
        return NULL;
    }
    s->isos = (isvr_iso *)lgs_calloc(ISVR_MAX_ISOS, sizeof(isvr_iso));
    s->listener = lgs_tcp_listen(ip, port);
    if (s->isos == NULL || s->listener == LGS_SOCK_NONE) {
        lgs_isvr_close(s);
        return NULL;
    }
    for (i = 0; i < count && i < LGS_ISVR_MAX_FOLDERS; i++) {
        lgs_snprintf(s->folders[i], sizeof(s->folders[i]), "%s", folders[i]);
    }
    s->folder_count = i;
    rescan(s);
    lgs_logf("net disc: serving %u ISO(s) on tcp %u", (unsigned)s->iso_count, (unsigned)port);
    return s;
}

static void conn_close(lgs_isvr *s, size_t i)
{
    isvr_conn *c = s->conns[i];

    if (c == NULL) {
        return;
    }
    lgs_sock_close(c->sock);
    lgs_file_close(c->iso);
    lgs_free(c->out);
    lgs_free(c);
    s->conns[i] = NULL;
}

void lgs_isvr_close(lgs_isvr *s)
{
    size_t i;

    if (s == NULL) {
        return;
    }
    for (i = 0; i < LGS_ISVR_MAX_CONNS; i++) {
        conn_close(s, i);
    }
    lgs_sock_close(s->listener);
    lgs_free(s->isos);
    lgs_free(s);
}

size_t lgs_isvr_count(const lgs_isvr *s)
{
    return s->iso_count;
}

/* A small reply, whole, to go out. */
static int reply(isvr_conn *c, const void *bytes, size_t len)
{
    c->out = (uint8_t *)lgs_malloc(len ? len : 1u);
    if (c->out == NULL) {
        return -1;
    }
    memcpy(c->out, bytes, len);
    c->out_len = len;
    c->out_off = 0;
    return 0;
}

static void unmount(isvr_conn *c)
{
    lgs_file_close(c->iso);
    c->iso = LGS_FH_NONE;
    c->iso_size = 0;
}

/* A mount's name in full: "\Mount", backslashes and NULs taken out, then matched against the ISOs' names' ends. */
static int finish_mount(lgs_isvr *s, isvr_conn *c)
{
    char name[ISVR_NAME_CAP];
    size_t n = 0;
    size_t i;
    uint8_t answer[4];
    const char *p = c->mount;

    while ((size_t)(p - c->mount) < c->mount_len && n + 1u < sizeof(name)) {
        if (strncmp(p, "\\Mount", 6) == 0) {
            p += 6;
            continue;
        }
        if (*p != '\\' && *p != '\0') {
            name[n++] = *p;
        }
        p++;
    }
    name[n] = '\0';
    c->mounting = 0;
    if (strcmp(name, "[Disable Current ISO]") == 0) {
        unmount(c);
        lgs_logf("net disc: unmounted");
        put_u32(answer, 0);
        return reply(c, answer, 4);
    }
    put_u32(answer, 0);
    for (i = 0; n > 0u && i < s->iso_count; i++) {
        size_t len = strlen(s->isos[i].name);
        if (len >= n && strcmp(s->isos[i].name + len - n, name) == 0) {
            lgs_fh f = lgs_file_open(s->isos[i].path, LGS_OPEN_READ);
            if (f != LGS_FH_NONE) {
                unmount(c);
                c->iso = f;
                c->iso_size = s->isos[i].size;
                put_u32(answer, 1);
                lgs_logf("net disc: mounted %s", s->isos[i].name);
            }
            break;
        }
    }
    if (get_u32(answer) == 0u) {
        lgs_logf("net disc: no ISO is called %s", name);
    }
    return reply(c, answer, 4);
}

/* A whole request: its reply readied, or a mount's name awaited. -1 to close the connection. */
static int handle_request(lgs_isvr *s, isvr_conn *c)
{
    const uint8_t *r = c->in;
    unsigned cmd = (unsigned)r[4] << 8 | r[5];
    unsigned index = (unsigned)r[6] << 8 | r[7];
    uint64_t offset = (uint64_t)get_u32(r + 8) << 32 | get_u32(r + 12);
    uint32_t length = get_u32(r + 16);
    uint8_t small[8];

    if (memcmp(r, "ISVR", 4) != 0) {
        return -1;
    }
    switch (cmd) {
    case CMD_PING:
        return reply(c, "ISVRokOK", 8);
    case CMD_SIZE:
        put_u32(small, c->iso != LGS_FH_NONE ? (uint32_t)(c->iso_size / ISVR_SECTOR) : 0u);
        put_u32(small + 4, ISVR_SECTOR);
        return reply(c, small, 8);
    case CMD_TYPE1:
        put_u32(small, 0);
        return reply(c, small, 4);
    case CMD_READ:
        if (length > LGS_ISVR_MAX_READ) {
            return -1;
        }
        c->out = (uint8_t *)lgs_malloc(ISVR_CHUNK);
        if (c->out == NULL) {
            return -1;
        }
        c->out_len = 0;
        c->out_off = 0;
        c->read_offset = offset;
        c->read_left = length;
        return 0;
    case CMD_NAME: {
        const char *name = index < s->iso_count ? s->isos[index].name : "";
        size_t name_len = strlen(name);
        if (length > ISVR_NAME_CAP * 4u) {
            return -1;
        }
        c->out = (uint8_t *)lgs_calloc(1, length ? length : 1u);
        if (c->out == NULL) {
            return -1;
        }
        memcpy(c->out, name, name_len < length ? name_len : length);
        c->out_len = length;
        c->out_off = 0;
        return 0;
    }
    case CMD_MOUNT:
        if (length == 0u || length >= ISVR_NAME_CAP) {
            return -1;
        }
        c->mounting = 1;
        c->mount_len = length;
        c->mount_got = 0;
        return 0;
    default:
        return -1;
    }
}

/* The next chunk of a read into out: the ISO's bytes where it has them, zeros past its end or with none mounted. */
static int fill_read(isvr_conn *c)
{
    size_t n = c->read_left < ISVR_CHUNK ? (size_t)c->read_left : ISVR_CHUNK;
    size_t have = 0;

    if (c->iso != LGS_FH_NONE && c->read_offset < c->iso_size) {
        uint64_t left = c->iso_size - c->read_offset;
        have = left < n ? (size_t)left : n;
        if (lgs_file_read_at(c->iso, c->out, have, c->read_offset) != 0) {
            return -1;
        }
    }
    memset(c->out + have, 0, n - have);
    c->out_len = n;
    c->out_off = 0;
    c->read_offset += n;
    c->read_left -= n;
    return 0;
}

/* What the socket allows, read and written: a request read only once the last reply is out. -1 to close the
 * connection. */
static int conn_io(lgs_isvr *s, isvr_conn *c, int readable)
{
    if (readable && c->out == NULL) {
        for (;;) {
            long n;
            if (c->mounting) {
                n = lgs_tcp_recv(c->sock, c->mount + c->mount_got, c->mount_len - c->mount_got);
                if (n <= 0) {
                    return (int)n;
                }
                c->mount_got += (size_t)n;
                if (c->mount_got == c->mount_len && finish_mount(s, c) != 0) {
                    return -1;
                }
            } else {
                n = lgs_tcp_recv(c->sock, c->in + c->in_len, ISVR_REQUEST - c->in_len);
                if (n <= 0) {
                    return (int)n;
                }
                c->in_len += (size_t)n;
                if (c->in_len == ISVR_REQUEST) {
                    c->in_len = 0;
                    if (handle_request(s, c) != 0) {
                        return -1;
                    }
                }
            }
            if (c->out != NULL) {
                break;
            }
        }
    }
    while (c->out != NULL) {
        if (c->out_off == c->out_len && c->read_left > 0u && fill_read(c) != 0) {
            return -1;
        }
        while (c->out_off < c->out_len) {
            long n = lgs_tcp_send(c->sock, c->out + c->out_off, c->out_len - c->out_off);
            if (n <= 0) {
                return (int)n;
            }
            c->out_off += (size_t)n;
        }
        if (c->read_left == 0u) {
            lgs_free(c->out);
            c->out = NULL;
            c->out_len = c->out_off = 0;
        }
    }
    return 0;
}

static void accept_conns(lgs_isvr *s)
{
    for (;;) {
        lgs_sock fd = lgs_tcp_accept(s->listener);
        size_t i;

        if (fd == LGS_SOCK_NONE) {
            return;
        }
        for (i = 0; i < LGS_ISVR_MAX_CONNS && s->conns[i] != NULL; i++) {
        }
        if (i == LGS_ISVR_MAX_CONNS) {
            lgs_sock_close(fd);
            continue;
        }
        s->conns[i] = (isvr_conn *)lgs_calloc(1, sizeof(isvr_conn));
        if (s->conns[i] == NULL) {
            lgs_sock_close(fd);
            continue;
        }
        s->conns[i]->sock = fd;
        s->conns[i]->iso = LGS_FH_NONE;
        s->conns[i]->last_ms = lgs_plat_now_ms();
        rescan(s);
    }
}

size_t lgs_isvr_poll_fill(lgs_isvr *s, lgs_pollent *ents, size_t cap)
{
    size_t n = 0;
    size_t i;
    uint32_t now = lgs_plat_now_ms();

    if (cap == 0u) {
        return 0;
    }
    ents[n].sock = s->listener;
    ents[n++].want_read = 1;
    for (i = 0; i < LGS_ISVR_MAX_CONNS && n < cap; i++) {
        isvr_conn *c = s->conns[i];
        if (c == NULL) {
            continue;
        }
        /* A client gone quiet: its ISO let go. */
        if ((uint32_t)(now - c->last_ms) > ISVR_IDLE_MS) {
            conn_close(s, i);
            continue;
        }
        ents[n].sock = c->sock;
        ents[n].want_read = c->out == NULL;
        ents[n].want_write = c->out != NULL;
        n++;
    }
    return n;
}

void lgs_isvr_poll_done(lgs_isvr *s, const lgs_pollent *ents, size_t count)
{
    size_t e;

    if (count == 0u) {
        return;
    }
    if (ents[0].readable) {
        accept_conns(s);
    }
    for (e = 1; e < count; e++) {
        size_t i;
        for (i = 0; i < LGS_ISVR_MAX_CONNS; i++) {
            isvr_conn *c = s->conns[i];
            if (c == NULL || c->sock != ents[e].sock || (!ents[e].readable && !ents[e].writable)) {
                continue;
            }
            c->last_ms = lgs_plat_now_ms();
            if (conn_io(s, c, ents[e].readable) != 0) {
                conn_close(s, i);
            }
            break;
        }
    }
}
