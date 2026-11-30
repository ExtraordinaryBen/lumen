#include "lm_disc.h"

#include <dirent.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#include "lm_platform.h"
#include "lm_xex.h"

enum {
	LOOK_EVERY_MS = 2000,
	/* An XBE's header: its magic, the base address it loads at (0x104), and its certificate's (0x118). */
	XBE_BASE_ADDRESS = 0x104,
	XBE_CERTIFICATE_ADDRESS = 0x118,
	/* In the certificate: the title ID (0x8), then its name, 40 UTF-16 characters (0xC). */
	XBE_TITLE_ID = 0x8,
	XBE_TITLE_NAME = 0xC,
	XBE_TITLE_NAME_CHARS = 40,
};

struct lm_disc {
	char root[LM_PATH_BYTES];
	pthread_t thread;
	pthread_mutex_t lock;
	pthread_cond_t wake;
	int stop;
	lm_disc_info current;
	/* Goes up each time what's in the drive changes; the caller's last seen. */
	unsigned generation;
	unsigned seen;
};

static uint32_t le32(const unsigned char *p)
{
	return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

/* An original Xbox game's title ID and name from its XBE's certificate; 0 when it could be read. */
static int read_xbe(const char *path, lm_disc_info *info)
{
	FILE *file = fopen(path, "rb");
	if (file == NULL)
		return -1;
	unsigned char head[0x200];
	int result = -1;
	if (fread(head, 1, sizeof head, file) == sizeof head && memcmp(head, "XBEH", 4) == 0) {
		const uint32_t base = le32(head + XBE_BASE_ADDRESS), certificate = le32(head + XBE_CERTIFICATE_ADDRESS);
		unsigned char cert[XBE_TITLE_NAME + XBE_TITLE_NAME_CHARS * 2];
		if (certificate > base && fseek(file, (long)(certificate - base), SEEK_SET) == 0 &&
			fread(cert, 1, sizeof cert, file) == sizeof cert) {
			info->title_id = le32(cert + XBE_TITLE_ID);
			/* UTF-16LE, as UTF-8; the names are Latin, so two- and three-byte characters are enough. */
			size_t n = 0;
			for (int i = 0; i < XBE_TITLE_NAME_CHARS; i++) {
				const unsigned c = cert[XBE_TITLE_NAME + 2 * i] | cert[XBE_TITLE_NAME + 2 * i + 1] << 8;
				if (c == 0 || n + 4 >= sizeof info->name)
					break;
				if (c < 0x80) {
					info->name[n++] = (char)c;
				} else if (c < 0x800) {
					info->name[n++] = (char)(0xC0 | c >> 6);
					info->name[n++] = (char)(0x80 | (c & 0x3F));
				} else {
					info->name[n++] = (char)(0xE0 | c >> 12);
					info->name[n++] = (char)(0x80 | (c >> 6 & 0x3F));
					info->name[n++] = (char)(0x80 | (c & 0x3F));
				}
			}
			info->name[n] = '\0';
			result = 0;
		}
	}
	fclose(file);
	return result;
}

/* What's in the drive now. */
static void look(const char *root, lm_disc_info *info)
{
	memset(info, 0, sizeof *info);
	char path[LM_PATH_BYTES];
	struct stat st;
	/* No folder: a PC's drive, for music CDs alone. */
	if (root[0] == '\0')
		goto cd;
	if (lm_path_join(path, sizeof path, root, "default.xex") == 0 && stat(path, &st) == 0 && S_ISREG(st.st_mode)) {
		lm_xex_info xex;
		char error[96];
		info->kind = LM_DISC_360;
		snprintf(info->path, sizeof info->path, "%s", path);
		if (lm_xex_read(path, &xex, error, sizeof error) == 0) {
			info->title_id = xex.title_id;
			info->media_id = xex.media_id;
			info->version = xex.version;
			info->disc_number = xex.disc_number;
			info->disc_count = xex.disc_count;
			snprintf(info->name, sizeof info->name, "%s", xex.name);
		}
		lm_xex_info_free(&xex);
		return;
	}
	if (lm_path_join(path, sizeof path, root, "default.xbe") == 0 && stat(path, &st) == 0 && S_ISREG(st.st_mode)) {
		info->kind = LM_DISC_XBOX;
		snprintf(info->path, sizeof info->path, "%s", path);
		read_xbe(path, info);
		return;
	}
	DIR *dir = opendir(root);
	if (dir) {
		info->kind = LM_DISC_OTHER;
		closedir(dir);
	}
cd:;
	/* A music CD has no files to open; a CD with music tracks besides its data has both. */
	lm_cd_toc toc;
	if (lm_cd_read_toc(&toc) != 0)
		return;
	const int tracks = lm_cd_music(&toc, info->tracks, LM_CD_MAX_TRACKS);
	if (tracks > 0) {
		info->kind = LM_DISC_AUDIO;
		info->track_count = tracks;
		lm_cd_disc_id(&toc, info->disc_id, info->toc_text, sizeof info->toc_text);
	}
}

static int same(const lm_disc_info *a, const lm_disc_info *b)
{
	return a->kind == b->kind && a->title_id == b->title_id && a->media_id == b->media_id &&
		strcmp(a->path, b->path) == 0 && strcmp(a->name, b->name) == 0 && strcmp(a->disc_id, b->disc_id) == 0 && a->track_count == b->track_count &&
		(a->track_count == 0 || (a->tracks[0].start == b->tracks[0].start &&
			a->tracks[a->track_count - 1].sectors == b->tracks[b->track_count - 1].sectors));
}

static void *watch(void *arg)
{
	lm_disc *disc = arg;
	pthread_mutex_lock(&disc->lock);
	while (!disc->stop) {
		pthread_mutex_unlock(&disc->lock);
		lm_disc_info now;
		look(disc->root, &now);
		pthread_mutex_lock(&disc->lock);
		if (!same(&now, &disc->current)) {
			disc->current = now;
			disc->generation++;
		}
		if (disc->stop)
			break;
		struct timespec until;
		clock_gettime(CLOCK_REALTIME, &until);
		until.tv_sec += LOOK_EVERY_MS / 1000;
		until.tv_nsec += (long)(LOOK_EVERY_MS % 1000) * 1000000;
		if (until.tv_nsec >= 1000000000) {
			until.tv_sec++;
			until.tv_nsec -= 1000000000;
		}
		pthread_cond_timedwait(&disc->wake, &disc->lock, &until);
	}
	pthread_mutex_unlock(&disc->lock);
	return NULL;
}

lm_disc *lm_disc_open(const char *root)
{
	if (root == NULL)
		return NULL;
	lm_disc *disc = calloc(1, sizeof *disc);
	if (disc == NULL)
		return NULL;
	snprintf(disc->root, sizeof disc->root, "%s", root);
	pthread_mutex_init(&disc->lock, NULL);
	pthread_cond_init(&disc->wake, NULL);
	if (pthread_create(&disc->thread, NULL, watch, disc) != 0) {
		pthread_cond_destroy(&disc->wake);
		pthread_mutex_destroy(&disc->lock);
		free(disc);
		return NULL;
	}
	return disc;
}

int lm_disc_poll(lm_disc *disc, lm_disc_info *info)
{
	pthread_mutex_lock(&disc->lock);
	const int changed = disc->generation != disc->seen;
	if (changed) {
		disc->seen = disc->generation;
		*info = disc->current;
	}
	pthread_mutex_unlock(&disc->lock);
	return changed;
}

void lm_disc_current(lm_disc *disc, lm_disc_info *info)
{
	pthread_mutex_lock(&disc->lock);
	*info = disc->current;
	pthread_mutex_unlock(&disc->lock);
}

void lm_disc_close(lm_disc *disc)
{
	if (disc == NULL)
		return;
	pthread_mutex_lock(&disc->lock);
	disc->stop = 1;
	pthread_cond_signal(&disc->wake);
	pthread_mutex_unlock(&disc->lock);
	pthread_join(disc->thread, NULL);
	pthread_cond_destroy(&disc->wake);
	pthread_mutex_destroy(&disc->lock);
	free(disc);
}
