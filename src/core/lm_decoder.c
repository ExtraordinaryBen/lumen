#include "lm_decoder.h"

#include <ctype.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The decoders, as released, in this file alone; CMakeLists.txt quiets their warnings here. */
#define DR_MP3_IMPLEMENTATION
#define DR_MP3_NO_STDIO_WIDE
#include "dr_mp3.h"
#define DR_FLAC_IMPLEMENTATION
#define DR_FLAC_NO_WCHAR
#include "dr_flac.h"
#define DR_WAV_IMPLEMENTATION
#define DR_WAV_NO_WCHAR
#include "dr_wav.h"
#define STB_VORBIS_NO_PUSHDATA_API
#include "stb_vorbis.c"

#include "lm_cd.h"
#include "lm_platform.h"

enum {
	/* A music CD's track is read this many sectors at a time: a third of a second. */
	CD_CHUNK = 25,
};

/* A music CD's track as it's read: its sectors, the frame it's at, and the chunk read last. */
typedef struct cd_reader {
	uint32_t start;
	uint32_t sectors;
	uint64_t frame;
	uint8_t chunk[CD_CHUNK * LM_CD_SECTOR];
	uint32_t chunk_sector;
	uint32_t chunk_count;
} cd_reader;

typedef enum format { FORMAT_NONE, FORMAT_MP3, FORMAT_FLAC, FORMAT_WAV, FORMAT_OGG, FORMAT_CD } format;

struct lm_decoder {
	format format;
	uint32_t rate;
	uint32_t channels;
	uint64_t length;
	union {
		drmp3 mp3;
		drflac *flac;
		drwav wav;
		stb_vorbis *ogg;
		cd_reader *cd;
	} u;
};

static format format_of(const char *path)
{
	if (strncmp(path, "cdda:", 5) == 0)
		return FORMAT_CD;
	const char *dot = strrchr(path, '.');
	if (dot == NULL)
		return FORMAT_NONE;
	char ext[8];
	size_t n = 0;
	for (const char *c = dot + 1; *c && n + 1 < sizeof ext; c++)
		ext[n++] = (char)tolower((unsigned char)*c);
	ext[n] = '\0';
	if (strcmp(ext, "mp3") == 0)
		return FORMAT_MP3;
	if (strcmp(ext, "flac") == 0)
		return FORMAT_FLAC;
	if (strcmp(ext, "wav") == 0)
		return FORMAT_WAV;
	if (strcmp(ext, "ogg") == 0)
		return FORMAT_OGG;
	return FORMAT_NONE;
}

int lm_decoder_supports(const char *path)
{
	const format f = format_of(path);
	return f != FORMAT_NONE && f != FORMAT_CD;
}

lm_decoder *lm_decoder_open(const char *path, char *error, size_t error_bytes)
{
	const format f = format_of(path);
	if (f == FORMAT_NONE) {
		snprintf(error, error_bytes, "not a kind of music file Lumen plays");
		return NULL;
	}
	lm_decoder *d = calloc(1, sizeof *d);
	if (d == NULL) {
		snprintf(error, error_bytes, "out of memory");
		return NULL;
	}
	d->format = f;
	int ok = 0;
	switch (f) {
	case FORMAT_MP3:
		if (drmp3_init_file(&d->u.mp3, path, NULL)) {
			ok = 1;
			d->rate = d->u.mp3.sampleRate;
			d->channels = d->u.mp3.channels;
			/* Counting an MP3's frames reads all of it; its length is left unknown instead. */
		}
		break;
	case FORMAT_FLAC:
		d->u.flac = drflac_open_file(path, NULL);
		if (d->u.flac) {
			ok = 1;
			d->rate = d->u.flac->sampleRate;
			d->channels = d->u.flac->channels;
			d->length = d->u.flac->totalPCMFrameCount;
		}
		break;
	case FORMAT_WAV:
		if (drwav_init_file(&d->u.wav, path, NULL)) {
			ok = 1;
			d->rate = d->u.wav.sampleRate;
			d->channels = d->u.wav.channels;
			d->length = d->u.wav.totalPCMFrameCount;
		}
		break;
	case FORMAT_OGG: {
		int err = 0;
		d->u.ogg = stb_vorbis_open_filename(path, &err, NULL);
		if (d->u.ogg) {
			ok = 1;
			const stb_vorbis_info info = stb_vorbis_get_info(d->u.ogg);
			d->rate = info.sample_rate;
			d->channels = (uint32_t)info.channels;
			d->length = stb_vorbis_stream_length_in_samples(d->u.ogg);
		}
		break;
	}
	case FORMAT_CD: {
		lm_cd_track tracks[LM_CD_MAX_TRACKS];
		const int count = lm_cd_tracks(tracks, LM_CD_MAX_TRACKS);
		const long number = strtol(path + 5, NULL, 10);
		for (int i = 0; i < count; i++) {
			if (tracks[i].number != number)
				continue;
			d->u.cd = calloc(1, sizeof *d->u.cd);
			if (d->u.cd == NULL)
				break;
			ok = 1;
			d->u.cd->start = tracks[i].start;
			d->u.cd->sectors = tracks[i].sectors;
			d->rate = 44100;
			d->channels = 2;
			d->length = (uint64_t)tracks[i].sectors * LM_CD_FRAMES_PER_SECTOR;
			break;
		}
		if (!ok) {
			snprintf(error, error_bytes, count < 0 ? "no music CD in the drive" : "the CD has no track %ld", number);
			free(d);
			return NULL;
		}
		break;
	}
	case FORMAT_NONE:
		break;
	}
	if (!ok || d->rate == 0 || d->channels == 0) {
		snprintf(error, error_bytes, "can't be read as music");
		if (ok)
			lm_decoder_close(d);
		else
			free(d);
		return NULL;
	}
	return d;
}

uint32_t lm_decoder_rate(const lm_decoder *decoder)
{
	return decoder->rate;
}

uint32_t lm_decoder_channels(const lm_decoder *decoder)
{
	return decoder->channels;
}

uint64_t lm_decoder_length(const lm_decoder *decoder)
{
	return decoder->length;
}

/* Frames of a CD track from where it's at, chunks of sectors read as they're needed. */
static size_t read_cd(cd_reader *cd, float *out, size_t count)
{
	size_t made = 0;
	const uint64_t end = (uint64_t)cd->sectors * LM_CD_FRAMES_PER_SECTOR;
	while (made < count && cd->frame < end) {
		const uint32_t sector = (uint32_t)(cd->frame / LM_CD_FRAMES_PER_SECTOR);
		if (cd->chunk_count == 0 || sector < cd->chunk_sector || sector >= cd->chunk_sector + cd->chunk_count) {
			uint32_t n = cd->sectors - sector;
			if (n > CD_CHUNK)
				n = CD_CHUNK;
			if (lm_cd_read(cd->start + sector, n, cd->chunk) != 0) {
				cd->chunk_count = 0;
				break;
			}
			cd->chunk_sector = sector;
			cd->chunk_count = n;
		}
		const uint64_t chunk_end = (uint64_t)(cd->chunk_sector + cd->chunk_count) * LM_CD_FRAMES_PER_SECTOR;
		while (made < count && cd->frame < chunk_end) {
			const uint8_t *p = cd->chunk + (cd->frame - (uint64_t)cd->chunk_sector * LM_CD_FRAMES_PER_SECTOR) * 4;
			out[2 * made] = (float)(int16_t)(p[0] | p[1] << 8) / 32768.0f;
			out[2 * made + 1] = (float)(int16_t)(p[2] | p[3] << 8) / 32768.0f;
			made++;
			cd->frame++;
		}
	}
	return made;
}

size_t lm_decoder_read(lm_decoder *decoder, float *out, size_t count)
{
	switch (decoder->format) {
	case FORMAT_CD:
		return read_cd(decoder->u.cd, out, count);
	case FORMAT_MP3:
		return (size_t)drmp3_read_pcm_frames_f32(&decoder->u.mp3, count, out);
	case FORMAT_FLAC:
		return (size_t)drflac_read_pcm_frames_f32(decoder->u.flac, count, out);
	case FORMAT_WAV:
		return (size_t)drwav_read_pcm_frames_f32(&decoder->u.wav, count, out);
	case FORMAT_OGG:
		return (size_t)stb_vorbis_get_samples_float_interleaved(decoder->u.ogg, (int)decoder->channels, out,
			(int)(count * decoder->channels));
	case FORMAT_NONE:
		break;
	}
	return 0;
}

int lm_decoder_seek(lm_decoder *decoder, uint64_t frame)
{
	switch (decoder->format) {
	case FORMAT_CD:
		if (frame > decoder->length)
			return -1;
		decoder->u.cd->frame = frame;
		return 0;
	case FORMAT_MP3:
		return drmp3_seek_to_pcm_frame(&decoder->u.mp3, frame) ? 0 : -1;
	case FORMAT_FLAC:
		return drflac_seek_to_pcm_frame(decoder->u.flac, frame) ? 0 : -1;
	case FORMAT_WAV:
		return drwav_seek_to_pcm_frame(&decoder->u.wav, frame) ? 0 : -1;
	case FORMAT_OGG:
		return stb_vorbis_seek(decoder->u.ogg, (unsigned)frame) ? 0 : -1;
	case FORMAT_NONE:
		break;
	}
	return -1;
}

void lm_decoder_close(lm_decoder *decoder)
{
	if (decoder == NULL)
		return;
	switch (decoder->format) {
	case FORMAT_CD:
		free(decoder->u.cd);
		break;
	case FORMAT_MP3:
		drmp3_uninit(&decoder->u.mp3);
		break;
	case FORMAT_FLAC:
		drflac_close(decoder->u.flac);
		break;
	case FORMAT_WAV:
		drwav_uninit(&decoder->u.wav);
		break;
	case FORMAT_OGG:
		stb_vorbis_close(decoder->u.ogg);
		break;
	case FORMAT_NONE:
		break;
	}
	free(decoder);
}
