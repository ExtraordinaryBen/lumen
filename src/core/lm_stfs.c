#include "lm_stfs.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The header's layout, the same for CON (signed by a console) and LIVE and PIRS (signed by Microsoft): the magic, a
 * signature, then the metadata at fixed places. Metadata version 2 shortens the thumbnails to 0x3D00 bytes and puts
 * more display names after each, so the title thumbnail stays at 0x571A in both. All numbers are big-endian; text is
 * UTF-16, big-endian, in fields of 0x80 bytes. */

enum {
	CONTENT_TYPE = 0x344,
	MEDIA_ID = 0x354,
	VERSION = 0x358,
	TITLE_ID = 0x360,
	DISC_NUMBER = 0x366,
	DISC_COUNT = 0x367,
	/* 18 locales of 0x80 bytes; English first. */
	DISPLAY_NAME = 0x411,
	TITLE_NAME = 0x1691,
	TEXT_BYTES = 0x80,
	THUMBNAIL_SIZE = 0x1712,
	TITLE_THUMBNAIL_SIZE = 0x1716,
	THUMBNAIL = 0x171A,
	TITLE_THUMBNAIL = 0x571A,
	THUMBNAIL_MAX = 0x4000,
	HEADER_BYTES = TITLE_THUMBNAIL + THUMBNAIL_MAX,
	/* Enough for the IDs and names, when a file is too short to have the thumbnails. */
	HEADER_MIN = TITLE_THUMBNAIL_SIZE + 4,
};

static uint32_t be32(const unsigned char *p)
{
	return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

/* A UTF-16BE field, up to its first nul, as UTF-8 into out, cut at a whole character. */
static void utf8_from_utf16be(const unsigned char *in, size_t in_bytes, char *out, size_t out_bytes)
{
	size_t used = 0;
	for (size_t i = 0; i + 1 < in_bytes; i += 2) {
		uint32_t c = (uint32_t)in[i] << 8 | in[i + 1];
		if (c == 0)
			break;
		if (c >= 0xD800 && c < 0xDC00 && i + 3 < in_bytes) {
			const uint32_t low = (uint32_t)in[i + 2] << 8 | in[i + 3];
			if (low >= 0xDC00 && low < 0xE000) {
				c = 0x10000 + ((c - 0xD800) << 10) + (low - 0xDC00);
				i += 2;
			}
		}
		if (c >= 0xD800 && c < 0xE000)
			c = 0xFFFD;
		unsigned char bytes[4];
		size_t n;
		if (c < 0x80) {
			bytes[0] = (unsigned char)c, n = 1;
		} else if (c < 0x800) {
			bytes[0] = (unsigned char)(0xC0 | c >> 6), bytes[1] = (unsigned char)(0x80 | (c & 0x3F)), n = 2;
		} else if (c < 0x10000) {
			bytes[0] = (unsigned char)(0xE0 | c >> 12), bytes[1] = (unsigned char)(0x80 | (c >> 6 & 0x3F));
			bytes[2] = (unsigned char)(0x80 | (c & 0x3F)), n = 3;
		} else {
			bytes[0] = (unsigned char)(0xF0 | c >> 18), bytes[1] = (unsigned char)(0x80 | (c >> 12 & 0x3F));
			bytes[2] = (unsigned char)(0x80 | (c >> 6 & 0x3F)), bytes[3] = (unsigned char)(0x80 | (c & 0x3F)), n = 4;
		}
		if (used + n >= out_bytes)
			break;
		memcpy(out + used, bytes, n);
		used += n;
	}
	out[used] = '\0';
	/* Names are padded with spaces in some packages. */
	while (used > 0 && out[used - 1] == ' ')
		out[--used] = '\0';
}

/* The thumbnail at offset, of the size the header gives at size_at, when it's there and a PNG. */
static void read_thumbnail(const unsigned char *h, size_t got, size_t size_at, size_t offset, lm_stfs_info *info)
{
	const uint32_t bytes = be32(h + size_at);
	if (info->icon || bytes <= 8 || bytes > THUMBNAIL_MAX || offset + bytes > got || memcmp(h + offset, "\x89PNG", 4) != 0)
		return;
	info->icon = malloc(bytes);
	if (info->icon) {
		memcpy(info->icon, h + offset, bytes);
		info->icon_bytes = bytes;
	}
}

int lm_stfs_read(const char *path, lm_stfs_info *info, char *error, size_t error_bytes)
{
	memset(info, 0, sizeof *info);
	FILE *file = fopen(path, "rb");
	if (file == NULL) {
		snprintf(error, error_bytes, "can't open it");
		return -1;
	}
	unsigned char *h = malloc(HEADER_BYTES);
	const size_t got = h ? fread(h, 1, HEADER_BYTES, file) : 0;
	fclose(file);
	int result = -1;
	if (h == NULL) {
		snprintf(error, error_bytes, "out of memory");
	} else if (got < HEADER_MIN || (memcmp(h, "CON ", 4) != 0 && memcmp(h, "LIVE", 4) != 0 && memcmp(h, "PIRS", 4) != 0)) {
		snprintf(error, error_bytes, "not a content package");
	} else {
		info->content_type = be32(h + CONTENT_TYPE);
		info->media_id = be32(h + MEDIA_ID);
		info->version = be32(h + VERSION);
		info->title_id = be32(h + TITLE_ID);
		info->disc_number = h[DISC_NUMBER];
		info->disc_count = h[DISC_COUNT];
		utf8_from_utf16be(h + DISPLAY_NAME, TEXT_BYTES, info->name, sizeof info->name);
		if (!info->name[0])
			utf8_from_utf16be(h + TITLE_NAME, TEXT_BYTES, info->name, sizeof info->name);
		read_thumbnail(h, got, TITLE_THUMBNAIL_SIZE, TITLE_THUMBNAIL, info);
		read_thumbnail(h, got, THUMBNAIL_SIZE, THUMBNAIL, info);
		result = 0;
	}
	free(h);
	return result;
}

void lm_stfs_info_free(lm_stfs_info *info)
{
	free(info->icon);
	info->icon = NULL;
	info->icon_bytes = 0;
}

int lm_stfs_is_game(uint32_t content_type)
{
	return content_type == LM_CONTENT_GOD || content_type == LM_CONTENT_ARCADE || content_type == LM_CONTENT_XBOX;
}
