#ifndef LM_PLAYER_H
#define LM_PLAYER_H

#include <stddef.h>
#include <stdint.h>

/* The music player: a list of tracks played in order on a thread of its own, each decoded (lm_decoder.h), made stereo
 * at 48 kHz and sent to the platform's sound (lm_audio_write in lm_platform.h). Every call is from Lumen's thread and
 * returns at once. */

typedef struct lm_player lm_player;

typedef enum lm_player_state {
	LM_PLAYER_STOPPED,
	LM_PLAYER_PLAYING,
	LM_PLAYER_PAUSED,
} lm_player_state;

enum {
	/* How many of the latest samples lm_player_samples can give, for the visualizer. */
	LM_PLAYER_TAP = 2048,
};

typedef struct lm_player_status {
	lm_player_state state;
	/* The track playing, as its index in the list given to lm_player_play, and how many there are; -1 when stopped. */
	int track;
	int count;
	uint64_t position_ms;
	/* 0 when it isn't known (an MP3's isn't until it's played through). */
	uint64_t length_ms;
	int shuffle;
	/* Goes up whenever the track changes, or the player stops. */
	uint32_t generation;
	/* Why the last track that couldn't be played couldn't, or "". */
	char error[128];
} lm_player_status;

lm_player *lm_player_open(void);
/* Stops the sound and the thread. */
void lm_player_close(lm_player *player);

/* Plays the paths, from first; the list is copied. */
void lm_player_play(lm_player *player, const char *const *paths, int count, int first);
/* Paused, or playing again; stopped, the track it stopped at played from its start. */
void lm_player_pause(lm_player *player);
void lm_player_stop(lm_player *player);
/* The next track, or the one before: within the first three seconds of a track, the one before; after them, the start
 * of this one. */
void lm_player_next(lm_player *player);
void lm_player_previous(lm_player *player);
/* Forward, or back for a negative number, by ms, within the track. */
void lm_player_seek(lm_player *player, int64_t ms);
/* The tracks after this one in a random order, or in theirs again. */
void lm_player_shuffle(lm_player *player, int on);
void lm_player_status_get(lm_player *player, lm_player_status *status);
/* The latest count samples (count up to LM_PLAYER_TAP) played, left and right averaged, oldest first; silence when
 * nothing plays. */
void lm_player_samples(lm_player *player, float *out, size_t count);

#endif
