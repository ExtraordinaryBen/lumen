#include "lm_decoder.h"

#include <ctype.h>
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

typedef enum format { FORMAT_NONE, FORMAT_MP3, FORMAT_FLAC, FORMAT_WAV, FORMAT_OGG } format;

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
	} u;
};

static format format_of(const char *path)
{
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
	return format_of(path) != FORMAT_NONE;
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

size_t lm_decoder_read(lm_decoder *decoder, float *out, size_t count)
{
	switch (decoder->format) {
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
