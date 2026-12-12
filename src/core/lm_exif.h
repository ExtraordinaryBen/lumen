#ifndef LM_EXIF_H
#define LM_EXIF_H

#include <stddef.h>

/* What a JPEG's EXIF says of its photo (docs/PHOTOS.md): which way up it is, when it was taken, and with what. Only the
 * first segments of the file are looked at, a few KB, never the picture. */

typedef struct lm_exif {
	/* 1 to 8 as EXIF numbers them (1 is as it is, 3 upside down, 6 a quarter turn clockwise to be upright, 8 the
	 * other way, 2, 4, 5 and 7 mirrored); 1 when the file doesn't say. */
	int orientation;
	/* The date taken as "2026-12-10 21:35:07", or "" when it isn't there. */
	char taken[24];
	char make[48];
	char model[48];
	/* The picture's size as EXIF records it, 0 when it doesn't. */
	int width;
	int height;
	/* The small JPEG some files hold as a preview (EXIF's second IFD): where it is in the bytes parsed, and how long;
	 * 0 for none. Usually 160 by 120, sometimes bigger. */
	size_t thumb_offset;
	size_t thumb_length;
} lm_exif;

/* A JPEG's EXIF read from the start of its bytes: 0 when it has any (orientation then holds), -1 when it hasn't or isn't
 * a JPEG (the fields are cleared and orientation is 1). */
int lm_exif_parse(const unsigned char *data, size_t length, lm_exif *exif);
/* The same, from the file at path. */
int lm_exif_read(const char *path, lm_exif *exif);

#endif
