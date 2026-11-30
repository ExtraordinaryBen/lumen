#ifndef LM_DISC_H
#define LM_DISC_H

#include <stddef.h>
#include <stdint.h>

#include "lm_library.h"
#include "lm_cd.h"
#include "lm_platform.h"

/* The disc drive, watched on a thread of its own, as reading a disc that's spinning up can take seconds: every 2 s it
 * looks for an Xbox 360 game (default.xex, whose title ID and disc its headers give, as they aren't encrypted), an
 * original Xbox game (default.xbe, whose title ID and name its certificate gives), a music CD (its audio tracks, from its
 * table of contents), or a disc that's none of those. Whether
 * the tray is open isn't known: that's the SMC's, which xsdk doesn't reach yet. */

typedef enum lm_disc_kind {
	LM_DISC_NONE,
	LM_DISC_360,
	LM_DISC_XBOX,
	/* A disc that isn't a game: a DVD, or data. */
	LM_DISC_OTHER,
	/* A music CD, or a CD with music tracks besides its data. */
	LM_DISC_AUDIO,
} lm_disc_kind;

typedef struct lm_disc_info {
	lm_disc_kind kind;
	/* The file to launch, for a game. */
	char path[LM_PATH_BYTES];
	uint32_t title_id;
	uint32_t media_id;
	uint32_t version;
	uint8_t disc_number;
	uint8_t disc_count;
	/* The name an original Xbox game's certificate gives; empty for a 360 game, whose .xex is encrypted. */
	char name[LM_NAME_BYTES];
	/* A music CD's audio tracks, its MusicBrainz disc ID, and its table of contents as MusicBrainz takes it. */
	int track_count;
	lm_cd_track tracks[LM_CD_MAX_TRACKS];
	char disc_id[LM_CD_ID_BYTES];
	char toc_text[LM_CD_TOC_TEXT_BYTES];
} lm_disc_info;

typedef struct lm_disc lm_disc;

/* Starts watching the drive at root; NULL when root is NULL (a PC without $LUMEN_DISC) or the thread can't start. */
lm_disc *lm_disc_open(const char *root);
/* 1 when what's in the drive changed since the last call, with it in info; 0 otherwise. */
int lm_disc_poll(lm_disc *disc, lm_disc_info *info);
/* What's in the drive, as last seen. */
void lm_disc_current(lm_disc *disc, lm_disc_info *info);
void lm_disc_close(lm_disc *disc);

#endif
