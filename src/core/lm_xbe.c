#include "lm_xbe.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint32_t le32(const unsigned char *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static unsigned le16(const unsigned char *p) { return (unsigned)(p[0] | p[1] << 8); }

/* The certificate's UTF-16 name (a fixed 40 units) as UTF-8. */
static void name_to_utf8(const unsigned char *p, size_t units, char *out, size_t out_bytes)
{
	size_t n = 0;
	for (size_t i = 0; i < units; i++) {
		uint32_t c = le16(p + i * 2);
		if (!c)
			break;
		if (c >= 0xD800 && c < 0xDC00 && i + 1 < units) {
			const uint32_t low = le16(p + (i + 1) * 2);
			if (low >= 0xDC00 && low < 0xE000) {
				c = 0x10000 + ((c - 0xD800) << 10) + (low - 0xDC00);
				i++;
			}
		}
		unsigned char bytes[4];
		size_t count;
		if (c < 0x80) {
			bytes[0] = (unsigned char)c;
			count = 1;
		} else if (c < 0x800) {
			bytes[0] = (unsigned char)(0xC0 | c >> 6);
			bytes[1] = (unsigned char)(0x80 | (c & 0x3F));
			count = 2;
		} else if (c < 0x10000) {
			bytes[0] = (unsigned char)(0xE0 | c >> 12);
			bytes[1] = (unsigned char)(0x80 | ((c >> 6) & 0x3F));
			bytes[2] = (unsigned char)(0x80 | (c & 0x3F));
			count = 3;
		} else {
			bytes[0] = (unsigned char)(0xF0 | c >> 18);
			bytes[1] = (unsigned char)(0x80 | ((c >> 12) & 0x3F));
			bytes[2] = (unsigned char)(0x80 | ((c >> 6) & 0x3F));
			bytes[3] = (unsigned char)(0x80 | (c & 0x3F));
			count = 4;
		}
		if (n + count + 1 > out_bytes)
			break;
		memcpy(out + n, bytes, count);
		n += count;
	}
	if (out_bytes)
		out[n] = 0;
}

/* ---- title images ---- */

typedef struct image {
	int width, height;
	unsigned char *rgba; /* straight alpha, width * height * 4 */
} image;

static void put_pixel(image *im, int x, int y, unsigned r, unsigned g, unsigned b, unsigned a)
{
	unsigned char *p = &im->rgba[((size_t)y * im->width + x) * 4];
	p[0] = (unsigned char)r;
	p[1] = (unsigned char)g;
	p[2] = (unsigned char)b;
	p[3] = (unsigned char)a;
}

static unsigned expand5(unsigned v) { return (v << 3) | (v >> 2); }
static unsigned expand6(unsigned v) { return (v << 2) | (v >> 4); }
static unsigned expand4(unsigned v) { return v * 17; }

/* The Xbox's texture swizzle: x and y bits interleaved, x in the even bits; power-of-two sizes. */
static uint32_t morton(uint32_t x, uint32_t y, int width_bits, int height_bits)
{
	uint32_t out = 0;
	int out_bit = 0;
	const int most = width_bits > height_bits ? width_bits : height_bits;
	for (int i = 0; i < most; i++) {
		if (i < width_bits)
			out |= ((x >> i) & 1u) << out_bit++;
		if (i < height_bits)
			out |= ((y >> i) & 1u) << out_bit++;
	}
	return out;
}

/* One DXT colour block as 16 RGB triples and alphas; dxt1 blocks with colour0 <= colour1 have 3 colours and a clear one. */
static void dxt_colours(const unsigned char *block, int dxt1, unsigned char rgb[16][3], unsigned char alpha[16])
{
	const unsigned c0 = le16(block), c1 = le16(block + 2);
	unsigned char pal[4][4];
	const unsigned cs[2] = { c0, c1 };
	for (int k = 0; k < 2; k++) {
		pal[k][0] = (unsigned char)expand5(cs[k] >> 11);
		pal[k][1] = (unsigned char)expand6((cs[k] >> 5) & 63);
		pal[k][2] = (unsigned char)expand5(cs[k] & 31);
		pal[k][3] = 255;
	}
	if (c0 > c1 || !dxt1) {
		for (int i = 0; i < 3; i++) {
			pal[2][i] = (unsigned char)((2 * pal[0][i] + pal[1][i]) / 3);
			pal[3][i] = (unsigned char)((pal[0][i] + 2 * pal[1][i]) / 3);
		}
		pal[2][3] = pal[3][3] = 255;
	} else {
		for (int i = 0; i < 3; i++) {
			pal[2][i] = (unsigned char)((pal[0][i] + pal[1][i]) / 2);
			pal[3][i] = 0;
		}
		pal[2][3] = 255;
		pal[3][3] = 0;
	}
	const uint32_t bits = le32(block + 4);
	for (int i = 0; i < 16; i++) {
		const int idx = (bits >> (2 * i)) & 3;
		rgb[i][0] = pal[idx][0];
		rgb[i][1] = pal[idx][1];
		rgb[i][2] = pal[idx][2];
		alpha[i] = pal[idx][3];
	}
}

static int decode_dxt(const unsigned char *data, size_t size, int format, image *im)
{
	const int dxt1 = format == 0x0C;
	const size_t block_bytes = dxt1 ? 8 : 16;
	const int bw = (im->width + 3) / 4, bh = (im->height + 3) / 4;
	if (size < (size_t)bw * bh * block_bytes)
		return -1;
	for (int by = 0; by < bh; by++) {
		for (int bx = 0; bx < bw; bx++) {
			const unsigned char *block = data + ((size_t)by * bw + bx) * block_bytes;
			unsigned char rgb[16][3], alpha[16];
			dxt_colours(dxt1 ? block : block + 8, dxt1, rgb, alpha);
			if (format == 0x0E) { /* DXT3: 4 bits of alpha each */
				for (int i = 0; i < 16; i++)
					alpha[i] = (unsigned char)expand4((block[i / 2] >> ((i & 1) * 4)) & 15);
			} else if (format == 0x0F) { /* DXT5: two end values and 3-bit indices */
				const unsigned a0 = block[0], a1 = block[1];
				unsigned char pal[8] = { (unsigned char)a0, (unsigned char)a1 };
				for (int i = 1; i <= (a0 > a1 ? 6 : 4); i++)
					pal[i + 1] = (unsigned char)(a0 > a1 ? ((7 - i) * a0 + i * a1) / 7 : ((5 - i) * a0 + i * a1) / 5);
				if (a0 <= a1) {
					pal[6] = 0;
					pal[7] = 255;
				}
				uint64_t bits = 0;
				for (int i = 0; i < 6; i++)
					bits |= (uint64_t)block[2 + i] << (8 * i);
				for (int i = 0; i < 16; i++)
					alpha[i] = pal[(bits >> (3 * i)) & 7];
			}
			for (int i = 0; i < 16; i++) {
				const int x = bx * 4 + (i & 3), y = by * 4 + (i >> 2);
				if (x < im->width && y < im->height)
					put_pixel(im, x, y, rgb[i][0], rgb[i][1], rgb[i][2], alpha[i]);
			}
		}
	}
	return 0;
}

/* An uncompressed 24- or 32-bit BMP, which some tools put in $$XTIMAGE in place of an XPR. */
static int decode_bmp(const unsigned char *data, size_t size, image *im)
{
	if (size < 54)
		return -1;
	const uint32_t offset = le32(data + 10);
	const int32_t width = (int32_t)le32(data + 18);
	int32_t height = (int32_t)le32(data + 22);
	const unsigned bpp = le16(data + 28);
	const int top_down = height < 0;
	if (top_down)
		height = -height;
	if (width <= 0 || height <= 0 || width > 1024 || height > 1024 || (bpp != 24 && bpp != 32) || le32(data + 30) != 0)
		return -1;
	const size_t row_bytes = (((size_t)width * bpp / 8) + 3) & ~(size_t)3;
	if ((uint64_t)offset + row_bytes * (size_t)height > size)
		return -1;
	im->width = width;
	im->height = height;
	im->rgba = calloc((size_t)width * height, 4);
	if (!im->rgba)
		return -1;
	for (int y = 0; y < height; y++) {
		const unsigned char *row = data + offset + row_bytes * (size_t)(top_down ? y : height - 1 - y);
		for (int x = 0; x < width; x++) {
			const unsigned char *p = row + (size_t)x * (bpp / 8);
			put_pixel(im, x, y, p[2], p[1], p[0], bpp == 32 ? p[3] : 255);
		}
	}
	return 0;
}

/* An XPR0 title image: 'XPR0', the file's size, the pixel data's offset; then a D3D resource: Common, Data, Lock, Format, Size. */
static int decode_xpr(const unsigned char *data, size_t size, image *im)
{
	if (size < 0x20 || memcmp(data, "XPR0", 4) != 0)
		return -1;
	const uint32_t data_offset = le32(data + 8);
	const uint32_t format_word = le32(data + 0x18);
	const int format = (int)((format_word >> 8) & 0xFF);
	const int width_bits = (int)((format_word >> 20) & 0xF), height_bits = (int)((format_word >> 24) & 0xF);
	if (width_bits > 10 || height_bits > 10 || data_offset > size)
		return -1;
	im->width = 1 << width_bits;
	im->height = 1 << height_bits;
	im->rgba = calloc((size_t)im->width * im->height, 4);
	if (!im->rgba)
		return -1;
	const unsigned char *pixels = data + data_offset;
	const size_t available = size - data_offset;

	if (format == 0x0C || format == 0x0E || format == 0x0F)
		return decode_dxt(pixels, available, format, im);

	int bytes = 0, swizzled = 1;
	switch (format) {
	case 0x02: case 0x04: case 0x05: bytes = 2; break;
	case 0x06: case 0x07: bytes = 4; break;
	case 0x11: bytes = 2; swizzled = 0; break;
	case 0x12: case 0x1E: bytes = 4; swizzled = 0; break;
	default: return -1;
	}
	if (available < (size_t)im->width * im->height * (size_t)bytes)
		return -1;
	for (int y = 0; y < im->height; y++) {
		for (int x = 0; x < im->width; x++) {
			const size_t texel = swizzled ? morton((uint32_t)x, (uint32_t)y, width_bits, height_bits) : (size_t)y * im->width + x;
			const unsigned char *p = pixels + texel * (size_t)bytes;
			if (bytes == 4) { /* memory order B, G, R, A */
				put_pixel(im, x, y, p[2], p[1], p[0], format == 0x07 || format == 0x1E ? 255 : p[3]);
			} else {
				const unsigned v = le16(p);
				if (format == 0x05 || format == 0x11)
					put_pixel(im, x, y, expand5(v >> 11), expand6((v >> 5) & 63), expand5(v & 31), 255);
				else if (format == 0x02)
					put_pixel(im, x, y, expand5((v >> 10) & 31), expand5((v >> 5) & 31), expand5(v & 31), v & 0x8000 ? 255 : 0);
				else
					put_pixel(im, x, y, expand4((v >> 8) & 15), expand4((v >> 4) & 15), expand4(v & 15), expand4(v >> 12));
			}
		}
	}
	return 0;
}

unsigned char *lm_xbe_image_to_tga(const unsigned char *data, size_t size, size_t *tga_bytes)
{
	image im = { 0, 0, NULL };
	const int ok = size >= 2 && data[0] == 'B' && data[1] == 'M' ? decode_bmp(data, size, &im) : decode_xpr(data, size, &im);
	if (ok != 0 || !im.rgba) {
		free(im.rgba);
		return NULL;
	}
	const size_t pixel_bytes = (size_t)im.width * im.height * 4;
	unsigned char *tga = calloc(1, 18 + pixel_bytes);
	if (!tga) {
		free(im.rgba);
		return NULL;
	}
	tga[2] = 2; /* uncompressed true colour */
	tga[12] = (unsigned char)im.width;
	tga[13] = (unsigned char)(im.width >> 8);
	tga[14] = (unsigned char)im.height;
	tga[15] = (unsigned char)(im.height >> 8);
	tga[16] = 32;
	tga[17] = 8 | 0x20; /* 8 alpha bits, rows top to bottom */
	for (size_t i = 0; i < pixel_bytes; i += 4) {
		tga[18 + i] = im.rgba[i + 2];
		tga[18 + i + 1] = im.rgba[i + 1];
		tga[18 + i + 2] = im.rgba[i];
		tga[18 + i + 3] = im.rgba[i + 3];
	}
	free(im.rgba);
	*tga_bytes = 18 + pixel_bytes;
	return tga;
}

/* ---- the executable ---- */

static int read_at(FILE *f, uint64_t offset, void *out, size_t size)
{
	return fseek(f, (long)offset, SEEK_SET) == 0 && fread(out, 1, size, f) == size ? 0 : -1;
}

static void fail(char *error, size_t error_bytes, const char *why)
{
	if (error_bytes)
		snprintf(error, error_bytes, "%s", why);
}

int lm_xbe_read(const char *path, lm_xbe_info *info, char *error, size_t error_bytes)
{
	memset(info, 0, sizeof *info);
	FILE *f = fopen(path, "rb");
	if (!f) {
		fail(error, error_bytes, "can't be opened");
		return -1;
	}
	int result = -1;
	unsigned char *head = NULL;
	unsigned char first[0x180];
	if (read_at(f, 0, first, sizeof first) != 0 || memcmp(first, "XBEH", 4) != 0) {
		fail(error, error_bytes, "not an XBE");
		goto done;
	}
	const uint32_t base = le32(first + 0x104), headers_size = le32(first + 0x108), cert_addr = le32(first + 0x118);
	const uint32_t section_count = le32(first + 0x11C), sections_addr = le32(first + 0x120);
	if (headers_size < 0x180 || headers_size > 0x10000 || cert_addr < base || sections_addr < base || section_count > 64) {
		fail(error, error_bytes, "an XBE with an odd header");
		goto done;
	}
	head = malloc(headers_size);
	if (!head || read_at(f, 0, head, headers_size) != 0) {
		fail(error, error_bytes, "its header can't be read");
		goto done;
	}
	const uint32_t cert = cert_addr - base;
	if ((uint64_t)cert + 0xB0 > headers_size) {
		fail(error, error_bytes, "its certificate is out of range");
		goto done;
	}
	info->title_id = le32(head + cert + 0x08);
	info->region = le32(head + cert + 0xA0);
	name_to_utf8(head + cert + 0x0C, 40, info->name, sizeof info->name);
	result = 0;

	/* The title image: a section named $$XTIMAGE. A failure here leaves the game without an icon, not out of the library. */
	const uint32_t sections = sections_addr - base;
	for (uint32_t i = 0; i < section_count; i++) {
		const uint32_t at = sections + i * 0x38;
		if ((uint64_t)at + 0x38 > headers_size)
			break;
		const uint32_t raw_addr = le32(head + at + 0x0C), raw_size = le32(head + at + 0x10), name_addr = le32(head + at + 0x14);
		if (name_addr < base || (uint64_t)(name_addr - base) + 10 > headers_size ||
			strncmp((const char *)head + (name_addr - base), "$$XTIMAGE", 10) != 0)
			continue;
		if (raw_size && raw_size <= 256 * 1024) {
			unsigned char *xpr = malloc(raw_size);
			if (xpr && read_at(f, raw_addr, xpr, raw_size) == 0)
				info->icon = lm_xbe_image_to_tga(xpr, raw_size, &info->icon_bytes);
			free(xpr);
		}
		break;
	}
done:
	free(head);
	fclose(f);
	return result;
}

void lm_xbe_info_free(lm_xbe_info *info)
{
	free(info->icon);
	info->icon = NULL;
	info->icon_bytes = 0;
}
