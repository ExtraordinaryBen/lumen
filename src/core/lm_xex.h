#ifndef LM_XEX_H
#define LM_XEX_H

#include <stddef.h>
#include <stdint.h>

/* What a game's .xex says about it, from its XEX2 headers: the title ID, media ID, version and disc from the
 * execution info, which is never encrypted; and, when the image is readable (not encrypted, and stored plainly or
 * with basic compression), the title's name and icon from the XDBF database in the resource named after the title
 * ID. Retail games are usually encrypted, so most give their IDs but not their names. */

enum {
	LM_XEX_NAME_BYTES = 96,
	/* The largest icon kept, and the largest XDBF database read for it. */
	LM_XEX_ICON_MAX = 256 * 1024,
};

typedef struct lm_xex_info {
	uint32_t title_id;
	uint32_t media_id;
	/* Packed as the console packs them: major 4 bits, minor 4, build 16, qfe 8. */
	uint32_t version;
	uint32_t base_version;
	uint8_t disc_number;
	uint8_t disc_count;
	/* As the file format header says: 0 none, 1 encrypted; 0 none, 1 basic, 2 LZX, 3 delta. */
	uint16_t encryption;
	uint16_t compression;
	/* From the XDBF database; empty when it couldn't be read. */
	char name[LM_XEX_NAME_BYTES];
	/* The title's icon, a PNG, malloc'd; NULL when there's none or it couldn't be read. */
	unsigned char *icon;
	size_t icon_bytes;
} lm_xex_info;

/* Reads path's headers into info. 0 when it's an XEX2 with execution info; then the name and icon are filled when
 * they could be read. -1 otherwise, with why in error. Free info with lm_xex_info_free either way. */
int lm_xex_read(const char *path, lm_xex_info *info, char *error, size_t error_bytes);
void lm_xex_info_free(lm_xex_info *info);
/* "1.0.4.0" from a packed version. */
void lm_xex_version_text(uint32_t version, char *out, size_t out_bytes);

#endif
