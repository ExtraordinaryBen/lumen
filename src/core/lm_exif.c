#include "lm_exif.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum {
	/* A JPEG's EXIF is in an APP1 segment, whose length is 16 bits: it all lies within the first 64 KB or so of the file,
	 * after a few other segments at most. */
	READ_BYTES = 128 * 1024,
	TAG_ORIENTATION = 0x0112,
	TAG_MAKE = 0x010F,
	TAG_MODEL = 0x0110,
	TAG_DATETIME = 0x0132,
	TAG_EXIF_IFD = 0x8769,
	TAG_DATETIME_ORIGINAL = 0x9003,
	TAG_PIXEL_X = 0xA002,
	TAG_PIXEL_Y = 0xA003,
	TAG_THUMB_OFFSET = 0x0201,
	TAG_THUMB_LENGTH = 0x0202,
	TYPE_ASCII = 2,
	TYPE_SHORT = 3,
	TYPE_LONG = 4,
};

/* The TIFF block's byte order and bounds, for reading numbers safely. */
typedef struct tiff {
	const unsigned char *data;
	size_t length;
	int big;
} tiff;

static uint32_t number(const tiff *t, size_t at, int bytes)
{
	if (at > t->length || (size_t)bytes > t->length - at)
		return 0;
	uint32_t value = 0;
	for (int i = 0; i < bytes; i++)
		value |= (uint32_t)t->data[at + (size_t)(t->big ? bytes - 1 - i : i)] << (8 * i);
	return value;
}

/* An entry's text into out: ASCII, held inline when 4 bytes or fewer, else at an offset. Trailing blanks go. */
static void text_of(const tiff *t, size_t entry, char *out, size_t bytes)
{
	uint32_t count = number(t, entry + 4, 4);
	const size_t at = count <= 4 ? entry + 8 : number(t, entry + 8, 4);
	out[0] = '\0';
	if (at >= t->length)
		return;
	if (count >= bytes)
		count = (uint32_t)bytes - 1;
	size_t n = 0;
	while (n < count && at + n < t->length && t->data[at + n] != '\0')
		n++;
	memcpy(out, t->data + at, n);
	out[n] = '\0';
	while (n && (out[n - 1] == ' ' || out[n - 1] == '\r' || out[n - 1] == '\n'))
		out[--n] = '\0';
}

/* An entry's number: a SHORT or LONG held inline. */
static uint32_t value_of(const tiff *t, size_t entry)
{
	return number(t, entry + 2, 2) == TYPE_SHORT ? number(t, entry + 8, 2) : number(t, entry + 8, 4);
}

/* "2026:12:10 21:35:07" as "2026-12-10 21:35:07". */
static void taken_of(const char *exif_date, char *out, size_t bytes)
{
	size_t n = 0;
	for (; exif_date[n] && n + 1 < bytes && n < 19; n++)
		out[n] = n < 10 && exif_date[n] == ':' ? '-' : exif_date[n];
	out[n] = '\0';
	/* Not a date: "0000:00:00 00:00:00" is what some cameras write for none. */
	if (n < 10 || strncmp(out, "0000", 4) == 0)
		out[0] = '\0';
}

/* An IFD's entries: the ones wanted, and a pointer to the EXIF IFD. */
static void read_ifd(const tiff *t, size_t at, int depth, lm_exif *exif)
{
	if (depth > 2 || at + 2 > t->length)
		return;
	const uint32_t count = number(t, at, 2);
	for (uint32_t i = 0; i < count && i < 256; i++) {
		const size_t entry = at + 2 + (size_t)i * 12;
		if (entry + 12 > t->length)
			return;
		const uint32_t tag = number(t, entry, 2);
		char text[64];
		switch (tag) {
		case TAG_ORIENTATION: {
			const uint32_t value = value_of(t, entry);
			exif->orientation = value >= 1 && value <= 8 ? (int)value : 1;
			break;
		}
		case TAG_MAKE:
			text_of(t, entry, exif->make, sizeof exif->make);
			break;
		case TAG_MODEL:
			text_of(t, entry, exif->model, sizeof exif->model);
			break;
		case TAG_DATETIME:
			if (exif->taken[0] == '\0') {
				text_of(t, entry, text, sizeof text);
				taken_of(text, exif->taken, sizeof exif->taken);
			}
			break;
		case TAG_DATETIME_ORIGINAL:
			text_of(t, entry, text, sizeof text);
			taken_of(text, exif->taken, sizeof exif->taken);
			break;
		case TAG_PIXEL_X:
			exif->width = (int)value_of(t, entry);
			break;
		case TAG_PIXEL_Y:
			exif->height = (int)value_of(t, entry);
			break;
		case TAG_EXIF_IFD:
			read_ifd(t, number(t, entry + 8, 4), depth + 1, exif);
			break;
		default:
			break;
		}
	}
}

/* The second IFD's preview JPEG, after the first IFD's entries: its offset (from the TIFF block's start) and length. */
static void read_thumbnail(const tiff *t, size_t ifd0, size_t block_start, lm_exif *exif)
{
	if (ifd0 + 2 > t->length)
		return;
	const uint32_t count = number(t, ifd0, 2);
	const size_t next_at = ifd0 + 2 + (size_t)(count < 256 ? count : 256) * 12;
	const uint32_t ifd1 = number(t, next_at, 4);
	if (ifd1 == 0 || ifd1 + 2 > t->length)
		return;
	const uint32_t entries = number(t, ifd1, 2);
	uint32_t offset = 0, size = 0;
	for (uint32_t i = 0; i < entries && i < 64; i++) {
		const size_t entry = ifd1 + 2 + (size_t)i * 12;
		if (entry + 12 > t->length)
			return;
		const uint32_t tag = number(t, entry, 2);
		if (tag == TAG_THUMB_OFFSET)
			offset = value_of(t, entry);
		else if (tag == TAG_THUMB_LENGTH)
			size = value_of(t, entry);
	}
	if (offset && size > 4 && offset < t->length && size <= t->length - offset) {
		exif->thumb_offset = block_start + offset;
		exif->thumb_length = size;
	}
}

int lm_exif_parse(const unsigned char *data, size_t length, lm_exif *exif)
{
	memset(exif, 0, sizeof *exif);
	exif->orientation = 1;
	if (length < 4 || data[0] != 0xFF || data[1] != 0xD8)
		return -1;
	size_t at = 2;
	/* Segment by segment: 0xFF, a marker, a length (including its own two bytes). The EXIF is the APP1 that starts
	 * "Exif". The picture's data (SOS, 0xDA) comes after every header segment, so stop there. */
	while (at + 4 <= length) {
		if (data[at] != 0xFF) {
			at++;
			continue;
		}
		const unsigned char marker = data[at + 1];
		if (marker == 0xFF) {
			at++;
			continue;
		}
		if (marker == 0xDA || marker == 0xD9)
			break;
		if (marker == 0x01 || (marker >= 0xD0 && marker <= 0xD7)) {
			at += 2;
			continue;
		}
		const size_t size = (size_t)data[at + 2] << 8 | data[at + 3];
		if (size < 2 || at + 2 + size > length)
			break;
		if (marker == 0xE1 && size >= 2 + 6 + 8 && memcmp(data + at + 4, "Exif\0\0", 6) == 0) {
			tiff t = { data + at + 10, size - 8, 0 };
			if (memcmp(t.data, "MM", 2) == 0)
				t.big = 1;
			else if (memcmp(t.data, "II", 2) != 0)
				return -1;
			if (number(&t, 2, 2) != 42)
				return -1;
			read_ifd(&t, number(&t, 4, 4), 0, exif);
			read_thumbnail(&t, number(&t, 4, 4), (size_t)(t.data - data), exif);
			return 0;
		}
		at += 2 + size;
	}
	return -1;
}

int lm_exif_read(const char *path, lm_exif *exif)
{
	memset(exif, 0, sizeof *exif);
	exif->orientation = 1;
	FILE *file = fopen(path, "rb");
	if (file == NULL)
		return -1;
	unsigned char *bytes = malloc(READ_BYTES);
	if (bytes == NULL) {
		fclose(file);
		return -1;
	}
	const size_t got = fread(bytes, 1, READ_BYTES, file);
	fclose(file);
	const int result = lm_exif_parse(bytes, got, exif);
	free(bytes);
	return result;
}
