#ifndef LM_XBE_H
#define LM_XBE_H

#include <stddef.h>
#include <stdint.h>

/* What the library needs from an original Xbox executable: the title's name and ID from its certificate, and the title
 * image (the section $$XTIMAGE: an XPR texture, or a BMP as some tools store one) as an uncompressed 32-bit TGA, which
 * stb_image reads, so it can go in lumen.db's icons as the .xex's PNG does. */
typedef struct lm_xbe_info {
	uint32_t title_id;
	uint32_t region;
	/* UTF-8; empty when the certificate has no name. */
	char name[96];
	/* malloc'd; NULL, with icon_bytes 0, when there is no title image or it's in a format not read. */
	unsigned char *icon;
	size_t icon_bytes;
} lm_xbe_info;

/* 0 when path is an XBE; else -1 with why in error. */
int lm_xbe_read(const char *path, lm_xbe_info *info, char *error, size_t error_bytes);
void lm_xbe_info_free(lm_xbe_info *info);

/* Reads a title image from bytes already in memory (lm_xbe_read's second half, exposed for tests): the TGA's bytes, or
 * NULL. */
unsigned char *lm_xbe_image_to_tga(const unsigned char *data, size_t size, size_t *tga_bytes);

#endif
