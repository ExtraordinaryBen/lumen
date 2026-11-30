#include "lm_player.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "lm_decoder.h"
#include "lm_platform.h"

enum {
	/* Frames decoded at a time: about 23 ms at 44.1 kHz, so a pause or a skip is heard within that and the sound's
	 * queue. */
	BLOCK = 1024,
	/* Within this much of a track's start, previous goes to the track before rather than the start of this one. */
	RESTART_MS = 3000,
};

struct lm_player {
	pthread_t thread;
	pthread_mutex_t lock;
	pthread_cond_t wake;
	/* Under lock, from here down. */
	int quit;
	lm_player_state state;
	char **paths;
	int count;
	/* The order the tracks play in, as indices into paths, and how far along it the player is. */
	int *order;
	int at;
	int shuffle;
	/* The thread is to open order[at], or move to seek_ms in it (-1 for neither). */
	int load;
	int64_t seek_ms;
	uint64_t position_ms;
	uint64_t length_ms;
	uint32_t generation;
	char error[128];
	float tap[LM_PLAYER_TAP];
	size_t tap_at;
	uint32_t random;
};

/* xorshift32, for shuffling. */
static uint32_t next_random(lm_player *p)
{
	uint32_t x = p->random;
	x ^= x << 13;
	x ^= x >> 17;
	x ^= x << 5;
	p->random = x;
	return x;
}

/* The order from the track playing on, under lock: the rest shuffled after it, or every track in its own order. */
static void reorder(lm_player *p)
{
	if (p->count == 0)
		return;
	const int current = p->order[p->at];
	if (p->shuffle) {
		p->order[0] = current;
		int n = 1;
		for (int i = 0; i < p->count; i++)
			if (i != current)
				p->order[n++] = i;
		for (int i = p->count - 1; i > 1; i--) {
			const int j = 1 + (int)(next_random(p) % (uint32_t)i);
			const int swap = p->order[i];
			p->order[i] = p->order[j];
			p->order[j] = swap;
		}
		p->at = 0;
	} else {
		for (int i = 0; i < p->count; i++)
			p->order[i] = i;
		p->at = current;
	}
}

static void free_list(lm_player *p)
{
	for (int i = 0; i < p->count; i++)
		free(p->paths[i]);
	free(p->paths);
	free(p->order);
	p->paths = NULL;
	p->order = NULL;
	p->count = 0;
	p->at = 0;
}

/* Under lock: on to the next track, or stopped after the last. */
static void advance(lm_player *p)
{
	if (p->at + 1 < p->count) {
		p->at++;
		p->load = 1;
	} else {
		p->state = LM_PLAYER_STOPPED;
		/* Played again, it starts from the first. */
		p->at = 0;
		p->load = 1;
	}
	p->position_ms = 0;
	p->length_ms = 0;
	p->generation++;
}

/* What the thread keeps of the track it's playing. */
typedef struct track {
	lm_decoder *decoder;
	uint32_t rate;
	uint32_t channels;
	uint64_t frame;
	/* The resampler: the frame before this block's, and how far past it the next output frame is, in input frames. */
	float last[2];
	double phase;
} track;

static void close_track(track *t)
{
	lm_decoder_close(t->decoder);
	memset(t, 0, sizeof *t);
}

/* A block of the track made stereo and 48 kHz into out; how many frames went there. out holds enough for in's count
 * at the lowest rate. */
static size_t resample(track *t, const float *in, size_t count, float *out)
{
	const double step = (double)t->rate / LM_AUDIO_RATE;
	size_t made = 0;
	/* At phase x, the output is between input frame x - 1 (the last block's last at 0) and frame x. */
	for (;;) {
		const size_t i = (size_t)t->phase;
		if (i >= count)
			break;
		const float f = (float)(t->phase - (double)i);
		float a[2], b[2];
		for (int c = 0; c < 2; c++) {
			const uint32_t from = t->channels == 1 ? 0 : (uint32_t)c;
			a[c] = i == 0 ? t->last[c] : in[(i - 1) * t->channels + from];
			b[c] = in[i * t->channels + from];
		}
		out[2 * made] = a[0] + (b[0] - a[0]) * f;
		out[2 * made + 1] = a[1] + (b[1] - a[1]) * f;
		made++;
		t->phase += step;
	}
	t->phase -= (double)count;
	for (int c = 0; c < 2; c++)
		t->last[c] = in[(count - 1) * t->channels + (t->channels == 1 ? 0 : (uint32_t)c)];
	return made;
}

static void *run(void *arg)
{
	lm_player *p = arg;
	track t;
	memset(&t, 0, sizeof t);
	float *in = NULL, *out = NULL;
	size_t in_floats = 0;
	int audio = 0;
	for (;;) {
		pthread_mutex_lock(&p->lock);
		while (!p->quit && p->state != LM_PLAYER_PLAYING)
			pthread_cond_wait(&p->wake, &p->lock);
		if (p->quit) {
			pthread_mutex_unlock(&p->lock);
			break;
		}
		char *path = NULL;
		const uint32_t generation = p->generation;
		if (p->load) {
			p->load = 0;
			path = strdup(p->paths[p->order[p->at]]);
		}
		const int64_t seek_ms = p->seek_ms;
		p->seek_ms = -1;
		pthread_mutex_unlock(&p->lock);

		if (!audio && lm_audio_open() == 0)
			audio = 1;
		if (path) {
			close_track(&t);
			char error[96];
			t.decoder = path ? lm_decoder_open(path, error, sizeof error) : NULL;
			if (t.decoder == NULL) {
				lm_log("music: %s: %s", path, error);
				pthread_mutex_lock(&p->lock);
				snprintf(p->error, sizeof p->error, "%s", error);
				if (p->generation == generation)
					advance(p);
				pthread_mutex_unlock(&p->lock);
				free(path);
				continue;
			}
			t.rate = lm_decoder_rate(t.decoder);
			t.channels = lm_decoder_channels(t.decoder);
			t.phase = 1.0;
			const size_t floats = (size_t)BLOCK * t.channels;
			if (floats > in_floats) {
				float *grown = realloc(in, floats * sizeof *in);
				if (grown == NULL) {
					close_track(&t);
					free(path);
					continue;
				}
				in = grown;
				in_floats = floats;
			}
			const uint64_t length = lm_decoder_length(t.decoder);
			lm_log("music: playing %s, %u Hz, %u channel%s", path, (unsigned)t.rate, (unsigned)t.channels,
				t.channels == 1 ? "" : "s");
			pthread_mutex_lock(&p->lock);
			p->length_ms = length * 1000 / t.rate;
			p->position_ms = 0;
			p->error[0] = '\0';
			pthread_mutex_unlock(&p->lock);
			free(path);
		}
		if (t.decoder == NULL)
			continue;
		if (out == NULL) {
			/* Room for a block at 8 kHz made 48 kHz, the most it grows. */
			out = malloc(sizeof *out * 2 * (BLOCK * 6 + 8));
			if (out == NULL)
				continue;
		}
		if (seek_ms >= 0) {
			const uint64_t frame = (uint64_t)seek_ms * t.rate / 1000;
			if (lm_decoder_seek(t.decoder, frame) == 0) {
				t.frame = frame;
				t.phase = 1.0;
			}
		}
		/* A rate below 8 kHz would outgrow out. */
		const size_t got = t.rate >= 8000 ? lm_decoder_read(t.decoder, in, BLOCK) : 0;
		if (got == 0) {
			pthread_mutex_lock(&p->lock);
			if (p->generation == generation && p->seek_ms < 0)
				advance(p);
			pthread_mutex_unlock(&p->lock);
			close_track(&t);
			continue;
		}
		t.frame += got;
		const size_t made = resample(&t, in, got, out);
		if (audio)
			lm_audio_write(out, made);
		pthread_mutex_lock(&p->lock);
		if (p->generation == generation) {
			p->position_ms = t.frame * 1000 / t.rate;
			if (p->length_ms && p->position_ms > p->length_ms)
				p->length_ms = p->position_ms;
		}
		for (size_t i = 0; i < made; i++) {
			p->tap[p->tap_at] = (out[2 * i] + out[2 * i + 1]) * 0.5f;
			p->tap_at = (p->tap_at + 1) % LM_PLAYER_TAP;
		}
		pthread_mutex_unlock(&p->lock);
	}
	close_track(&t);
	free(in);
	free(out);
	if (audio)
		lm_audio_close();
	return NULL;
}

lm_player *lm_player_open(void)
{
	lm_player *p = calloc(1, sizeof *p);
	if (p == NULL)
		return NULL;
	p->seek_ms = -1;
	p->random = (uint32_t)lm_now_ms() | 1u;
	pthread_mutex_init(&p->lock, NULL);
	pthread_cond_init(&p->wake, NULL);
	if (pthread_create(&p->thread, NULL, run, p) != 0) {
		lm_log("music: the player's thread didn't start");
		pthread_cond_destroy(&p->wake);
		pthread_mutex_destroy(&p->lock);
		free(p);
		return NULL;
	}
	return p;
}

void lm_player_close(lm_player *p)
{
	if (p == NULL)
		return;
	pthread_mutex_lock(&p->lock);
	p->quit = 1;
	pthread_cond_signal(&p->wake);
	pthread_mutex_unlock(&p->lock);
	pthread_join(p->thread, NULL);
	free_list(p);
	pthread_cond_destroy(&p->wake);
	pthread_mutex_destroy(&p->lock);
	free(p);
}

void lm_player_play(lm_player *p, const char *const *paths, int count, int first)
{
	char **copy = count > 0 ? calloc((size_t)count, sizeof *copy) : NULL;
	int *order = count > 0 ? calloc((size_t)count, sizeof *order) : NULL;
	if (count <= 0 || copy == NULL || order == NULL) {
		free(copy);
		free(order);
		return;
	}
	for (int i = 0; i < count; i++) {
		copy[i] = strdup(paths[i]);
		if (copy[i] == NULL) {
			for (int j = 0; j < i; j++)
				free(copy[j]);
			free(copy);
			free(order);
			return;
		}
	}
	pthread_mutex_lock(&p->lock);
	free_list(p);
	p->paths = copy;
	p->order = order;
	p->count = count;
	for (int i = 0; i < count; i++)
		order[i] = i;
	p->at = first >= 0 && first < count ? first : 0;
	reorder(p);
	p->state = LM_PLAYER_PLAYING;
	p->load = 1;
	p->seek_ms = -1;
	p->position_ms = 0;
	p->length_ms = 0;
	p->generation++;
	pthread_cond_signal(&p->wake);
	pthread_mutex_unlock(&p->lock);
}

void lm_player_pause(lm_player *p)
{
	pthread_mutex_lock(&p->lock);
	if (p->state == LM_PLAYER_PLAYING)
		p->state = LM_PLAYER_PAUSED;
	else if (p->state == LM_PLAYER_PAUSED)
		p->state = LM_PLAYER_PLAYING;
	else if (p->count > 0) {
		p->state = LM_PLAYER_PLAYING;
		p->generation++;
	}
	pthread_cond_signal(&p->wake);
	pthread_mutex_unlock(&p->lock);
}

void lm_player_stop(lm_player *p)
{
	pthread_mutex_lock(&p->lock);
	if (p->state != LM_PLAYER_STOPPED) {
		p->state = LM_PLAYER_STOPPED;
		p->position_ms = 0;
		p->length_ms = 0;
		p->generation++;
		/* Played again, it starts the track over. */
		p->load = p->count > 0;
	}
	pthread_mutex_unlock(&p->lock);
}

/* Under lock: the track at `at` started, playing. */
static void jump(lm_player *p, int at)
{
	p->at = at;
	p->load = 1;
	p->seek_ms = -1;
	p->position_ms = 0;
	p->length_ms = 0;
	p->generation++;
	if (p->state == LM_PLAYER_STOPPED)
		p->state = LM_PLAYER_PLAYING;
	pthread_cond_signal(&p->wake);
}

void lm_player_next(lm_player *p)
{
	pthread_mutex_lock(&p->lock);
	if (p->count > 0 && p->at + 1 < p->count)
		jump(p, p->at + 1);
	pthread_mutex_unlock(&p->lock);
}

void lm_player_previous(lm_player *p)
{
	pthread_mutex_lock(&p->lock);
	if (p->count > 0) {
		if (p->position_ms >= RESTART_MS || p->at == 0) {
			p->seek_ms = 0;
			p->position_ms = 0;
		} else {
			jump(p, p->at - 1);
		}
	}
	pthread_mutex_unlock(&p->lock);
}

void lm_player_seek(lm_player *p, int64_t ms)
{
	pthread_mutex_lock(&p->lock);
	if (p->state != LM_PLAYER_STOPPED) {
		int64_t to = (int64_t)p->position_ms + ms;
		if (to < 0)
			to = 0;
		if (p->length_ms && to > (int64_t)p->length_ms)
			to = (int64_t)p->length_ms;
		p->seek_ms = to;
		p->position_ms = (uint64_t)to;
	}
	pthread_mutex_unlock(&p->lock);
}

void lm_player_shuffle(lm_player *p, int on)
{
	pthread_mutex_lock(&p->lock);
	if (p->shuffle != !!on) {
		p->shuffle = !!on;
		reorder(p);
	}
	pthread_mutex_unlock(&p->lock);
}

void lm_player_status_get(lm_player *p, lm_player_status *status)
{
	pthread_mutex_lock(&p->lock);
	status->state = p->state;
	status->track = p->state == LM_PLAYER_STOPPED || p->count == 0 ? -1 : p->order[p->at];
	status->count = p->count;
	status->position_ms = p->position_ms;
	status->length_ms = p->length_ms;
	status->shuffle = p->shuffle;
	status->generation = p->generation;
	snprintf(status->error, sizeof status->error, "%s", p->error);
	pthread_mutex_unlock(&p->lock);
}

void lm_player_samples(lm_player *p, float *out, size_t count)
{
	if (count > LM_PLAYER_TAP)
		count = LM_PLAYER_TAP;
	pthread_mutex_lock(&p->lock);
	const int silent = p->state != LM_PLAYER_PLAYING;
	size_t from = (p->tap_at + LM_PLAYER_TAP - count) % LM_PLAYER_TAP;
	for (size_t i = 0; i < count; i++) {
		out[i] = silent ? 0.0f : p->tap[from];
		from = (from + 1) % LM_PLAYER_TAP;
	}
	pthread_mutex_unlock(&p->lock);
}
