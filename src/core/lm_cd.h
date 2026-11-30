#ifndef LM_CD_H
#define LM_CD_H

#include <stddef.h>
#include <stdint.h>

#include "lm_platform.h"

/* A CD's music tracks and its MusicBrainz disc ID, from its table of contents (lm_cd_read_toc in lm_platform.h). */

typedef struct lm_cd_track {
	uint8_t number;
	uint32_t start;
	uint32_t sectors;
} lm_cd_track;

enum {
	/* A disc ID is 28 characters. */
	LM_CD_ID_BYTES = 32,
	/* MusicBrainz's toc parameter: up to 102 numbers, '+' between. */
	LM_CD_TOC_TEXT_BYTES = 1024,
};

/* What's known about a music CD, by its disc ID: from MusicBrainz, through a plugin (plugins/cdinfo), kept in lumen.db.
 * Empty strings for what isn't known. */
enum { LM_CD_NAME_BYTES = 96 };
typedef struct lm_cd_info {
	char disc_id[LM_CD_ID_BYTES];
	char album[LM_CD_NAME_BYTES];
	char artist[LM_CD_NAME_BYTES];
	char year[8];
	/* MusicBrainz's release ID. */
	char release[40];
	int title_count;
	char titles[LM_CD_MAX_TRACKS][LM_CD_NAME_BYTES];
} lm_cd_info;

/* The music tracks of toc, in order, into tracks: how many. A track before a data track (a CD with data after its
 * music) ends 11400 sectors before it, the gap between the two sessions. */
int lm_cd_music(const lm_cd_toc *toc, lm_cd_track *tracks, int max);
/* The CD in the drive's music tracks: how many, or -1 when there's no CD. */
int lm_cd_tracks(lm_cd_track *tracks, int max);
/* The disc's MusicBrainz ID (https://musicbrainz.org/doc/Disc_ID_Calculation): its music tracks' first and last
 * numbers, lead-out and starts, each plus 150 sectors, as hex, through SHA-1, then base64 with '.', '_' and '-' for
 * '+', '/' and '='. toc_text gets the same as MusicBrainz's toc parameter ("1+12+267257+150+..."), for a lookup when
 * the ID isn't known. 0 when the disc has music. */
int lm_cd_disc_id(const lm_cd_toc *toc, char id[LM_CD_ID_BYTES], char *toc_text, size_t toc_bytes);

#endif
