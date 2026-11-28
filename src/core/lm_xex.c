#include "lm_xex.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

/* XEX2's layout, as xsdk's tools/elf2xex.py writes it and Xenia reads it (xenia:src/xenia/kernel/util/xex2_info.h):
 * a header of six big-endian words (magic, module flags, the image's offset in the file, reserved, the security
 * info's offset, the optional header count), then the optional headers as key and value pairs. A key's low byte says
 * where its data is: 0x00 or 0x01, in the value; 0xFF, at the value's offset, starting with its size in bytes; any
 * other, at the value's offset, that many words long. All numbers in the file are big-endian. */

enum {
	HEADER_BYTES = 0x18,
	/* Headers longer than this are taken as a broken file. */
	HEADERS_MAX = 1024 * 1024,
	KEY_RESOURCE_INFO = 0x000002FF,
	KEY_FILE_FORMAT_INFO = 0x000003FF,
	KEY_IMAGE_BASE_ADDRESS = 0x00010201,
	KEY_EXECUTION_INFO = 0x00040006,
	EXECUTION_INFO_BYTES = 0x18,
	/* The image's load address, in the security info. */
	SECURITY_LOAD_ADDRESS = 0x110,
	RESOURCE_BYTES = 16,
	COMPRESSION_NONE = 0,
	COMPRESSION_BASIC = 1,
	/* XDBF: a header of six words, a table of 18-byte entries, a free table of 8-byte entries, then the content. */
	XDBF_HEADER_BYTES = 0x18,
	XDBF_ENTRY_BYTES = 18,
	XDBF_FREE_BYTES = 8,
	XDBF_METADATA = 1,
	XDBF_IMAGE = 2,
	XDBF_STRING_TABLE = 3,
	XDBF_ID_TITLE = 0x8000,
	XDBF_ID_XSTC = 0x58535443,
	LANGUAGE_ENGLISH = 1,
};

static uint32_t be32(const unsigned char *p)
{
	return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

static uint16_t be16(const unsigned char *p)
{
	return (uint16_t)(p[0] << 8 | p[1]);
}

static uint64_t be64(const unsigned char *p)
{
	return (uint64_t)be32(p) << 32 | be32(p + 4);
}

/* The bytes of the file's headers, [0, header_bytes). */
typedef struct headers {
	const unsigned char *bytes;
	size_t size;
} headers;

/* An optional header's data and its size; NULL when the file hasn't it or it runs past the headers. An inline
 * value is copied into inline_value, which the result then points to. */
static const unsigned char *find_header(const headers *h, uint32_t key, size_t *size, unsigned char inline_value[4])
{
	const uint32_t count = be32(h->bytes + 0x14);
	if (count > (h->size - HEADER_BYTES) / 8)
		return NULL;
	for (uint32_t i = 0; i < count; i++) {
		const unsigned char *entry = h->bytes + HEADER_BYTES + 8 * (size_t)i;
		if (be32(entry) != key)
			continue;
		const uint32_t value = be32(entry + 4);
		const uint32_t kind = key & 0xFF;
		if (kind <= 0x01) {
			memcpy(inline_value, entry + 4, 4);
			*size = 4;
			return inline_value;
		}
		if (value >= h->size)
			return NULL;
		size_t bytes = kind == 0xFF ? (h->size - value >= 4 ? be32(h->bytes + value) : 0) : (size_t)kind * 4;
		if (bytes == 0 || bytes > h->size - value)
			return NULL;
		*size = bytes;
		return h->bytes + value;
	}
	return NULL;
}

/* Reading the image, which starts at image_offset in the file: stored as it is, or with basic compression's blocks,
 * each some bytes of data in the file followed by zeros that aren't. */
typedef struct image {
	FILE *file;
	uint32_t offset;
	uint16_t compression;
	const unsigned char *blocks;
	size_t block_count;
} image;

static int read_file(FILE *file, uint64_t at, void *out, size_t bytes)
{
	return fseek(file, (long)at, SEEK_SET) == 0 && fread(out, 1, bytes, file) == bytes ? 0 : -1;
}

/* bytes of the image from at; 0 when all could be read. */
static int read_image(const image *im, uint32_t at, unsigned char *out, size_t bytes)
{
	if (im->compression == COMPRESSION_NONE)
		return read_file(im->file, (uint64_t)im->offset + at, out, bytes);
	uint64_t image_at = 0, file_at = im->offset;
	for (size_t i = 0; i < im->block_count && bytes > 0; i++) {
		const uint32_t data = be32(im->blocks + 8 * i);
		const uint32_t zeros = be32(im->blocks + 8 * i + 4);
		/* The part of [at, at + bytes) in this block's data, then in its zeros. */
		const uint64_t data_end = image_at + data;
		const uint64_t zeros_end = data_end + zeros;
		if (at < data_end) {
			const size_t take = (size_t)(data_end - at < bytes ? data_end - at : bytes);
			if (read_file(im->file, file_at + (at - image_at), out, take) != 0)
				return -1;
			out += take, at += (uint32_t)take, bytes -= take;
		}
		if (bytes > 0 && at < zeros_end) {
			const size_t take = (size_t)(zeros_end - at < bytes ? zeros_end - at : bytes);
			memset(out, 0, take);
			out += take, at += (uint32_t)take, bytes -= take;
		}
		image_at = zeros_end;
		file_at += data;
	}
	return bytes == 0 ? 0 : -1;
}

/* An XDBF entry's content; NULL when there's none. */
static const unsigned char *xdbf_find(const unsigned char *db, size_t size, uint16_t section, uint64_t id, size_t *bytes)
{
	if (size < XDBF_HEADER_BYTES || memcmp(db, "XDBF", 4) != 0)
		return NULL;
	const uint32_t table = be32(db + 8), count = be32(db + 12), free_table = be32(db + 16);
	const uint64_t content = XDBF_HEADER_BYTES + (uint64_t)table * XDBF_ENTRY_BYTES + (uint64_t)free_table * XDBF_FREE_BYTES;
	if (count > table || content > size)
		return NULL;
	for (uint32_t i = 0; i < count; i++) {
		const unsigned char *entry = db + XDBF_HEADER_BYTES + (size_t)i * XDBF_ENTRY_BYTES;
		if (be16(entry) != section || be64(entry + 2) != id)
			continue;
		const uint32_t offset = be32(entry + 10), length = be32(entry + 14);
		if ((uint64_t)offset + length > size - content)
			return NULL;
		*bytes = length;
		return db + content + offset;
	}
	return NULL;
}

/* String id's text from an XSTR table, into out; 0 when found. */
static int xstr_find(const unsigned char *table, size_t size, uint16_t id, char *out, size_t out_bytes)
{
	if (size < 14 || memcmp(table, "XSTR", 4) != 0)
		return -1;
	const uint16_t count = be16(table + 12);
	size_t at = 14;
	for (uint16_t i = 0; i < count && at + 4 <= size; i++) {
		const uint16_t string_id = be16(table + at), length = be16(table + at + 2);
		at += 4;
		if (length > size - at)
			return -1;
		if (string_id == id) {
			const size_t keep = length < out_bytes ? length : out_bytes - 1;
			memcpy(out, table + at, keep);
			out[keep] = '\0';
			return 0;
		}
		at += length;
	}
	return -1;
}

/* The name (string 0x8000 of the default language, else English) and icon (image 0x8000) from a title's XDBF. */
static void read_xdbf(const unsigned char *db, size_t size, lm_xex_info *info)
{
	uint64_t language = LANGUAGE_ENGLISH;
	size_t bytes = 0;
	const unsigned char *xstc = xdbf_find(db, size, XDBF_METADATA, XDBF_ID_XSTC, &bytes);
	if (xstc && bytes >= 16 && memcmp(xstc, "XSTC", 4) == 0)
		language = be32(xstc + 12);
	const unsigned char *strings = xdbf_find(db, size, XDBF_STRING_TABLE, language, &bytes);
	if (!strings && language != LANGUAGE_ENGLISH)
		strings = xdbf_find(db, size, XDBF_STRING_TABLE, LANGUAGE_ENGLISH, &bytes);
	if (strings)
		xstr_find(strings, bytes, XDBF_ID_TITLE, info->name, sizeof info->name);
	const unsigned char *icon = xdbf_find(db, size, XDBF_IMAGE, XDBF_ID_TITLE, &bytes);
	if (icon && bytes > 8 && bytes <= LM_XEX_ICON_MAX && memcmp(icon, "\x89PNG", 4) == 0) {
		info->icon = malloc(bytes);
		if (info->icon) {
			memcpy(info->icon, icon, bytes);
			info->icon_bytes = bytes;
		}
	}
}

/* The XDBF in the resource named after the title ID, when the image can be read. */
static void read_title_resource(FILE *file, const headers *h, lm_xex_info *info)
{
	if (info->encryption != 0 || (info->compression != COMPRESSION_NONE && info->compression != COMPRESSION_BASIC))
		return;
	unsigned char inline_value[4];
	size_t size = 0;
	const unsigned char *format = find_header(h, KEY_FILE_FORMAT_INFO, &size, inline_value);
	image im = { file, be32(h->bytes + 8), info->compression, NULL, 0 };
	if (info->compression == COMPRESSION_BASIC) {
		if (!format || size < 8)
			return;
		im.blocks = format + 8;
		im.block_count = (size - 8) / 8;
	}
	/* Where the image is loaded, which resources' addresses count from. */
	uint32_t base = 0;
	const unsigned char *base_header = find_header(h, KEY_IMAGE_BASE_ADDRESS, &size, inline_value);
	const uint32_t security = be32(h->bytes + 0x10);
	if (base_header)
		base = be32(base_header);
	else if (security <= h->size - SECURITY_LOAD_ADDRESS - 4)
		base = be32(h->bytes + security + SECURITY_LOAD_ADDRESS);
	const unsigned char *resources = find_header(h, KEY_RESOURCE_INFO, &size, inline_value);
	if (!resources || size < 4)
		return;
	char wanted[9];
	snprintf(wanted, sizeof wanted, "%08X", (unsigned)info->title_id);
	for (size_t at = 4; at + RESOURCE_BYTES <= size; at += RESOURCE_BYTES) {
		const unsigned char *resource = resources + at;
		if (strncasecmp((const char *)resource, wanted, 8) != 0)
			continue;
		const uint32_t address = be32(resource + 8), bytes = be32(resource + 12);
		if (address < base || bytes < XDBF_HEADER_BYTES || bytes > LM_XEX_ICON_MAX + 64 * 1024)
			return;
		unsigned char *db = malloc(bytes);
		if (db && read_image(&im, address - base, db, bytes) == 0)
			read_xdbf(db, bytes, info);
		free(db);
		return;
	}
}

int lm_xex_read(const char *path, lm_xex_info *info, char *error, size_t error_bytes)
{
	memset(info, 0, sizeof *info);
	FILE *file = fopen(path, "rb");
	if (file == NULL) {
		snprintf(error, error_bytes, "can't open it");
		return -1;
	}
	int result = -1;
	unsigned char first[HEADER_BYTES];
	unsigned char *bytes = NULL;
	if (fread(first, 1, sizeof first, file) != sizeof first || memcmp(first, "XEX2", 4) != 0) {
		snprintf(error, error_bytes, "not an XEX2 file");
		goto done;
	}
	const uint32_t header_bytes = be32(first + 8);
	if (header_bytes < HEADER_BYTES || header_bytes > HEADERS_MAX) {
		snprintf(error, error_bytes, "headers of %u bytes", (unsigned)header_bytes);
		goto done;
	}
	bytes = malloc(header_bytes);
	if (bytes == NULL || read_file(file, 0, bytes, header_bytes) != 0) {
		snprintf(error, error_bytes, "headers cut short");
		goto done;
	}
	const headers h = { bytes, header_bytes };
	unsigned char inline_value[4];
	size_t size = 0;
	const unsigned char *execution = find_header(&h, KEY_EXECUTION_INFO, &size, inline_value);
	if (execution == NULL || size < EXECUTION_INFO_BYTES) {
		snprintf(error, error_bytes, "no execution info");
		goto done;
	}
	info->media_id = be32(execution);
	info->version = be32(execution + 4);
	info->base_version = be32(execution + 8);
	info->title_id = be32(execution + 12);
	info->disc_number = execution[18];
	info->disc_count = execution[19];
	const unsigned char *format = find_header(&h, KEY_FILE_FORMAT_INFO, &size, inline_value);
	if (format && size >= 8) {
		info->encryption = be16(format + 4);
		info->compression = be16(format + 6);
	}
	read_title_resource(file, &h, info);
	result = 0;
done:
	free(bytes);
	fclose(file);
	return result;
}

void lm_xex_info_free(lm_xex_info *info)
{
	free(info->icon);
	info->icon = NULL;
	info->icon_bytes = 0;
}

void lm_xex_version_text(uint32_t version, char *out, size_t out_bytes)
{
	snprintf(out, out_bytes, "%u.%u.%u.%u", (unsigned)(version >> 28), (unsigned)(version >> 24 & 0xF),
		(unsigned)(version >> 8 & 0xFFFF), (unsigned)(version & 0xFF));
}
