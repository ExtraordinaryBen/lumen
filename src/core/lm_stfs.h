#ifndef LM_STFS_H
#define LM_STFS_H

#include <stddef.h>
#include <stdint.h>

/* What a content package's header says about it: the CON, LIVE or PIRS header that Games on Demand, arcade and
 * original Xbox titles are stored in (Free60's STFS page; xenia:src/xenia/vfs/devices/stfs_xbox.h). The header is
 * never encrypted, so every package gives its title ID, type and display name; its thumbnail when it has one. */

enum {
	LM_STFS_NAME_BYTES = 96,
	/* Content types, at 0x344. */
	LM_CONTENT_GOD = 0x00007000,
	LM_CONTENT_XBOX = 0x00005000,
	LM_CONTENT_ARCADE = 0x000D0000,
};

typedef struct lm_stfs_info {
	uint32_t content_type;
	uint32_t title_id;
	uint32_t media_id;
	/* Packed as in a .xex (lm_xex.h). */
	uint32_t version;
	uint8_t disc_number;
	uint8_t disc_count;
	/* The display name in English, else the title's name, as UTF-8; empty when the header has neither. */
	char name[LM_STFS_NAME_BYTES];
	/* The title's thumbnail, else the package's, a PNG, malloc'd; NULL when there's none. */
	unsigned char *icon;
	size_t icon_bytes;
} lm_stfs_info;

/* Reads path's header into info: 0 when it's a package, -1 otherwise with why in error. Free info with
 * lm_stfs_info_free either way. */
int lm_stfs_read(const char *path, lm_stfs_info *info, char *error, size_t error_bytes);
void lm_stfs_info_free(lm_stfs_info *info);
/* Whether a content type is one Lumen lists as a game. */
int lm_stfs_is_game(uint32_t content_type);

#endif
