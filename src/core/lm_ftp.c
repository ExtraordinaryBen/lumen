#include "lm_ftp.h"

#include <arpa/inet.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#include "lm_platform.h"

#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif

enum {
	/* How often a wait looks to see whether the server is stopping. */
	POLL_MS = 200,
	/* A client that sends nothing for this long is let go; a transfer that moves nothing for STALL_MS is ended. */
	IDLE_MS = 600000,
	STALL_MS = 30000,
	/* How long a data connection is waited for after the 150. */
	DATA_WAIT_MS = 20000,
	LINE_BYTES = 1024,
	BLOCK_BYTES = 65536,
	/* Wrong passwords before the connection is closed. */
	MAX_FAILS = 3,
	MAX_MOUNTS = 8,
	MAX_COMPONENTS = 64,
	/* The passive ports tried when the system won't give one. */
	PASV_FIRST = 50000,
	PASV_COUNT = 100,
	/* A listing is sent in pieces this big. */
	OUT_BYTES = 8192,
};

typedef struct mount {
	char name[16];
	char root[LM_PATH_BYTES];
} mount;

typedef struct session {
	struct lm_ftp *ftp;
	pthread_t thread;
	int in_use;
	int finished;
	/* The control connection, who it's with, and our address as they reached it (for PASV's answer). */
	int fd;
	uint32_t peer;
	uint32_t local;
	char peer_text[24];
	char in[LINE_BYTES * 2];
	size_t in_len;
	int user_ok;
	int logged_in;
	int fails;
	/* Where the client is, as an FTP path. */
	char cwd[LM_PATH_BYTES];
	/* The data connection to come: a passive listener, or an address to connect to (PORT). */
	int pasv;
	int active;
	uint32_t active_ip;
	uint16_t active_port;
	/* REST's offset for the next transfer, and RNFR's file for RNTO. */
	uint64_t rest;
	char rename_from[LM_PATH_BYTES];
	int has_rename;
	uint8_t *block;
} session;

struct lm_ftp {
	lm_ftp_config config;
	mount mounts[MAX_MOUNTS];
	size_t mount_count;
	/* One folder as the root (a PC), rather than the drives. */
	int single;
	pthread_t thread;
	pthread_mutex_t lock;
	/* Under lock. */
	int stop;
	int running;
	char state[64];
	char address[64];
	unsigned clients;
	unsigned transfers;
	uint32_t logins;
	char login_peer[24];
	session sessions[LM_FTP_MAX_CLIENTS];
};

/* Small things */

static int stopping(lm_ftp *ftp)
{
	pthread_mutex_lock(&ftp->lock);
	const int stop = ftp->stop;
	pthread_mutex_unlock(&ftp->lock);
	return stop;
}

static void set_state(lm_ftp *ftp, int running, const char *state, const char *address)
{
	pthread_mutex_lock(&ftp->lock);
	ftp->running = running;
	snprintf(ftp->state, sizeof ftp->state, "%s", state);
	snprintf(ftp->address, sizeof ftp->address, "%s", address);
	pthread_mutex_unlock(&ftp->lock);
}

static void nap(lm_ftp *ftp, unsigned ms)
{
	for (unsigned waited = 0; waited < ms && !stopping(ftp); waited += 100) {
		struct timespec ts = { 0, 100 * 1000000L };
		nanosleep(&ts, NULL);
	}
}

static void set_nonblock(int fd)
{
	const int flags = fcntl(fd, F_GETFL, 0);
	if (flags >= 0)
		fcntl(fd, F_SETFL, flags | O_NONBLOCK);
}

/* Replies and listings are sent when they're written, not held for more to come: a client waits on each. */
static void set_nodelay(int fd)
{
	const int one = 1;
	setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
}

static void ip_text(uint32_t ip, char *out, size_t bytes)
{
	snprintf(out, bytes, "%u.%u.%u.%u", (unsigned)(ip >> 24), (unsigned)(ip >> 16 & 255), (unsigned)(ip >> 8 & 255),
		(unsigned)(ip & 255));
}

/* Waits for fd to be ready for events, in slices so a stop is seen: 1 when ready, 0 when ms ran out, -1 when the
 * server is stopping or the socket failed. */
static int wait_fd(lm_ftp *ftp, int fd, short events, unsigned ms)
{
	const uint64_t until = lm_now_ms() + ms;
	for (;;) {
		if (stopping(ftp))
			return -1;
		struct pollfd p = { fd, events, 0 };
		const uint64_t now = lm_now_ms();
		const unsigned left = now >= until ? 0 : (unsigned)(until - now);
		const int rc = poll(&p, 1, (int)(left < POLL_MS ? left : POLL_MS));
		if (rc > 0)
			return 1;
		if (rc < 0 && errno != EINTR)
			return -1;
		if (left == 0 || lm_now_ms() >= until)
			return 0;
	}
}

/* All of buf sent, waiting for room as long as the other end keeps taking it: 0, or -1 when it stalls, closes or the
 * server stops. */
static int send_all(lm_ftp *ftp, int fd, const void *buf, size_t length)
{
	const char *p = buf;
	while (length) {
		const ssize_t n = send(fd, p, length, MSG_NOSIGNAL);
		if (n > 0) {
			p += n;
			length -= (size_t)n;
			continue;
		}
		if (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR)
			return -1;
		if (wait_fd(ftp, fd, POLLOUT, STALL_MS) != 1)
			return -1;
	}
	return 0;
}

/* A reply on the control connection. */
static int reply(session *s, const char *format, ...) __attribute__((format(printf, 2, 3)));
static int reply(session *s, const char *format, ...)
{
	char line[LINE_BYTES + 64];
	va_list args;
	va_start(args, format);
	int n = vsnprintf(line, sizeof line - 2, format, args);
	va_end(args);
	if (n < 0)
		return -1;
	if ((size_t)n > sizeof line - 3)
		n = (int)sizeof line - 3;
	line[n++] = '\r';
	line[n++] = '\n';
	return send_all(s->ftp, s->fd, line, (size_t)n);
}

/* Time: a Unix timestamp as a calendar date (UTC), as time.h's gmtime would, without its shared buffer. */
typedef struct civil {
	int year, month, day, hour, minute, second;
} civil;

static civil civil_of(int64_t t)
{
	int64_t days = t / 86400, rest = t % 86400;
	if (rest < 0) {
		rest += 86400;
		days--;
	}
	civil c = { 0, 0, 0, (int)(rest / 3600), (int)(rest % 3600 / 60), (int)(rest % 60) };
	days += 719468;
	const int64_t era = (days >= 0 ? days : days - 146096) / 146097;
	const unsigned doe = (unsigned)(days - era * 146097);
	const unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
	const unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
	const unsigned mp = (5 * doy + 2) / 153;
	c.day = (int)(doy - (153 * mp + 2) / 5 + 1);
	c.month = (int)(mp < 10 ? mp + 3 : mp - 9);
	c.year = (int)(yoe + (unsigned)era * 400) + (c.month <= 2);
	return c;
}

/* Paths */

/* Splits an FTP path against the client's directory into its components, "." and ".." dealt with and never above the
 * root: 0, or -1 for one with a character the drives' names can't hold. comps point into buf. */
static int split_path(const char *cwd, const char *arg, char *buf, size_t buf_bytes, char *comps[], size_t *count)
{
	const int absolute = arg[0] == '/';
	if (snprintf(buf, buf_bytes, "%s/%s", absolute ? "" : cwd, arg) >= (int)buf_bytes)
		return -1;
	*count = 0;
	char *save = NULL;
	for (char *part = strtok_r(buf, "/", &save); part; part = strtok_r(NULL, "/", &save)) {
		if (strcmp(part, ".") == 0)
			continue;
		if (strcmp(part, "..") == 0) {
			if (*count)
				(*count)--;
			continue;
		}
		for (const char *c = part; *c; c++)
			if (*c == '\\' || *c == ':' || (unsigned char)*c < 0x20)
				return -1;
		if (strlen(part) > 255 || *count == MAX_COMPONENTS)
			return -1;
		comps[(*count)++] = part;
	}
	return 0;
}

typedef struct resolved {
	/* The FTP path, normalised; and the native one. */
	char ftp[LM_PATH_BYTES];
	char native[LM_PATH_BYTES];
	/* The list of drives, which no file system holds, and a drive's root, which stat may not know. */
	int drives;
	int drive_root;
} resolved;

static void join_native(char *out, size_t bytes, char *comps[], size_t from, size_t count)
{
	for (size_t i = from; i < count; i++) {
		const size_t used = strlen(out);
		if (used && out[used - 1] != lm_sep && out[used - 1] != ':')
			snprintf(out + used, bytes - used, "%c", lm_sep);
		snprintf(out + strlen(out), bytes - strlen(out), "%s", comps[i]);
	}
}

static int resolve(session *s, const char *arg, resolved *r)
{
	char buf[LM_PATH_BYTES * 2], *comps[MAX_COMPONENTS];
	size_t count;
	memset(r, 0, sizeof *r);
	if (split_path(s->cwd, arg, buf, sizeof buf, comps, &count) != 0)
		return -1;
	r->ftp[0] = '\0';
	for (size_t i = 0; i < count; i++)
		snprintf(r->ftp + strlen(r->ftp), sizeof r->ftp - strlen(r->ftp), "/%s", comps[i]);
	if (count == 0)
		snprintf(r->ftp, sizeof r->ftp, "/");
	const lm_ftp *ftp = s->ftp;
	if (ftp->single) {
		snprintf(r->native, sizeof r->native, "%s", ftp->mounts[0].root);
		join_native(r->native, sizeof r->native, comps, 0, count);
		return strlen(r->native) < sizeof r->native - 1 ? 0 : -1;
	}
	if (count == 0) {
		r->drives = 1;
		return 0;
	}
	for (size_t m = 0; m < ftp->mount_count; m++) {
		if (strcasecmp(comps[0], ftp->mounts[m].name) != 0)
			continue;
		snprintf(r->native, sizeof r->native, "%s", ftp->mounts[m].root);
		join_native(r->native, sizeof r->native, comps, 1, count);
		r->drive_root = count == 1;
		return strlen(r->native) < sizeof r->native - 1 ? 0 : -1;
	}
	return -1;
}

typedef struct entry_info {
	int dir;
	uint64_t size;
	int64_t mtime;
} entry_info;

/* What a native path is: 0 when it's there. */
static int info_of(const resolved *r, entry_info *info)
{
	memset(info, 0, sizeof *info);
	if (r->drives) {
		info->dir = 1;
		return 0;
	}
	struct stat st;
	if (stat(r->native, &st) == 0) {
		info->dir = S_ISDIR(st.st_mode);
		info->size = info->dir ? 0 : (uint64_t)st.st_size;
		info->mtime = (int64_t)st.st_mtime;
		return 0;
	}
	if (r->drive_root) {
		DIR *dir = opendir(r->native);
		if (dir) {
			closedir(dir);
			info->dir = 1;
			return 0;
		}
	}
	return -1;
}

/* Data connections */

static void forget_data(session *s)
{
	if (s->pasv >= 0)
		close(s->pasv);
	s->pasv = -1;
	s->active = 0;
}

static int listen_passive(uint16_t *port)
{
	const int fd = socket(AF_INET, SOCK_STREAM, 0);
	if (fd < 0)
		return -1;
	const int one = 1;
	setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
	struct sockaddr_in addr;
	for (int attempt = -1; attempt < PASV_COUNT; attempt++) {
		memset(&addr, 0, sizeof addr);
		addr.sin_family = AF_INET;
		addr.sin_addr.s_addr = htonl(INADDR_ANY);
		/* The system's own pick first, then a range of ours, if it won't say which it gave. */
		addr.sin_port = htons(attempt < 0 ? 0 : (uint16_t)(PASV_FIRST + attempt));
		if (bind(fd, (struct sockaddr *)&addr, sizeof addr) != 0)
			continue;
		socklen_t length = sizeof addr;
		if (listen(fd, 1) != 0 || getsockname(fd, (struct sockaddr *)&addr, &length) != 0 || addr.sin_port == 0) {
			if (attempt < 0)
				continue;
			break;
		}
		*port = ntohs(addr.sin_port);
		set_nonblock(fd);
		return fd;
	}
	close(fd);
	return -1;
}

/* The data connection the client set up (PASV, EPSV or PORT), made: its socket, or -1. */
static int open_data(session *s)
{
	int fd = -1;
	if (s->pasv >= 0) {
		if (wait_fd(s->ftp, s->pasv, POLLIN, DATA_WAIT_MS) == 1) {
			struct sockaddr_in addr;
			socklen_t length = sizeof addr;
			fd = accept(s->pasv, (struct sockaddr *)&addr, &length);
			/* Only the client the control connection is with; another is somebody else's guess at the port. */
			if (fd >= 0 && ntohl(addr.sin_addr.s_addr) != s->peer) {
				close(fd);
				fd = -1;
			}
		}
	} else if (s->active) {
		fd = socket(AF_INET, SOCK_STREAM, 0);
		if (fd >= 0) {
			set_nonblock(fd);
			struct sockaddr_in addr;
			memset(&addr, 0, sizeof addr);
			addr.sin_family = AF_INET;
			addr.sin_port = htons(s->active_port);
			addr.sin_addr.s_addr = htonl(s->active_ip);
			const int rc = connect(fd, (struct sockaddr *)&addr, sizeof addr);
			/* getpeername tells a connection that was made from one that wasn't, where SO_ERROR isn't there to. */
			socklen_t length = sizeof addr;
			if (rc != 0 && (errno != EINPROGRESS || wait_fd(s->ftp, fd, POLLOUT, DATA_WAIT_MS) != 1 ||
								   getpeername(fd, (struct sockaddr *)&addr, &length) != 0)) {
				close(fd);
				fd = -1;
			}
		}
	}
	forget_data(s);
	if (fd >= 0) {
		set_nonblock(fd);
		set_nodelay(fd);
		const int size = 256 * 1024;
		setsockopt(fd, SOL_SOCKET, SO_SNDBUF, &size, sizeof size);
		setsockopt(fd, SOL_SOCKET, SO_RCVBUF, &size, sizeof size);
	}
	return fd;
}

static void transfer_started(session *s)
{
	pthread_mutex_lock(&s->ftp->lock);
	s->ftp->transfers++;
	pthread_mutex_unlock(&s->ftp->lock);
}

static void transfer_ended(session *s)
{
	pthread_mutex_lock(&s->ftp->lock);
	s->ftp->transfers--;
	pthread_mutex_unlock(&s->ftp->lock);
}

/* Listings */

typedef struct out {
	session *s;
	int fd;
	char buf[OUT_BYTES];
	size_t length;
	int failed;
} out;

static void out_flush(out *o)
{
	if (o->length && !o->failed && send_all(o->s->ftp, o->fd, o->buf, o->length) != 0)
		o->failed = 1;
	o->length = 0;
}

static void out_add(out *o, const char *text)
{
	const size_t length = strlen(text);
	if (length > sizeof o->buf)
		return;
	if (o->length + length > sizeof o->buf)
		out_flush(o);
	memcpy(o->buf + o->length, text, length);
	o->length += length;
}

typedef enum list_style { LIST_LONG, LIST_NAMES, LIST_FACTS } list_style;

static void out_entry(out *o, list_style style, const char *name, const entry_info *info, int64_t now)
{
	static const char *const MONTHS[] = { "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov",
		"Dec" };
	char line[LM_PATH_BYTES + 128];
	const civil c = civil_of(info->mtime);
	if (style == LIST_NAMES) {
		snprintf(line, sizeof line, "%s\r\n", name);
	} else if (style == LIST_FACTS) {
		snprintf(line, sizeof line, "type=%s;size=%llu;modify=%04d%02d%02d%02d%02d%02d; %s\r\n",
			info->dir ? "dir" : "file", (unsigned long long)info->size, c.year, c.month, c.day, c.hour, c.minute,
			c.second, name);
	} else {
		/* ls -l's: a time of day for the last half year, the year for older. */
		char when[16];
		if (now - info->mtime < 182 * 86400 && info->mtime <= now + 86400)
			snprintf(when, sizeof when, "%02d:%02d", c.hour, c.minute);
		else
			snprintf(when, sizeof when, " %04d", c.year);
		snprintf(line, sizeof line, "%s 1 xbox xbox %llu %s %2d %s %s\r\n",
			info->dir ? "drwxr-xr-x" : "-rw-r--r--", (unsigned long long)info->size,
			MONTHS[c.month >= 1 && c.month <= 12 ? c.month - 1 : 0], c.day, when, name);
	}
	out_add(o, line);
}

/* Entries sorted by name, so a client's list is the same each time. */
typedef struct listed {
	char name[256];
	entry_info info;
} listed;

static int by_listed_name(const void *a, const void *b)
{
	return strcasecmp(((const listed *)a)->name, ((const listed *)b)->name);
}

/* A directory's entries (or the drives) written to a data connection. */
static void write_listing(out *o, const resolved *r, list_style style)
{
	const int64_t now = (int64_t)time(NULL);
	listed *items = NULL;
	size_t count = 0, capacity = 0;
	if (r->drives) {
		for (size_t m = 0; m < o->s->ftp->mount_count; m++) {
			DIR *dir = opendir(o->s->ftp->mounts[m].root);
			if (dir == NULL)
				continue;
			closedir(dir);
			if (count == capacity) {
				capacity = capacity ? capacity * 2 : 8;
				listed *more = realloc(items, capacity * sizeof *items);
				if (more == NULL)
					break;
				items = more;
			}
			snprintf(items[count].name, sizeof items[count].name, "%s", o->s->ftp->mounts[m].name);
			items[count].info = (entry_info){ 1, 0, (int64_t)now };
			count++;
		}
	} else {
		DIR *dir = opendir(r->native);
		if (dir == NULL)
			return;
		struct dirent *entry;
		while ((entry = readdir(dir)) != NULL) {
			if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0 || strlen(entry->d_name) > 255)
				continue;
			char path[LM_PATH_BYTES];
			struct stat st;
			if (snprintf(path, sizeof path, "%s%c%s", r->native, lm_sep, entry->d_name) >= (int)sizeof path ||
				stat(path, &st) != 0)
				continue;
			if (count == capacity) {
				capacity = capacity ? capacity * 2 : 64;
				listed *more = realloc(items, capacity * sizeof *items);
				if (more == NULL)
					break;
				items = more;
			}
			snprintf(items[count].name, sizeof items[count].name, "%s", entry->d_name);
			items[count].info.dir = S_ISDIR(st.st_mode);
			items[count].info.size = items[count].info.dir ? 0 : (uint64_t)st.st_size;
			items[count].info.mtime = (int64_t)st.st_mtime;
			count++;
		}
		closedir(dir);
	}
	if (count > 1)
		qsort(items, count, sizeof *items, by_listed_name);
	for (size_t i = 0; i < count && !o->failed; i++)
		out_entry(o, style, items[i].name, &items[i].info, now);
	free(items);
	out_flush(o);
}

/* Commands */

typedef struct command {
	const char *name;
	/* Takes the argument; returns 0 to end the session. */
	int (*run)(session *s, const char *arg);
	int needs_login;
} command;

static int cmd_user(session *s, const char *arg)
{
	s->logged_in = 0;
	s->user_ok = strcmp(arg, s->ftp->config.user) == 0;
	return reply(s, "331 Password required") == 0;
}

static int cmd_pass(session *s, const char *arg)
{
	if (s->user_ok && strcmp(arg, s->ftp->config.password) == 0) {
		s->logged_in = 1;
		pthread_mutex_lock(&s->ftp->lock);
		s->ftp->logins++;
		snprintf(s->ftp->login_peer, sizeof s->ftp->login_peer, "%s", s->peer_text);
		pthread_mutex_unlock(&s->ftp->lock);
		lm_log("ftp: %s logged in", s->peer_text);
		return reply(s, "230 Logged in") == 0;
	}
	s->user_ok = 0;
	lm_log("ftp: %s gave a wrong login", s->peer_text);
	if (++s->fails >= MAX_FAILS) {
		reply(s, "421 Too many wrong logins");
		return 0;
	}
	/* A pause, so guessing is slow. */
	nap(s->ftp, 1000);
	return reply(s, "530 Login incorrect") == 0;
}

static int cmd_quit(session *s, const char *arg)
{
	(void)arg;
	reply(s, "221 Goodbye");
	return 0;
}

static int cmd_noop(session *s, const char *arg)
{
	(void)arg;
	return reply(s, "200 Still here") == 0;
}

static int cmd_syst(session *s, const char *arg)
{
	(void)arg;
	return reply(s, "215 UNIX Type: L8") == 0;
}

static int cmd_feat(session *s, const char *arg)
{
	static const char FEATURES[] = "211-Features:\r\n UTF8\r\n MLST type*;size*;modify*;\r\n MLSD\r\n SIZE\r\n MDTM\r\n"
								   " REST STREAM\r\n EPSV\r\n211 End\r\n";
	(void)arg;
	return send_all(s->ftp, s->fd, FEATURES, sizeof FEATURES - 1) == 0;
}

static int cmd_opts(session *s, const char *arg)
{
	return reply(s, strncasecmp(arg, "UTF8", 4) == 0 ? "200 UTF-8 on" : "501 Not an option here") == 0;
}

static int cmd_ok(session *s, const char *arg)
{
	(void)arg;
	return reply(s, "200 Okay") == 0;
}

static int cmd_type(session *s, const char *arg)
{
	/* Both are sent as they are: the files are the same bytes, and clients ask for I. */
	if (arg[0] == 'A' || arg[0] == 'a' || arg[0] == 'I' || arg[0] == 'i' || arg[0] == 'L' || arg[0] == 'l')
		return reply(s, "200 Type set") == 0;
	return reply(s, "504 Type not supported") == 0;
}

static int cmd_pwd(session *s, const char *arg)
{
	(void)arg;
	char quoted[LM_PATH_BYTES * 2];
	size_t n = 0;
	for (const char *c = s->cwd; *c && n + 2 < sizeof quoted; c++) {
		if (*c == '"')
			quoted[n++] = '"';
		quoted[n++] = *c;
	}
	quoted[n] = '\0';
	return reply(s, "257 \"%s\" is the current directory", quoted) == 0;
}

static int cmd_cwd(session *s, const char *arg)
{
	resolved r;
	entry_info info;
	if (resolve(s, arg, &r) != 0 || info_of(&r, &info) != 0 || !info.dir)
		return reply(s, "550 Not a directory here") == 0;
	snprintf(s->cwd, sizeof s->cwd, "%s", r.ftp);
	return reply(s, "250 Directory changed") == 0;
}

static int cmd_cdup(session *s, const char *arg)
{
	(void)arg;
	return cmd_cwd(s, "..");
}

static int cmd_pasv(session *s, const char *arg)
{
	(void)arg;
	forget_data(s);
	uint16_t port = 0;
	s->pasv = listen_passive(&port);
	if (s->pasv < 0)
		return reply(s, "425 Can't open a data port") == 0;
	return reply(s, "227 Entering Passive Mode (%u,%u,%u,%u,%u,%u)", (unsigned)(s->local >> 24),
			   (unsigned)(s->local >> 16 & 255), (unsigned)(s->local >> 8 & 255), (unsigned)(s->local & 255),
			   (unsigned)(port >> 8), (unsigned)(port & 255)) == 0;
}

static int cmd_epsv(session *s, const char *arg)
{
	(void)arg;
	forget_data(s);
	uint16_t port = 0;
	s->pasv = listen_passive(&port);
	if (s->pasv < 0)
		return reply(s, "425 Can't open a data port") == 0;
	return reply(s, "229 Entering Extended Passive Mode (|||%u|)", (unsigned)port) == 0;
}

/* PORT a,b,c,d,p1,p2: only to the client the control connection is with. */
static int cmd_port(session *s, const char *arg)
{
	unsigned v[6];
	char end;
	if (sscanf(arg, "%u,%u,%u,%u,%u,%u%c", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5], &end) != 6)
		return reply(s, "501 Not an address") == 0;
	for (int i = 0; i < 6; i++)
		if (v[i] > 255)
			return reply(s, "501 Not an address") == 0;
	const uint32_t ip = v[0] << 24 | v[1] << 16 | v[2] << 8 | v[3];
	if (ip != s->peer)
		return reply(s, "500 Only to the address you're connected from") == 0;
	forget_data(s);
	s->active = 1;
	s->active_ip = ip;
	s->active_port = (uint16_t)(v[4] << 8 | v[5]);
	return reply(s, "200 Port set") == 0;
}

static int cmd_rest(session *s, const char *arg)
{
	char *end;
	const unsigned long long offset = strtoull(arg, &end, 10);
	if (end == arg || *end)
		return reply(s, "501 Not an offset") == 0;
	s->rest = offset;
	return reply(s, "350 Restarting at %llu", offset) == 0;
}

/* A listing, as LIST, NLST or MLSD. The arguments LIST is given (-a, -l) are ignored. */
static int list_command(session *s, const char *arg, list_style style)
{
	while (arg[0] == '-') {
		while (*arg && *arg != ' ')
			arg++;
		while (*arg == ' ')
			arg++;
	}
	resolved r;
	entry_info info;
	if (resolve(s, arg[0] ? arg : ".", &r) != 0 || info_of(&r, &info) != 0)
		return reply(s, "550 Not found") == 0;
	if (s->pasv < 0 && !s->active)
		return reply(s, "425 Use PASV or PORT first") == 0;
	if (style == LIST_FACTS && !info.dir) {
		forget_data(s);
		return reply(s, "501 Not a directory") == 0;
	}
	if (reply(s, "150 Here it comes") != 0)
		return 0;
	const int fd = open_data(s);
	if (fd < 0)
		return reply(s, "425 Can't open the data connection") == 0;
	transfer_started(s);
	out o = { s, fd, "", 0, 0 };
	if (info.dir) {
		write_listing(&o, &r, style);
	} else {
		/* A file asked for by name: its own line. */
		const char *slash = strrchr(r.ftp, '/');
		out_entry(&o, style, slash ? slash + 1 : r.ftp, &info, (int64_t)time(NULL));
		out_flush(&o);
	}
	close(fd);
	transfer_ended(s);
	return reply(s, o.failed ? "426 The listing didn't get through" : "226 Listing sent") == 0;
}

static int cmd_list(session *s, const char *arg)
{
	return list_command(s, arg, LIST_LONG);
}

static int cmd_nlst(session *s, const char *arg)
{
	return list_command(s, arg, LIST_NAMES);
}

static int cmd_mlsd(session *s, const char *arg)
{
	return list_command(s, arg, LIST_FACTS);
}

static int cmd_size(session *s, const char *arg)
{
	resolved r;
	entry_info info;
	if (resolve(s, arg, &r) != 0 || info_of(&r, &info) != 0 || info.dir)
		return reply(s, "550 Not a file") == 0;
	return reply(s, "213 %llu", (unsigned long long)info.size) == 0;
}

static int cmd_mdtm(session *s, const char *arg)
{
	resolved r;
	entry_info info;
	if (resolve(s, arg, &r) != 0 || info_of(&r, &info) != 0 || r.drives)
		return reply(s, "550 Not found") == 0;
	const civil c = civil_of(info.mtime);
	return reply(s, "213 %04d%02d%02d%02d%02d%02d", c.year, c.month, c.day, c.hour, c.minute, c.second) == 0;
}

/* The size and time a transfer took, as a line of the log. */
static void log_transfer(const session *s, const char *what, const char *path, uint64_t bytes, uint64_t start)
{
	const uint64_t ms = lm_now_ms() - start;
	lm_log("ftp: %s %s %s (%llu bytes, %llu ms, %llu KB/s)", s->peer_text, what, path, (unsigned long long)bytes,
		(unsigned long long)ms, (unsigned long long)(bytes / (ms ? ms : 1)));
}

static int cmd_retr(session *s, const char *arg)
{
	resolved r;
	entry_info info;
	const uint64_t rest = s->rest;
	s->rest = 0;
	if (resolve(s, arg, &r) != 0 || info_of(&r, &info) != 0 || info.dir || r.drives)
		return reply(s, "550 Not a file") == 0;
	if (s->pasv < 0 && !s->active)
		return reply(s, "425 Use PASV or PORT first") == 0;
	const int file = open(r.native, O_RDONLY);
	if (file < 0) {
		forget_data(s);
		return reply(s, "550 Can't read it") == 0;
	}
	if (rest && lseek(file, (off_t)rest, SEEK_SET) < 0) {
		close(file);
		forget_data(s);
		return reply(s, "554 Can't restart there") == 0;
	}
	if (reply(s, "150 Sending %llu bytes", (unsigned long long)(info.size > rest ? info.size - rest : 0)) != 0) {
		close(file);
		return 0;
	}
	const int fd = open_data(s);
	if (fd < 0) {
		close(file);
		return reply(s, "425 Can't open the data connection") == 0;
	}
	transfer_started(s);
	const uint64_t start = lm_now_ms();
	uint64_t sent = 0;
	int ok = 1;
	for (;;) {
		const ssize_t n = read(file, s->block, BLOCK_BYTES);
		if (n < 0) {
			ok = 0;
			break;
		}
		if (n == 0)
			break;
		if (send_all(s->ftp, fd, s->block, (size_t)n) != 0) {
			ok = 0;
			break;
		}
		sent += (uint64_t)n;
	}
	close(file);
	close(fd);
	transfer_ended(s);
	log_transfer(s, ok ? "sent" : "stopped sending", r.ftp, sent, start);
	return reply(s, ok ? "226 Transfer complete" : "426 The transfer didn't finish") == 0;
}

/* STOR and APPE: a file received. */
static int receive(session *s, const char *arg, int append)
{
	resolved r;
	entry_info info;
	const uint64_t rest = s->rest;
	s->rest = 0;
	if (resolve(s, arg, &r) != 0 || r.drives || r.drive_root)
		return reply(s, "550 Not a place for a file") == 0;
	if (info_of(&r, &info) == 0 && info.dir)
		return reply(s, "550 That's a folder") == 0;
	if (s->pasv < 0 && !s->active)
		return reply(s, "425 Use PASV or PORT first") == 0;
	int flags = O_WRONLY | O_CREAT;
	if (append)
		flags |= O_APPEND;
	else if (!rest)
		flags |= O_TRUNC;
	const int file = open(r.native, flags, 0644);
	if (file < 0) {
		forget_data(s);
		return reply(s, "550 Can't write there") == 0;
	}
	if (rest && !append && lseek(file, (off_t)rest, SEEK_SET) < 0) {
		close(file);
		forget_data(s);
		return reply(s, "554 Can't restart there") == 0;
	}
	if (reply(s, "150 Ready for it") != 0) {
		close(file);
		return 0;
	}
	const int fd = open_data(s);
	if (fd < 0) {
		close(file);
		return reply(s, "425 Can't open the data connection") == 0;
	}
	transfer_started(s);
	const uint64_t start = lm_now_ms();
	uint64_t received = 0;
	int failure = 0;
	for (;;) {
		const int ready = wait_fd(s->ftp, fd, POLLIN, STALL_MS);
		if (ready != 1) {
			failure = 1;
			break;
		}
		const ssize_t n = recv(fd, s->block, BLOCK_BYTES, 0);
		if (n == 0)
			break;
		if (n < 0) {
			if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)
				continue;
			failure = 1;
			break;
		}
		const uint8_t *p = s->block;
		size_t left = (size_t)n;
		while (left) {
			const ssize_t w = write(file, p, left);
			if (w <= 0) {
				/* A full drive, or a file past what FATX holds. */
				failure = errno == ENOSPC || errno == EFBIG ? 2 : 1;
				break;
			}
			p += w;
			left -= (size_t)w;
		}
		if (failure)
			break;
		received += (uint64_t)n;
	}
	close(file);
	close(fd);
	transfer_ended(s);
	log_transfer(s, failure ? "stopped receiving" : "received", r.ftp, received, start);
	if (failure == 2)
		return reply(s, "452 No room for it") == 0;
	return reply(s, failure ? "426 The transfer didn't finish" : "226 Transfer complete") == 0;
}

static int cmd_stor(session *s, const char *arg)
{
	return receive(s, arg, 0);
}

static int cmd_appe(session *s, const char *arg)
{
	return receive(s, arg, 1);
}

static int cmd_dele(session *s, const char *arg)
{
	resolved r;
	entry_info info;
	if (resolve(s, arg, &r) != 0 || info_of(&r, &info) != 0 || info.dir || r.drives)
		return reply(s, "550 Not a file") == 0;
	if (unlink(r.native) != 0)
		return reply(s, "550 Can't delete it") == 0;
	lm_log("ftp: %s deleted %s", s->peer_text, r.ftp);
	return reply(s, "250 Deleted") == 0;
}

static int cmd_mkd(session *s, const char *arg)
{
	resolved r;
	entry_info info;
	if (resolve(s, arg, &r) != 0 || r.drives || r.drive_root || info_of(&r, &info) == 0)
		return reply(s, "550 Can't make it there") == 0;
	if (mkdir(r.native, 0755) != 0)
		return reply(s, "550 Can't make it there") == 0;
	return reply(s, "257 \"%s\" created", r.ftp) == 0;
}

static int cmd_rmd(session *s, const char *arg)
{
	resolved r;
	entry_info info;
	if (resolve(s, arg, &r) != 0 || r.drives || r.drive_root || info_of(&r, &info) != 0 || !info.dir)
		return reply(s, "550 Not a folder") == 0;
	if (rmdir(r.native) != 0)
		return reply(s, "550 Can't remove it: is it empty?") == 0;
	lm_log("ftp: %s removed %s", s->peer_text, r.ftp);
	return reply(s, "250 Removed") == 0;
}

static int cmd_rnfr(session *s, const char *arg)
{
	resolved r;
	entry_info info;
	s->has_rename = 0;
	if (resolve(s, arg, &r) != 0 || r.drives || r.drive_root || info_of(&r, &info) != 0)
		return reply(s, "550 Not found") == 0;
	snprintf(s->rename_from, sizeof s->rename_from, "%s", r.native);
	s->has_rename = 1;
	return reply(s, "350 Now the new name") == 0;
}

static int cmd_rnto(session *s, const char *arg)
{
	resolved r;
	entry_info info;
	if (!s->has_rename)
		return reply(s, "503 RNFR first") == 0;
	s->has_rename = 0;
	/* Not over a file already there: the drives' rename refuses it, and so do we, the same everywhere. */
	if (resolve(s, arg, &r) != 0 || r.drives || r.drive_root || info_of(&r, &info) == 0)
		return reply(s, "550 Can't rename it to that") == 0;
	if (rename(s->rename_from, r.native) != 0)
		return reply(s, "550 Can't rename it") == 0;
	return reply(s, "250 Renamed") == 0;
}

static int cmd_site(session *s, const char *arg)
{
	/* CHMOD, which the drives have no use for, is taken so clients that send it after an upload aren't upset. */
	if (strncasecmp(arg, "CHMOD", 5) == 0)
		return reply(s, "200 Nothing to change here") == 0;
	return reply(s, "502 Not a SITE command here") == 0;
}

static int cmd_stat(session *s, const char *arg)
{
	(void)arg;
	return reply(s, "211 Lumen's FTP server, logged in from %s", s->peer_text) == 0;
}

static int cmd_abor(session *s, const char *arg)
{
	(void)arg;
	return reply(s, "226 Nothing to stop") == 0;
}

static const command COMMANDS[] = {
	{ "USER", cmd_user, 0 }, { "PASS", cmd_pass, 0 }, { "QUIT", cmd_quit, 0 }, { "NOOP", cmd_noop, 0 },
	{ "SYST", cmd_syst, 0 }, { "FEAT", cmd_feat, 0 }, { "OPTS", cmd_opts, 0 }, { "CLNT", cmd_ok, 0 },
	{ "TYPE", cmd_type, 1 }, { "MODE", cmd_ok, 1 }, { "STRU", cmd_ok, 1 }, { "ALLO", cmd_ok, 1 },
	{ "PWD", cmd_pwd, 1 }, { "XPWD", cmd_pwd, 1 }, { "CWD", cmd_cwd, 1 }, { "XCWD", cmd_cwd, 1 },
	{ "CDUP", cmd_cdup, 1 }, { "XCUP", cmd_cdup, 1 }, { "PASV", cmd_pasv, 1 }, { "EPSV", cmd_epsv, 1 },
	{ "PORT", cmd_port, 1 }, { "REST", cmd_rest, 1 }, { "LIST", cmd_list, 1 }, { "NLST", cmd_nlst, 1 },
	{ "MLSD", cmd_mlsd, 1 }, { "SIZE", cmd_size, 1 }, { "MDTM", cmd_mdtm, 1 }, { "RETR", cmd_retr, 1 },
	{ "STOR", cmd_stor, 1 }, { "APPE", cmd_appe, 1 }, { "DELE", cmd_dele, 1 }, { "MKD", cmd_mkd, 1 },
	{ "XMKD", cmd_mkd, 1 }, { "RMD", cmd_rmd, 1 }, { "XRMD", cmd_rmd, 1 }, { "RNFR", cmd_rnfr, 1 },
	{ "RNTO", cmd_rnto, 1 }, { "SITE", cmd_site, 1 }, { "STAT", cmd_stat, 1 }, { "ABOR", cmd_abor, 1 },
};

/* A client */

/* The next line from the control connection into line, without its end: 1 when there is one, 0 when the client has
 * gone, been idle too long or the server is stopping. */
static int read_line(session *s, char *line, size_t bytes)
{
	const uint64_t idle_from = lm_now_ms();
	for (;;) {
		char *end = memchr(s->in, '\n', s->in_len);
		if (end) {
			size_t length = (size_t)(end - s->in);
			const size_t used = length + 1;
			while (length && (s->in[length - 1] == '\r'))
				length--;
			if (length >= bytes)
				length = bytes - 1;
			memcpy(line, s->in, length);
			line[length] = '\0';
			memmove(s->in, s->in + used, s->in_len - used);
			s->in_len -= used;
			return 1;
		}
		if (s->in_len == sizeof s->in)
			s->in_len = 0;
		if (lm_now_ms() - idle_from >= IDLE_MS)
			return 0;
		const int ready = wait_fd(s->ftp, s->fd, POLLIN, POLL_MS);
		if (ready < 0)
			return 0;
		if (ready == 0)
			continue;
		const ssize_t n = recv(s->fd, s->in + s->in_len, sizeof s->in - s->in_len, 0);
		if (n == 0 || (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR))
			return 0;
		if (n > 0)
			s->in_len += (size_t)n;
	}
}

static void run_session(session *s)
{
	if (reply(s, "220 Lumen FTP, on an Xbox 360") != 0)
		return;
	char line[LINE_BYTES];
	while (read_line(s, line, sizeof line)) {
		char *arg = strchr(line, ' ');
		if (arg)
			*arg++ = '\0';
		else
			arg = line + strlen(line);
		for (char *c = line; *c; c++)
			if (*c >= 'a' && *c <= 'z')
				*c = (char)(*c - 'a' + 'A');
		const command *found = NULL;
		for (size_t i = 0; i < sizeof COMMANDS / sizeof COMMANDS[0]; i++)
			if (strcmp(line, COMMANDS[i].name) == 0)
				found = &COMMANDS[i];
		if (found == NULL) {
			if (reply(s, "502 %s isn't a command here", line) != 0)
				return;
			continue;
		}
		if (found->needs_login && !s->logged_in) {
			if (reply(s, "530 Log in first") != 0)
				return;
			continue;
		}
		if (!found->run(s, arg))
			return;
	}
}

static void *session_main(void *arg)
{
	session *s = arg;
	s->block = malloc(BLOCK_BYTES);
	if (s->block)
		run_session(s);
	forget_data(s);
	close(s->fd);
	free(s->block);
	s->block = NULL;
	pthread_mutex_lock(&s->ftp->lock);
	s->ftp->clients--;
	s->finished = 1;
	pthread_mutex_unlock(&s->ftp->lock);
	return NULL;
}

/* The server's thread */

static void reap(lm_ftp *ftp)
{
	for (int i = 0; i < LM_FTP_MAX_CLIENTS; i++) {
		session *s = &ftp->sessions[i];
		pthread_mutex_lock(&ftp->lock);
		const int done = s->in_use && s->finished;
		pthread_mutex_unlock(&ftp->lock);
		if (done) {
			pthread_join(s->thread, NULL);
			s->in_use = 0;
		}
	}
}

static void accept_client(lm_ftp *ftp, int listener)
{
	struct sockaddr_in addr;
	socklen_t length = sizeof addr;
	memset(&addr, 0, sizeof addr);
	const int fd = accept(listener, (struct sockaddr *)&addr, &length);
	if (fd < 0)
		return;
	set_nonblock(fd);
	set_nodelay(fd);
	session *s = NULL;
	for (int i = 0; i < LM_FTP_MAX_CLIENTS && !s; i++)
		if (!ftp->sessions[i].in_use)
			s = &ftp->sessions[i];
	if (s == NULL) {
		send(fd, "421 Too many connections\r\n", 26, MSG_NOSIGNAL);
		close(fd);
		return;
	}
	memset(s, 0, sizeof *s);
	s->ftp = ftp;
	s->fd = fd;
	s->pasv = -1;
	s->peer = ntohl(addr.sin_addr.s_addr);
	ip_text(s->peer, s->peer_text, sizeof s->peer_text);
	memset(&addr, 0, sizeof addr);
	length = sizeof addr;
	s->local = getsockname(fd, (struct sockaddr *)&addr, &length) == 0 ? ntohl(addr.sin_addr.s_addr) : 0;
	snprintf(s->cwd, sizeof s->cwd, "/");
	s->in_use = 1;
	pthread_mutex_lock(&ftp->lock);
	ftp->clients++;
	pthread_mutex_unlock(&ftp->lock);
	if (pthread_create(&s->thread, NULL, session_main, s) != 0) {
		pthread_mutex_lock(&ftp->lock);
		ftp->clients--;
		pthread_mutex_unlock(&ftp->lock);
		close(fd);
		s->in_use = 0;
		return;
	}
	lm_log("ftp: %s connected", s->peer_text);
}

static int open_listener(uint16_t port)
{
	const int fd = socket(AF_INET, SOCK_STREAM, 0);
	if (fd < 0)
		return -1;
	const int one = 1;
	setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
	struct sockaddr_in addr;
	memset(&addr, 0, sizeof addr);
	addr.sin_family = AF_INET;
	addr.sin_addr.s_addr = htonl(INADDR_ANY);
	addr.sin_port = htons(port);
	if (bind(fd, (struct sockaddr *)&addr, sizeof addr) != 0 || listen(fd, 8) != 0) {
		close(fd);
		return -1;
	}
	set_nonblock(fd);
	return fd;
}

static void *server_main(void *arg)
{
	lm_ftp *ftp = arg;
	/* A console's network comes up after Lumen starts (the original Xbox's after DHCP); a PC's is up, or loopback will do. */
	char address[64] = "";
	while (lm_address(address, sizeof address) != 0) {
		if (strcmp(lm_platform_name, "host") == 0) {
			snprintf(address, sizeof address, "127.0.0.1");
			break;
		}
		set_state(ftp, 0, "waiting for the network", "");
		nap(ftp, 500);
		if (stopping(ftp))
			return NULL;
	}
	int listener = -1;
	while (!stopping(ftp) && (listener = open_listener(ftp->config.port)) < 0) {
		char state[64];
		snprintf(state, sizeof state, "port %u won't open; trying again", (unsigned)ftp->config.port);
		set_state(ftp, 0, state, "");
		nap(ftp, 10000);
	}
	if (listener < 0)
		return NULL;
	char url[64];
	snprintf(url, sizeof url, "ftp://%s:%u", address, (unsigned)ftp->config.port);
	set_state(ftp, 1, "listening", url);
	lm_log("ftp: listening on %s", url);
	while (!stopping(ftp)) {
		reap(ftp);
		struct pollfd p = { listener, POLLIN, 0 };
		if (poll(&p, 1, POLL_MS) > 0 && (p.revents & POLLIN))
			accept_client(ftp, listener);
	}
	close(listener);
	/* The sessions see the stop within a poll slice. */
	for (int i = 0; i < LM_FTP_MAX_CLIENTS; i++) {
		if (ftp->sessions[i].in_use) {
			pthread_join(ftp->sessions[i].thread, NULL);
			ftp->sessions[i].in_use = 0;
		}
	}
	set_state(ftp, 0, "stopped", "");
	return NULL;
}

/* Settings and the public calls */

void lm_ftp_config_init(lm_ftp_config *config)
{
	memset(config, 0, sizeof *config);
	config->port = LM_FTP_PORT;
	snprintf(config->user, sizeof config->user, "xbox");
	snprintf(config->password, sizeof config->password, "xbox");
}

int lm_ftp_read(lm_ftp_config *config, const char *key, const char *value)
{
	if (strcmp(key, "ftp_port") == 0) {
		const long port = strtol(value, NULL, 10);
		if (port > 0 && port < 65536)
			config->port = (uint16_t)port;
		else
			lm_log("config: ftp_port = %s isn't a port; using %d", value, LM_FTP_PORT);
	} else if (strcmp(key, "ftp_user") == 0) {
		if (value[0] && strlen(value) < sizeof config->user)
			snprintf(config->user, sizeof config->user, "%s", value);
		else
			lm_log("config: ftp_user needs 1 to %d characters; using xbox", LM_FTP_CREDENTIAL_BYTES - 1);
	} else if (strcmp(key, "ftp_password") == 0) {
		if (value[0] && strlen(value) < sizeof config->password)
			snprintf(config->password, sizeof config->password, "%s", value);
		else
			lm_log("config: ftp_password needs 1 to %d characters; using xbox", LM_FTP_CREDENTIAL_BYTES - 1);
	} else {
		return 0;
	}
	return 1;
}

lm_ftp *lm_ftp_start(const lm_ftp_config *config)
{
	lm_ftp *ftp = calloc(1, sizeof *ftp);
	if (ftp == NULL)
		return NULL;
	ftp->config = *config;
	if (config->root[0]) {
		ftp->single = 1;
		ftp->mount_count = 1;
		snprintf(ftp->mounts[0].root, sizeof ftp->mounts[0].root, "%s", config->root);
	} else {
		/* The drives, each as /<name>: "hdd:\" is /hdd. */
		for (size_t i = 0; i < lm_drive_count && ftp->mount_count < MAX_MOUNTS; i++) {
			mount *m = &ftp->mounts[ftp->mount_count];
			const char *colon = strchr(lm_drives[i], ':');
			const size_t length = colon ? (size_t)(colon - lm_drives[i]) : strlen(lm_drives[i]);
			if (length == 0 || length >= sizeof m->name)
				continue;
			snprintf(m->name, sizeof m->name, "%.*s", (int)length, lm_drives[i]);
			snprintf(m->root, sizeof m->root, "%s", lm_drives[i]);
			ftp->mount_count++;
		}
	}
	pthread_mutex_init(&ftp->lock, NULL);
	snprintf(ftp->state, sizeof ftp->state, "starting");
	if (pthread_create(&ftp->thread, NULL, server_main, ftp) != 0) {
		lm_log("ftp: its thread didn't start");
		pthread_mutex_destroy(&ftp->lock);
		free(ftp);
		return NULL;
	}
	return ftp;
}

void lm_ftp_stop(lm_ftp *ftp)
{
	if (ftp == NULL)
		return;
	const uint64_t start = lm_now_ms();
	pthread_mutex_lock(&ftp->lock);
	ftp->stop = 1;
	pthread_mutex_unlock(&ftp->lock);
	pthread_join(ftp->thread, NULL);
	pthread_mutex_destroy(&ftp->lock);
	lm_log("ftp: stopped in %u ms", (unsigned)(lm_now_ms() - start));
	free(ftp);
}

void lm_ftp_status_get(lm_ftp *ftp, lm_ftp_status *status)
{
	memset(status, 0, sizeof *status);
	if (ftp == NULL) {
		snprintf(status->state, sizeof status->state, "off");
		return;
	}
	pthread_mutex_lock(&ftp->lock);
	status->running = ftp->running;
	snprintf(status->state, sizeof status->state, "%s", ftp->state);
	snprintf(status->address, sizeof status->address, "%s", ftp->address);
	status->clients = ftp->clients;
	status->transfers = ftp->transfers;
	pthread_mutex_unlock(&ftp->lock);
}

int lm_ftp_busy(lm_ftp *ftp)
{
	if (ftp == NULL)
		return 0;
	pthread_mutex_lock(&ftp->lock);
	const int busy = ftp->transfers > 0;
	pthread_mutex_unlock(&ftp->lock);
	return busy;
}

uint32_t lm_ftp_logins(lm_ftp *ftp, char *peer, size_t peer_bytes)
{
	if (ftp == NULL)
		return 0;
	pthread_mutex_lock(&ftp->lock);
	const uint32_t logins = ftp->logins;
	if (peer && peer_bytes)
		snprintf(peer, peer_bytes, "%s", ftp->login_peer);
	pthread_mutex_unlock(&ftp->lock);
	return logins;
}
