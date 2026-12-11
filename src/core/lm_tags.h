#ifndef LM_TAGS_H
#define LM_TAGS_H

#include <stddef.h>
#include <stdint.h>

/* What a music file says of itself: ID3v2 (2.2, 2.3 and 2.4) and ID3v1 tags in an MP3, Vorbis comments in a FLAC or an
 * Ogg Vorbis file. Text is UTF-8, empty when the file doesn't say. Only the tags are read, a few KB, never the music;
 * an embedded picture is found, not read, so it can be copied out (lm_tags_save_picture) without holding it. */

enum { LM_TAG_BYTES = 128 };

typedef struct lm_tags {
	char title[LM_TAG_BYTES];
	char artist[LM_TAG_BYTES];
	char album[LM_TAG_BYTES];
	/* The album's artist (ID3's TPE2, ALBUMARTIST), for a compilation whose tracks' artists differ. */
	char album_artist[LM_TAG_BYTES];
	/* The track's and disc's numbers, 0 when not known. */
	int track;
	int disc;
	/* The picture inside the file (the front cover when there are several), as where its bytes are and how many;
	 * picture_bytes 0 for none. picture_ext is ".jpg" or ".png". */
	uint64_t picture_offset;
	uint32_t picture_bytes;
	char picture_ext[8];
} lm_tags;

/* path's tags into tags: 0 when it has any, -1 when it has none or can't be read (tags cleared either way). */
int lm_tags_read(const char *path, lm_tags *tags);
/* The picture lm_tags_read found in path copied, as it is, to the file out: 0 when written. */
int lm_tags_save_picture(const char *path, const lm_tags *tags, const char *out);

#endif
