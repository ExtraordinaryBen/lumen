#include "lm_cd.h"

#include <stdio.h>
#include <string.h>

#include "mbedtls/sha1.h"

enum {
	/* Track 1 starts 2 s, 150 sectors, into the disc's time. */
	PREGAP = 150,
	/* Between a CD's music session and its data session: the lead-out and lead-in, and the data track's pre-gap. */
	SESSION_GAP = 11400,
};

int lm_cd_music(const lm_cd_toc *toc, lm_cd_track *tracks, int max)
{
	int count = 0;
	for (int i = 0; i < toc->count && count < max; i++) {
		if (toc->tracks[i].data)
			continue;
		uint32_t end = toc->leadout;
		if (i + 1 < toc->count)
			end = toc->tracks[i + 1].data && toc->tracks[i + 1].start > SESSION_GAP ?
				toc->tracks[i + 1].start - SESSION_GAP : toc->tracks[i + 1].start;
		if (end <= toc->tracks[i].start)
			continue;
		tracks[count].number = toc->tracks[i].number;
		tracks[count].start = toc->tracks[i].start;
		tracks[count].sectors = end - toc->tracks[i].start;
		count++;
	}
	return count;
}

int lm_cd_tracks(lm_cd_track *tracks, int max)
{
	lm_cd_toc toc;
	if (lm_cd_read_toc(&toc) != 0)
		return -1;
	return lm_cd_music(&toc, tracks, max);
}

int lm_cd_disc_id(const lm_cd_toc *toc, char id[LM_CD_ID_BYTES], char *toc_text, size_t toc_bytes)
{
	id[0] = '\0';
	if (toc_bytes)
		toc_text[0] = '\0';
	/* The music session alone: its tracks, and its lead-out, which a data track after it moves back. */
	int first = -1, last = -1;
	uint32_t leadout = toc->leadout;
	for (int i = 0; i < toc->count; i++) {
		if (toc->tracks[i].data) {
			if (last >= 0 && toc->tracks[i].start > SESSION_GAP) {
				leadout = toc->tracks[i].start - SESSION_GAP;
				break;
			}
			continue;
		}
		if (first < 0)
			first = i;
		last = i;
	}
	if (first < 0)
		return -1;
	uint32_t offsets[100] = { 0 };
	offsets[0] = leadout + PREGAP;
	for (int i = first; i <= last; i++)
		offsets[toc->tracks[i].number] = toc->tracks[i].start + PREGAP;
	const unsigned first_number = toc->tracks[first].number, last_number = toc->tracks[last].number;
	char hex[16];
	unsigned char digest[20];
	mbedtls_sha1_context sha;
	mbedtls_sha1_init(&sha);
	mbedtls_sha1_starts(&sha);
	snprintf(hex, sizeof hex, "%02X", first_number);
	mbedtls_sha1_update(&sha, (const unsigned char *)hex, 2);
	snprintf(hex, sizeof hex, "%02X", last_number);
	mbedtls_sha1_update(&sha, (const unsigned char *)hex, 2);
	for (int i = 0; i < 100; i++) {
		snprintf(hex, sizeof hex, "%08X", (unsigned)offsets[i]);
		mbedtls_sha1_update(&sha, (const unsigned char *)hex, 8);
	}
	mbedtls_sha1_finish(&sha, digest);
	mbedtls_sha1_free(&sha);
	static const char alphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789._";
	size_t n = 0;
	for (int i = 0; i < 21; i += 3) {
		const uint32_t chunk = (uint32_t)digest[i] << 16 | (i + 1 < 20 ? (uint32_t)digest[i + 1] << 8 : 0) |
			(i + 2 < 20 ? digest[i + 2] : 0);
		id[n++] = alphabet[chunk >> 18 & 63];
		id[n++] = alphabet[chunk >> 12 & 63];
		id[n++] = i + 1 < 20 ? alphabet[chunk >> 6 & 63] : '-';
		id[n++] = i + 2 < 20 ? alphabet[chunk & 63] : '-';
	}
	id[n] = '\0';
	if (toc_bytes) {
		size_t used = (size_t)snprintf(toc_text, toc_bytes, "%u+%u+%u", first_number, last_number, (unsigned)offsets[0]);
		for (unsigned t = first_number; t <= last_number && used < toc_bytes; t++)
			used += (size_t)snprintf(toc_text + used, toc_bytes - used, "+%u", (unsigned)offsets[t]);
	}
	return 0;
}
