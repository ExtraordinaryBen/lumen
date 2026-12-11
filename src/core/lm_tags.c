#include "lm_tags.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

enum {
	/* The most of a text frame or comment read: titles are short, and a longer one is cut. */
	MAX_TEXT = 1024,
	/* The most of a tag read into memory when it has to be (an ID3v2 tag with unsynchronisation, an Ogg comment packet,
	 * which may hold a picture as base64). */
	MAX_TAG = 1 << 20,
};

/* Text */

static void put_utf8(char *out, size_t bytes, size_t *n, uint32_t c)
{
	char buf[4];
	size_t len;
	if (c < 0x80) {
		buf[0] = (char)c;
		len = 1;
	} else if (c < 0x800) {
		buf[0] = (char)(0xC0 | (c >> 6));
		buf[1] = (char)(0x80 | (c & 0x3F));
		len = 2;
	} else if (c < 0x10000) {
		buf[0] = (char)(0xE0 | (c >> 12));
		buf[1] = (char)(0x80 | ((c >> 6) & 0x3F));
		buf[2] = (char)(0x80 | (c & 0x3F));
		len = 3;
	} else {
		buf[0] = (char)(0xF0 | (c >> 18));
		buf[1] = (char)(0x80 | ((c >> 12) & 0x3F));
		buf[2] = (char)(0x80 | ((c >> 6) & 0x3F));
		buf[3] = (char)(0x80 | (c & 0x3F));
		len = 4;
	}
	if (*n + len < bytes) {
		memcpy(out + *n, buf, len);
		*n += len;
	}
}

/* ID3's text, in its encoding (0 ISO-8859-1, 1 UTF-16 with a byte order mark, 2 UTF-16 big-endian, 3 UTF-8), as UTF-8
 * up to its first terminator; how many bytes it took, the terminator included. */
static size_t id3_text(int encoding, const unsigned char *p, size_t length, char *out, size_t bytes)
{
	size_t n = 0, i = 0;
	if (encoding == 1 || encoding == 2) {
		int big = encoding == 2;
		if (length >= 2 && ((p[0] == 0xFF && p[1] == 0xFE) || (p[0] == 0xFE && p[1] == 0xFF))) {
			big = p[0] == 0xFE;
			i = 2;
		}
		for (; i + 1 < length; i += 2) {
			uint32_t c = big ? (uint32_t)(p[i] << 8 | p[i + 1]) : (uint32_t)(p[i + 1] << 8 | p[i]);
			if (c == 0) {
				i += 2;
				break;
			}
			if (c >= 0xD800 && c < 0xDC00 && i + 3 < length) {
				const uint32_t low = big ? (uint32_t)(p[i + 2] << 8 | p[i + 3]) : (uint32_t)(p[i + 3] << 8 | p[i + 2]);
				if (low >= 0xDC00 && low < 0xE000) {
					c = 0x10000 + ((c - 0xD800) << 10) + (low - 0xDC00);
					i += 2;
				}
			}
			put_utf8(out, bytes, &n, c);
		}
	} else {
		for (; i < length; i++) {
			if (p[i] == 0) {
				i++;
				break;
			}
			if (encoding == 3 || p[i] < 0x80) {
				if (n + 1 < bytes)
					out[n++] = (char)p[i];
			} else {
				put_utf8(out, bytes, &n, p[i]);
			}
		}
	}
	if (bytes)
		out[n] = '\0';
	return i;
}

/* Spaces off both ends. */
static void trim(char *text)
{
	size_t length = strlen(text);
	while (length && (text[length - 1] == ' ' || text[length - 1] == '\t'))
		text[--length] = '\0';
	size_t start = 0;
	while (text[start] == ' ')
		start++;
	if (start)
		memmove(text, text + start, length - start + 1);
}

/* "3" or "3/12" as 3; 0 for anything else. */
static int number_of(const char *text)
{
	const int n = atoi(text);
	return n > 0 && n < 10000 ? n : 0;
}

/* Into a field only when it's empty: the first a file gives is kept. */
static void set_field(char *field, const char *value)
{
	if (field[0] == '\0' && value[0]) {
		snprintf(field, LM_TAG_BYTES, "%s", value);
		trim(field);
	}
}

static uint32_t be32(const unsigned char *p)
{
	return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

static uint32_t le32(const unsigned char *p)
{
	return (uint32_t)p[3] << 24 | (uint32_t)p[2] << 16 | (uint32_t)p[1] << 8 | p[0];
}

static uint32_t syncsafe(const unsigned char *p)
{
	return (uint32_t)(p[0] & 0x7F) << 21 | (uint32_t)(p[1] & 0x7F) << 14 | (uint32_t)(p[2] & 0x7F) << 7 | (p[3] & 0x7F);
}

/* Whether text has word in it, any case. */
static int has_word(const char *text, const char *word)
{
	const size_t length = strlen(word);
	for (; *text; text++)
		if (strncasecmp(text, word, length) == 0)
			return 1;
	return 0;
}

/* A picture's type, from its MIME type ("image/jpeg") or ID3v2.2's format ("JPG"): 0 when it isn't one shown. */
static int picture_ext(const char *type, char ext[8])
{
	if (has_word(type, "png")) {
		snprintf(ext, 8, ".png");
		return 1;
	}
	if (has_word(type, "jpeg") || has_word(type, "jpg") || type[0] == '\0') {
		snprintf(ext, 8, ".jpg");
		return 1;
	}
	return 0;
}

/* Vorbis comments: FLAC's and Ogg Vorbis's */

static void vorbis_comment(lm_tags *tags, const char *comment, size_t length)
{
	const char *equals = memchr(comment, '=', length);
	if (equals == NULL)
		return;
	char key[32], value[MAX_TEXT];
	const size_t key_length = (size_t)(equals - comment);
	if (key_length == 0 || key_length >= sizeof key)
		return;
	memcpy(key, comment, key_length);
	key[key_length] = '\0';
	const size_t value_length = length - key_length - 1 < sizeof value - 1 ? length - key_length - 1 : sizeof value - 1;
	memcpy(value, equals + 1, value_length);
	value[value_length] = '\0';
	if (strcasecmp(key, "TITLE") == 0)
		set_field(tags->title, value);
	else if (strcasecmp(key, "ARTIST") == 0)
		set_field(tags->artist, value);
	else if (strcasecmp(key, "ALBUM") == 0)
		set_field(tags->album, value);
	else if (strcasecmp(key, "ALBUMARTIST") == 0 || strcasecmp(key, "ALBUM ARTIST") == 0)
		set_field(tags->album_artist, value);
	else if (strcasecmp(key, "TRACKNUMBER") == 0 && !tags->track)
		tags->track = number_of(value);
	else if (strcasecmp(key, "DISCNUMBER") == 0 && !tags->disc)
		tags->disc = number_of(value);
}

/* The comments block, little-endian: a vendor string, then a count of "KEY=value" strings. */
static void vorbis_comments(lm_tags *tags, const unsigned char *p, size_t length)
{
	if (length < 8)
		return;
	const uint32_t vendor = le32(p);
	if (vendor > length - 8)
		return;
	size_t at = 4 + vendor;
	const uint32_t count = le32(p + at);
	at += 4;
	for (uint32_t i = 0; i < count && at + 4 <= length; i++) {
		const uint32_t size = le32(p + at);
		at += 4;
		if (size > length - at)
			return;
		vorbis_comment(tags, (const char *)p + at, size);
		at += size;
	}
}

/* ID3v2 */

/* A frame's contents (after its header, its flags dealt with), by its id: four letters, or ID3v2.2's three. offset is
 * where its contents are in the file, for a picture's bytes; 0 when they were changed reading them. */
static void id3_frame(lm_tags *tags, const char *id, const unsigned char *data, size_t length, uint64_t offset,
	int frame_length)
{
	char text[MAX_TEXT];
	if (length == 0)
		return;
	const int short_ids = strlen(id) == 3;
	const int is_text = id[0] == 'T';
	if (is_text) {
		id3_text(data[0], data + 1, length - 1, text, sizeof text);
		if (strcmp(id, short_ids ? "TT2" : "TIT2") == 0)
			set_field(tags->title, text);
		else if (strcmp(id, short_ids ? "TP1" : "TPE1") == 0)
			set_field(tags->artist, text);
		else if (strcmp(id, short_ids ? "TAL" : "TALB") == 0)
			set_field(tags->album, text);
		else if (strcmp(id, short_ids ? "TP2" : "TPE2") == 0)
			set_field(tags->album_artist, text);
		else if (strcmp(id, short_ids ? "TRK" : "TRCK") == 0 && !tags->track)
			tags->track = number_of(text);
		else if (strcmp(id, short_ids ? "TPA" : "TPOS") == 0 && !tags->disc)
			tags->disc = number_of(text);
		return;
	}
	if (offset == 0 || strcmp(id, short_ids ? "PIC" : "APIC") != 0)
		return;
	/* APIC: encoding, MIME type (ISO-8859-1, ended by a zero), picture type, description, data. PIC has a three-letter
	 * format in place of the MIME type. */
	const int encoding = data[0];
	size_t at = 1;
	char mime[64];
	if (short_ids) {
		if (length < 5)
			return;
		snprintf(mime, sizeof mime, "%.3s", (const char *)data + 1);
		at = 4;
	} else {
		at += id3_text(0, data + 1, length - 1, mime, sizeof mime);
	}
	if (at >= length)
		return;
	const int type = data[at++];
	char description[LM_TAG_BYTES];
	at += id3_text(encoding, data + at, length - at, description, sizeof description);
	char ext[8];
	if (at >= (size_t)frame_length || !picture_ext(mime, ext))
		return;
	/* The front cover over any other; else the first. */
	if (tags->picture_bytes && type != 3)
		return;
	tags->picture_offset = offset + at;
	tags->picture_bytes = (uint32_t)((size_t)frame_length - at);
	memcpy(tags->picture_ext, ext, sizeof ext);
}

/* Bytes unsynchronised (each 0xFF 0x00 back to 0xFF), in place; the new length. */
static size_t unsync(unsigned char *p, size_t length)
{
	size_t out = 0;
	for (size_t i = 0; i < length; i++) {
		p[out++] = p[i];
		if (p[i] == 0xFF && i + 1 < length && p[i + 1] == 0x00)
			i++;
	}
	return out;
}

/* The tag at the file's start, after its 10-byte header: frame by frame, reading only the first MAX_TEXT bytes of each
 * (a picture's frame is skipped past, where its bytes are noted); a tag unsynchronised as a whole is read into memory. */
static int read_id3v2(FILE *file, lm_tags *tags, uint64_t *end)
{
	unsigned char header[10];
	if (fread(header, 1, 10, file) != 10 || memcmp(header, "ID3", 3) != 0)
		return -1;
	const int version = header[3];
	const int flags = header[5];
	const uint32_t size = syncsafe(header + 6);
	*end = 10 + (uint64_t)size + ((flags & 0x10) ? 10 : 0);
	if (version < 2 || version > 4)
		return -1;
	unsigned char *whole = NULL;
	size_t whole_length = 0;
	if (flags & 0x80) {
		if (size > MAX_TAG || (whole = malloc(size ? size : 1)) == NULL)
			return -1;
		whole_length = fread(whole, 1, size, file);
		if (version < 4)
			whole_length = unsync(whole, whole_length);
	}
	uint64_t at = 10;
	size_t mem = 0;
	/* The extended header, which says nothing wanted here. */
	if ((flags & 0x40) && version >= 3) {
		unsigned char ext[4];
		if (whole && whole_length >= 4)
			memcpy(ext, whole, 4);
		else if (!whole && fread(ext, 1, 4, file) != 4)
			return -1;
		const uint32_t ext_size = version == 4 ? syncsafe(ext) : be32(ext) + 4;
		at += ext_size;
		mem += ext_size;
		if (!whole)
			fseek(file, (long)at, SEEK_SET);
	}
	const size_t header_length = version == 2 ? 6 : 10;
	unsigned char data[MAX_TEXT];
	while (at + header_length <= 10 + (uint64_t)size) {
		unsigned char fh[10];
		if (whole) {
			if (mem + header_length > whole_length)
				break;
			memcpy(fh, whole + mem, header_length);
		} else if (fread(fh, 1, header_length, file) != header_length) {
			break;
		}
		if (fh[0] == 0)
			break;
		char id[5];
		uint32_t frame_length;
		int frame_flags = 0;
		if (version == 2) {
			memcpy(id, fh, 3);
			id[3] = '\0';
			frame_length = (uint32_t)fh[3] << 16 | (uint32_t)fh[4] << 8 | fh[5];
		} else {
			memcpy(id, fh, 4);
			id[4] = '\0';
			frame_length = version == 4 ? syncsafe(fh + 4) : be32(fh + 4);
			frame_flags = fh[9];
		}
		at += header_length;
		mem += header_length;
		if (frame_length == 0 || at + frame_length > 10 + (uint64_t)size)
			break;
		/* Compressed or encrypted: left out. Grouped (2.3) or with a length before it (2.4): those bytes passed. */
		const int skip = version == 3 ? (frame_flags & 0xC0) != 0 : version == 4 ? (frame_flags & 0x0C) != 0 : 0;
		size_t before = 0;
		if (version == 3 && (frame_flags & 0x20))
			before = 1;
		if (version == 4)
			before = ((frame_flags & 0x40) ? 1 : 0) + ((frame_flags & 0x01) ? 4 : 0);
		const int frame_unsync = version == 4 && (frame_flags & 0x02);
		if (!skip && frame_length > before && (id[0] == 'T' || strcmp(id, "APIC") == 0 || strcmp(id, "PIC") == 0)) {
			const size_t want = frame_length - before < sizeof data ? frame_length - before : sizeof data;
			size_t got;
			if (whole) {
				got = mem + before + want <= whole_length ? want : 0;
				if (got)
					memcpy(data, whole + mem + before, got);
			} else {
				fseek(file, (long)(at + before), SEEK_SET);
				got = fread(data, 1, want, file);
			}
			if (frame_unsync)
				got = unsync(data, got);
			/* A picture's bytes are where the file has them only when nothing was changed reading them. */
			const uint64_t offset = whole || frame_unsync ? 0 : at + before;
			id3_frame(tags, id, data, got, offset, (int)(frame_length - before));
		}
		at += frame_length;
		mem += frame_length;
		if (!whole)
			fseek(file, (long)at, SEEK_SET);
	}
	free(whole);
	return 0;
}

/* The 128 bytes at the file's end: "TAG", then title, artist and album, 30 bytes each, in ISO-8859-1; a track number
 * in the comment's last byte when the one before it is zero. Only what ID3v2 didn't give. */
static void read_id3v1(FILE *file, lm_tags *tags)
{
	unsigned char t[128];
	char text[64];
	if (fseek(file, -128, SEEK_END) != 0 || fread(t, 1, 128, file) != 128 || memcmp(t, "TAG", 3) != 0)
		return;
	const struct {
		size_t at;
		char *field;
	} fields[] = { { 3, tags->title }, { 33, tags->artist }, { 63, tags->album } };
	for (size_t i = 0; i < sizeof fields / sizeof fields[0]; i++) {
		unsigned char part[31];
		memcpy(part, t + fields[i].at, 30);
		part[30] = 0;
		id3_text(0, part, 31, text, sizeof text);
		set_field(fields[i].field, text);
	}
	if (t[125] == 0 && t[126] && !tags->track)
		tags->track = t[126];
}

/* FLAC */

/* Its metadata blocks after "fLaC": the comments (4) and a picture (6), whose bytes are noted. */
static void read_flac(FILE *file, lm_tags *tags)
{
	unsigned char head[4];
	for (int last = 0; !last && fread(head, 1, 4, file) == 4;) {
		last = head[0] & 0x80;
		const int type = head[0] & 0x7F;
		const uint32_t length = (uint32_t)head[1] << 16 | (uint32_t)head[2] << 8 | head[3];
		const long start = ftell(file);
		if (type == 4 && length <= MAX_TAG) {
			unsigned char *block = malloc(length ? length : 1);
			if (block && fread(block, 1, length, file) == length)
				vorbis_comments(tags, block, length);
			free(block);
		} else if (type == 6 && length >= 32) {
			/* Big-endian: type, MIME type, description, width, height, depth, colours, then the data's length and data. */
			unsigned char p[8];
			char mime[64] = "";
			if (fread(p, 1, 8, file) != 8)
				break;
			const uint32_t picture_type = be32(p), mime_length = be32(p + 4);
			if (mime_length < sizeof mime && fread(mime, 1, mime_length, file) == mime_length) {
				mime[mime_length] = '\0';
				unsigned char d[4];
				if (fread(d, 1, 4, file) == 4) {
					fseek(file, (long)be32(d) + 16, SEEK_CUR);
					unsigned char n[4];
					char ext[8];
					if (fread(n, 1, 4, file) == 4 && picture_ext(mime, ext) && (!tags->picture_bytes || picture_type == 3)) {
						tags->picture_offset = (uint64_t)ftell(file);
						tags->picture_bytes = be32(n);
						memcpy(tags->picture_ext, ext, sizeof ext);
					}
				}
			}
		}
		if (fseek(file, start + (long)length, SEEK_SET) != 0)
			break;
	}
}

/* Ogg Vorbis */

/* The second packet, the comment header ("\x03vorbis", then Vorbis comments), put together from its pages. */
static void read_ogg(FILE *file, lm_tags *tags)
{
	unsigned char *packet = NULL;
	size_t length = 0, cap = 0;
	int packets = 0;
	for (int page = 0; page < 64 && packets < 2; page++) {
		unsigned char header[27];
		if (fread(header, 1, 27, file) != 27 || memcmp(header, "OggS", 4) != 0)
			break;
		unsigned char lacing[255];
		const int segments = header[26];
		if (fread(lacing, 1, (size_t)segments, file) != (size_t)segments)
			break;
		for (int s = 0; s < segments && packets < 2; s++) {
			const size_t size = lacing[s];
			if (packets == 1) {
				if (length + size > MAX_TAG)
					goto done;
				if (length + size > cap) {
					cap = (length + size) * 2;
					unsigned char *more = realloc(packet, cap);
					if (more == NULL)
						goto done;
					packet = more;
				}
				if (fread(packet + length, 1, size, file) != size)
					goto done;
				length += size;
			} else if (fseek(file, (long)size, SEEK_CUR) != 0) {
				goto done;
			}
			if (size < 255)
				packets++;
		}
		/* What's left of the page, past the packet wanted. */
		if (packets >= 2)
			break;
	}
	if (length > 7 && memcmp(packet, "\x03vorbis", 7) == 0)
		vorbis_comments(tags, packet + 7, length - 7);
done:
	free(packet);
}

int lm_tags_read(const char *path, lm_tags *tags)
{
	memset(tags, 0, sizeof *tags);
	FILE *file = fopen(path, "rb");
	if (file == NULL)
		return -1;
	uint64_t after_id3 = 0;
	if (read_id3v2(file, tags, &after_id3) != 0)
		after_id3 = 0;
	unsigned char magic[4] = { 0 };
	fseek(file, (long)after_id3, SEEK_SET);
	const size_t got = fread(magic, 1, 4, file);
	if (got == 4 && memcmp(magic, "fLaC", 4) == 0) {
		read_flac(file, tags);
	} else if (got == 4 && memcmp(magic, "OggS", 4) == 0) {
		fseek(file, (long)after_id3, SEEK_SET);
		read_ogg(file, tags);
	} else {
		read_id3v1(file, tags);
	}
	fclose(file);
	return tags->title[0] || tags->artist[0] || tags->album[0] || tags->track || tags->picture_bytes ? 0 : -1;
}

int lm_tags_save_picture(const char *path, const lm_tags *tags, const char *out)
{
	if (tags->picture_bytes == 0 || tags->picture_bytes > 16u * 1024 * 1024)
		return -1;
	FILE *in = fopen(path, "rb");
	if (in == NULL)
		return -1;
	unsigned char *data = malloc(tags->picture_bytes);
	int result = -1;
	if (data && fseek(in, (long)tags->picture_offset, SEEK_SET) == 0 &&
		fread(data, 1, tags->picture_bytes, in) == tags->picture_bytes) {
		/* Written beside, then renamed, so a half-written picture is never taken for one. */
		char part[1024];
		snprintf(part, sizeof part, "%s.part", out);
		FILE *file = fopen(part, "wb");
		if (file) {
			const int ok = fwrite(data, 1, tags->picture_bytes, file) == tags->picture_bytes;
			if (fclose(file) == 0 && ok) {
				remove(out);
				result = rename(part, out) == 0 ? 0 : -1;
			}
			if (result != 0)
				remove(part);
		}
	}
	free(data);
	fclose(in);
	return result;
}
