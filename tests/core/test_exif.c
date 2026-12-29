#include <stdio.h>
#include <string.h>

#include "lm_exif.h"

static int failures;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)

static void put16(unsigned char *p, int big, unsigned v) {
	if (big) { p[0] = (unsigned char)(v >> 8); p[1] = (unsigned char)v; }
	else { p[0] = (unsigned char)v; p[1] = (unsigned char)(v >> 8); }
}
static void put32(unsigned char *p, int big, unsigned long v) {
	if (big) { p[0] = (unsigned char)(v >> 24); p[1] = (unsigned char)(v >> 16); p[2] = (unsigned char)(v >> 8); p[3] = (unsigned char)v; }
	else { p[0] = (unsigned char)v; p[1] = (unsigned char)(v >> 8); p[2] = (unsigned char)(v >> 16); p[3] = (unsigned char)(v >> 24); }
}

static void put_value16(unsigned char *p, int big, unsigned v)
{
	/* Inline SHORT value occupies first 2 bytes of the 4-byte value field. */
	if (big) { p[0] = (unsigned char)(v >> 8); p[1] = (unsigned char)v; p[2] = 0; p[3] = 0; }
	else { p[0] = (unsigned char)v; p[1] = (unsigned char)(v >> 8); p[2] = 0; p[3] = 0; }
}

static size_t make_jpeg(unsigned char *out, int big, unsigned orientation, const char *make, const char *model,
	const char *taken)
{
	size_t n = 0;
	unsigned char *tiff;
	unsigned char *ifd;
	size_t make_off, taken_off, exif_ifd_off, exif_ifd, dt_orig_off;
	out[n++] = 0xFF; out[n++] = 0xD8;
	out[n++] = 0xFF; out[n++] = 0xE1;
	n += 2;
	out[n++] = 'E'; out[n++] = 'x'; out[n++] = 'i'; out[n++] = 'f'; out[n++] = 0; out[n++] = 0;
	tiff = out + n;
	if (big) { tiff[0] = 'M'; tiff[1] = 'M'; } else { tiff[0] = 'I'; tiff[1] = 'I'; }
	put16(tiff + 2, big, 42);
	put32(tiff + 4, big, 8);
	ifd = tiff + 8;
	put16(ifd, big, 5);
	/* Orientation: SHORT, count 1, inline in 4-byte value field */
	put16(ifd + 2 + 0*12 + 0, big, 0x0112); put16(ifd + 2 + 0*12 + 2, big, 3); put32(ifd + 2 + 0*12 + 4, big, 1); put_value16(ifd + 2 + 0*12 + 8, big, orientation);
	/* Make: ASCII, offset (value > 4 bytes) */
	make_off = 8 + 2 + 5*12 + 4;
	put16(ifd + 2 + 1*12 + 0, big, 0x010F); put16(ifd + 2 + 1*12 + 2, big, 2); put32(ifd + 2 + 1*12 + 4, big, (unsigned long)strlen(make) + 1);
	put32(ifd + 2 + 1*12 + 8, big, (unsigned long)make_off);
	/* Model: ASCII, inline when <=4 bytes */
	put16(ifd + 2 + 2*12 + 0, big, 0x0110); put16(ifd + 2 + 2*12 + 2, big, 2); put32(ifd + 2 + 2*12 + 4, big, (unsigned long)strlen(model) + 1);
	memcpy(ifd + 2 + 2*12 + 8, model, strlen(model) + 1);
	/* DateTime: ASCII, offset */
	taken_off = make_off + strlen(make) + 1;
	put16(ifd + 2 + 3*12 + 0, big, 0x0132); put16(ifd + 2 + 3*12 + 2, big, 2); put32(ifd + 2 + 3*12 + 4, big, (unsigned long)strlen(taken) + 1);
	put32(ifd + 2 + 3*12 + 8, big, (unsigned long)taken_off);
	/* ExifIFD pointer */
	exif_ifd_off = taken_off + strlen(taken) + 1;
	put16(ifd + 2 + 4*12 + 0, big, 0x8769); put16(ifd + 2 + 4*12 + 2, big, 4); put32(ifd + 2 + 4*12 + 4, big, 1);
	put32(ifd + 2 + 4*12 + 8, big, (unsigned long)exif_ifd_off);
	put32(ifd + 2 + 5*12, big, 0);
	exif_ifd = exif_ifd_off;
	put16(tiff + exif_ifd, big, 1);
	dt_orig_off = exif_ifd_off + 2 + 12 + 4;
	put16(tiff + exif_ifd + 2, big, 0x9003); put16(tiff + exif_ifd + 4, big, 2); put32(tiff + exif_ifd + 6, big, 20);
	put32(tiff + exif_ifd + 10, big, (unsigned long)dt_orig_off);
	put32(tiff + exif_ifd + 2 + 12, big, 0);
	memcpy(tiff + make_off, make, strlen(make) + 1);
	memcpy(tiff + taken_off, taken, strlen(taken) + 1);
	memcpy(tiff + dt_orig_off, "2026:12:10 21:35:07", 20);
	n = (size_t)((tiff + dt_orig_off + 20) - out);
	out[4] = (unsigned char)((n - 4) >> 8);
	out[5] = (unsigned char)(n - 4);
	out[n++] = 0xFF; out[n++] = 0xD9;
	return n;
}

int main(void)
{
	unsigned char jpeg[512] = { 0 };
	lm_exif exif;
	size_t n;

	n = make_jpeg(jpeg, 1, 6, "Canon", "EOS", "2025:01:02 03:04:05");
	CHECK(lm_exif_parse(jpeg, n, &exif) == 0);
	CHECK(exif.orientation == 6);
	CHECK(strcmp(exif.make, "Canon") == 0);
	CHECK(strcmp(exif.model, "EOS") == 0);
	/* When it was taken (DateTimeOriginal), not when it was changed (DateTime). */
	CHECK(strcmp(exif.taken, "2026-12-10 21:35:07") == 0);

	n = make_jpeg(jpeg, 0, 3, "Nikon", "D", "2024:06:07 08:09:10");
	CHECK(lm_exif_parse(jpeg, n, &exif) == 0);
	CHECK(exif.orientation == 3);
	CHECK(strcmp(exif.make, "Nikon") == 0);

	CHECK(lm_exif_parse((const unsigned char *)"notjpeg", 7, &exif) == -1);
	CHECK(exif.orientation == 1);
	CHECK(exif.taken[0] == '\0');

	printf(failures ? "%d FAILED\n" : "all exif tests passed\n", failures);
	return failures != 0;
}
