#ifndef LM_DECODER_H
#define LM_DECODER_H

#include <stddef.h>
#include <stdint.h>

/* A music file read as samples: MP3 (dr_mp3), FLAC (dr_flac), WAV (dr_wav) and Ogg Vorbis (stb_vorbis), by what its
 * name ends in; or a music CD's track, "cdda:<its number>", read from the drive (lm_cd_read in lm_platform.h).
 * Frames are interleaved floats from -1 to 1, one sample per channel. */

typedef struct lm_decoder lm_decoder;

/* 1 when path ends in an extension Lumen plays (.mp3, .flac, .wav, .ogg), any case. */
int lm_decoder_supports(const char *path);
/* NULL with why in error when the file can't be read as music. */
lm_decoder *lm_decoder_open(const char *path, char *error, size_t error_bytes);
uint32_t lm_decoder_rate(const lm_decoder *decoder);
uint32_t lm_decoder_channels(const lm_decoder *decoder);
/* Its length in frames; 0 when it isn't known. */
uint64_t lm_decoder_length(const lm_decoder *decoder);
/* Up to count frames into out (count * channels floats); fewer only at the end, 0 there. */
size_t lm_decoder_read(lm_decoder *decoder, float *out, size_t count);
/* To frame; 0 when it moved there. */
int lm_decoder_seek(lm_decoder *decoder, uint64_t frame);
void lm_decoder_close(lm_decoder *decoder);

#endif
