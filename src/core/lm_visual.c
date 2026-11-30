#include "lm_visual.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

enum {
	W = LM_VISUAL_WIDTH,
	H = LM_VISUAL_HEIGHT,
	/* The warp is worked out at the mesh's points and blended between them, as Milkdrop's is. */
	MESH_X = 32,
	MESH_Y = 18,
	FFT = 512,
};

typedef enum wave_kind { WAVE_LINE, WAVE_RING, WAVE_BARS, WAVE_DOTS } wave_kind;

typedef struct preset {
	const char *name;
	/* Each frame: zoomed in by zoom (above 1) or out, more by the bass times zoom_bass; turned by rotation radians,
	 * swaying by sway; rippled by ripple across the picture, ripple_freq waves of it. */
	float zoom, zoom_bass, rotation, sway, ripple, ripple_freq;
	/* How much of the last frame stays, out of 256. */
	int decay;
	/* Left mirrored onto right, for a kaleidoscope. */
	int mirror;
	wave_kind wave;
	/* How big the sound is drawn, how fast its colour goes round, and the hue it starts at (0 to 1). */
	float wave_size, hue_speed, hue;
} preset;

static const preset PRESETS[] = {
	{ "Tunnel", 1.035f, 0.08f, 0.010f, 0.010f, 0.004f, 3.0f, 244, 0, WAVE_RING, 0.35f, 0.05f, 0.55f },
	{ "Ripple", 0.985f, -0.03f, 0.000f, 0.004f, 0.020f, 5.0f, 240, 0, WAVE_LINE, 0.45f, 0.08f, 0.10f },
	{ "Bloom", 1.010f, 0.12f, -0.020f, 0.020f, 0.008f, 2.0f, 248, 0, WAVE_DOTS, 0.50f, 0.12f, 0.85f },
	{ "Kaleidoscope", 1.020f, 0.06f, 0.025f, 0.030f, 0.012f, 4.0f, 246, 1, WAVE_LINE, 0.40f, 0.06f, 0.30f },
	{ "Spectrum", 0.975f, -0.04f, 0.000f, 0.006f, 0.006f, 3.0f, 238, 1, WAVE_BARS, 1.00f, 0.04f, 0.65f },
};
#define PRESET_COUNT ((int)(sizeof PRESETS / sizeof PRESETS[0]))

struct lm_visual {
	uint8_t *frames[2];
	int current;
	int preset;
	/* The bass, middle and treble now, and their averages over a few seconds, as Milkdrop's bass and bass_att. */
	float bands[3];
	float averages[3];
	float spectrum[FFT / 2];
	/* Where each mesh point takes its colour from, in 16.16 pixels. */
	int32_t mesh_x[(MESH_X + 1) * (MESH_Y + 1)];
	int32_t mesh_y[(MESH_X + 1) * (MESH_Y + 1)];
};

lm_visual *lm_visual_open(void)
{
	lm_visual *v = calloc(1, sizeof *v);
	if (v == NULL)
		return NULL;
	for (int i = 0; i < 2; i++) {
		v->frames[i] = calloc((size_t)W * H, 4);
		if (v->frames[i] == NULL) {
			lm_visual_close(v);
			return NULL;
		}
		for (size_t p = 0; p < (size_t)W * H; p++)
			v->frames[i][p * 4 + 3] = 255;
	}
	for (int b = 0; b < 3; b++)
		v->averages[b] = 0.01f;
	return v;
}

void lm_visual_close(lm_visual *v)
{
	if (v == NULL)
		return;
	free(v->frames[0]);
	free(v->frames[1]);
	free(v);
}

void lm_visual_preset(lm_visual *v, int by)
{
	v->preset = ((v->preset + by) % PRESET_COUNT + PRESET_COUNT) % PRESET_COUNT;
}

const char *lm_visual_preset_name(const lm_visual *v)
{
	return PRESETS[v->preset].name;
}

int lm_visual_preset_count(void)
{
	return PRESET_COUNT;
}

/* The FFT's tables, made once: the Hann window, each sample's bit-reversed place, and the twiddles. */
static float window[FFT], twiddle_re[FFT / 2], twiddle_im[FFT / 2];
static unsigned short reversed[FFT];

static void make_tables(void)
{
	if (window[FFT / 2] != 0.0f)
		return;
	for (int i = 0; i < FFT; i++) {
		window[i] = 0.5f - 0.5f * cosf(6.2831853f * (float)i / (FFT - 1));
		unsigned j = 0;
		for (unsigned bit = 1, k = (unsigned)i; bit < FFT; bit <<= 1, k >>= 1)
			j = (j << 1) | (k & 1);
		reversed[i] = (unsigned short)j;
	}
	for (int k = 0; k < FFT / 2; k++) {
		twiddle_re[k] = cosf(-6.2831853f * (float)k / FFT);
		twiddle_im[k] = sinf(-6.2831853f * (float)k / FFT);
	}
}

/* The spectrum of the latest FFT samples, Hann-windowed, as magnitudes. */
static void analyse(lm_visual *v, const float *samples)
{
	static float re[FFT], im[FFT];
	make_tables();
	const float *in = samples + LM_VISUAL_SAMPLES - FFT;
	for (int i = 0; i < FFT; i++) {
		re[reversed[i]] = in[i] * window[i];
		im[reversed[i]] = 0.0f;
	}
	for (int size = 2; size <= FFT; size <<= 1) {
		const int stride = FFT / size;
		for (int start = 0; start < FFT; start += size) {
			for (int k = 0; k < size / 2; k++) {
				const float wr = twiddle_re[k * stride], wi = twiddle_im[k * stride];
				const int a = start + k, b = a + size / 2;
				const float tr = re[b] * wr - im[b] * wi, ti = re[b] * wi + im[b] * wr;
				re[b] = re[a] - tr;
				im[b] = im[a] - ti;
				re[a] += tr;
				im[a] += ti;
			}
		}
	}
	for (int i = 0; i < FFT / 2; i++)
		v->spectrum[i] = sqrtf(re[i] * re[i] + im[i] * im[i]) / (float)(FFT / 4);
	/* Bins are 94 Hz at 48 kHz: the bass to about 375 Hz, the middle to 3 kHz, the treble above. */
	static const int edges[4] = { 1, 4, 32, FFT / 2 };
	for (int b = 0; b < 3; b++) {
		float sum = 0.0f;
		for (int i = edges[b]; i < edges[b + 1]; i++)
			sum += v->spectrum[i];
		v->bands[b] = sum / (float)(edges[b + 1] - edges[b]);
		v->averages[b] = v->averages[b] * 0.98f + v->bands[b] * 0.02f;
		if (v->averages[b] < 0.0005f)
			v->averages[b] = 0.0005f;
	}
}

/* Each mesh point's source, from the preset and the music now. */
static void warp_mesh(lm_visual *v, const preset *p, float t)
{
	/* Above 1 when the bass is louder than it's been lately. */
	float kick = v->bands[0] / v->averages[0] - 1.0f;
	if (kick < 0.0f)
		kick = 0.0f;
	if (kick > 2.0f)
		kick = 2.0f;
	const float zoom = p->zoom + p->zoom_bass * kick;
	const float angle = p->rotation + p->sway * sinf(t * 0.7f);
	const float c = cosf(angle) / zoom, s = sinf(angle) / zoom;
	const float aspect = (float)W / (float)H;
	for (int my = 0; my <= MESH_Y; my++) {
		for (int mx = 0; mx <= MESH_X; mx++) {
			/* -1 to 1 across, and across the height as much as the width's, so the picture turns round. */
			float u = (float)mx / MESH_X * 2.0f - 1.0f;
			float y = ((float)my / MESH_Y * 2.0f - 1.0f) / aspect;
			if (p->mirror && u > 0.0f)
				u = -u;
			float su = u * c - y * s;
			float sy = u * s + y * c;
			su += p->ripple * sinf(sy * p->ripple_freq * 3.0f + t * 1.1f);
			sy += p->ripple * cosf(su * p->ripple_freq * 3.0f + t * 0.9f);
			const float px = (su + 1.0f) * 0.5f * (float)(W - 1);
			const float py = (sy * aspect + 1.0f) * 0.5f * (float)(H - 1);
			v->mesh_x[my * (MESH_X + 1) + mx] = (int32_t)(px * 65536.0f);
			v->mesh_y[my * (MESH_X + 1) + mx] = (int32_t)(py * 65536.0f);
		}
	}
}

/* The last frame through the mesh into this one, faded. */
static void warp(lm_visual *v, const preset *p, const uint8_t *from, uint8_t *to)
{
	const int cell_w = W / MESH_X, cell_h = H / MESH_Y;
	for (int y = 0; y < H; y++) {
		const int my = y / cell_h < MESH_Y ? y / cell_h : MESH_Y - 1;
		const int32_t fy = (int32_t)(((y - my * cell_h) << 16) / cell_h);
		for (int x = 0; x < W; x++) {
			const int mx = x / cell_w < MESH_X ? x / cell_w : MESH_X - 1;
			const int32_t fx = (int32_t)(((x - mx * cell_w) << 16) / cell_w);
			const int i = my * (MESH_X + 1) + mx;
			/* The point's source, blended from its cell's corners, in 16.16. */
			const int64_t top_x = v->mesh_x[i] + (((int64_t)(v->mesh_x[i + 1] - v->mesh_x[i]) * fx) >> 16);
			const int64_t bottom_x = v->mesh_x[i + MESH_X + 1] +
				(((int64_t)(v->mesh_x[i + MESH_X + 2] - v->mesh_x[i + MESH_X + 1]) * fx) >> 16);
			const int64_t top_y = v->mesh_y[i] + (((int64_t)(v->mesh_y[i + 1] - v->mesh_y[i]) * fx) >> 16);
			const int64_t bottom_y = v->mesh_y[i + MESH_X + 1] +
				(((int64_t)(v->mesh_y[i + MESH_X + 2] - v->mesh_y[i + MESH_X + 1]) * fx) >> 16);
			int64_t sx = top_x + (((bottom_x - top_x) * fy) >> 16);
			int64_t sy = top_y + (((bottom_y - top_y) * fy) >> 16);
			if (sx < 0)
				sx = 0;
			if (sy < 0)
				sy = 0;
			if (sx > (int64_t)(W - 1) << 16)
				sx = (int64_t)(W - 1) << 16;
			if (sy > (int64_t)(H - 1) << 16)
				sy = (int64_t)(H - 1) << 16;
			const int x0 = (int)(sx >> 16), y0 = (int)(sy >> 16);
			const int x1 = x0 + 1 < W ? x0 + 1 : x0, y1 = y0 + 1 < H ? y0 + 1 : y0;
			const unsigned ax = (unsigned)(sx & 0xFFFF) >> 8, ay = (unsigned)(sy & 0xFFFF) >> 8;
			const uint8_t *a = from + ((size_t)y0 * W + (size_t)x0) * 4, *b = from + ((size_t)y0 * W + (size_t)x1) * 4;
			const uint8_t *c = from + ((size_t)y1 * W + (size_t)x0) * 4, *d = from + ((size_t)y1 * W + (size_t)x1) * 4;
			uint8_t *out = to + ((size_t)y * W + (size_t)x) * 4;
			for (int ch = 0; ch < 3; ch++) {
				const unsigned top = a[ch] * (256 - ax) + b[ch] * ax;
				const unsigned bottom = c[ch] * (256 - ax) + d[ch] * ax;
				const unsigned value = (top * (256 - ay) + bottom * ay) >> 16;
				out[ch] = (uint8_t)((value * (unsigned)p->decay) >> 8);
			}
			out[3] = 255;
		}
	}
}

static void hue_to_rgb(float hue, uint8_t rgb[3])
{
	hue -= floorf(hue);
	const float h = hue * 6.0f;
	const int sector = (int)h;
	const float f = h - (float)sector;
	float r = 1, g = 1, b = 1;
	switch (sector) {
	case 0: r = 1; g = f; b = 0; break;
	case 1: r = 1 - f; g = 1; b = 0; break;
	case 2: r = 0; g = 1; b = f; break;
	case 3: r = 0; g = 1 - f; b = 1; break;
	case 4: r = f; g = 0; b = 1; break;
	default: r = 1; g = 0; b = 1 - f; break;
	}
	rgb[0] = (uint8_t)(r * 255.0f);
	rgb[1] = (uint8_t)(g * 255.0f);
	rgb[2] = (uint8_t)(b * 255.0f);
}

/* A dot of colour added at x, y, two pixels wide. */
static void plot(uint8_t *frame, int x, int y, const uint8_t rgb[3])
{
	for (int dy = 0; dy < 2; dy++) {
		for (int dx = 0; dx < 2; dx++) {
			const int px = x + dx, py = y + dy;
			if (px < 0 || py < 0 || px >= W || py >= H)
				continue;
			uint8_t *out = frame + ((size_t)py * W + (size_t)px) * 4;
			for (int ch = 0; ch < 3; ch++) {
				const unsigned sum = out[ch] + rgb[ch];
				out[ch] = (uint8_t)(sum > 255 ? 255 : sum);
			}
		}
	}
}

static void line(uint8_t *frame, int x0, int y0, int x1, int y1, const uint8_t rgb[3])
{
	const int dx = abs(x1 - x0), dy = -abs(y1 - y0);
	const int sx = x0 < x1 ? 1 : -1, sy = y0 < y1 ? 1 : -1;
	int err = dx + dy;
	for (int steps = 0; steps < W + H; steps++) {
		plot(frame, x0, y0, rgb);
		if (x0 == x1 && y0 == y1)
			break;
		const int e2 = 2 * err;
		if (e2 >= dy) {
			err += dy;
			x0 += sx;
		}
		if (e2 <= dx) {
			err += dx;
			y0 += sy;
		}
	}
}

/* The sound over the frame, as the preset draws it. */
static void draw_wave(lm_visual *v, const preset *p, const float *samples, float t, uint8_t *frame)
{
	uint8_t rgb[3];
	hue_to_rgb(p->hue + t * p->hue_speed, rgb);
	const float size = p->wave_size * (1.0f + 0.5f * (v->bands[1] / v->averages[1] - 1.0f));
	const float *s = samples + LM_VISUAL_SAMPLES - W * 2;
	switch (p->wave) {
	case WAVE_LINE: {
		int last_y = 0;
		for (int x = 0; x < W; x++) {
			const float sample = (s[x * 2] + s[x * 2 + 1]) * 0.5f;
			const int y = (int)((float)H * 0.5f + sample * size * (float)H);
			if (x > 0)
				line(frame, x - 1, last_y, x, y, rgb);
			last_y = y;
		}
		break;
	}
	case WAVE_RING: {
		const float radius = (float)H * 0.25f;
		int last_x = 0, last_y = 0, first_x = 0, first_y = 0;
		for (int i = 0; i < 128; i++) {
			const float angle = 6.2831853f * (float)i / 128.0f;
			const float r = radius * (1.0f + s[i * 4] * size * 2.0f);
			const int x = (int)((float)W * 0.5f + cosf(angle) * r);
			const int y = (int)((float)H * 0.5f + sinf(angle) * r);
			if (i > 0)
				line(frame, last_x, last_y, x, y, rgb);
			else
				first_x = x, first_y = y;
			last_x = x;
			last_y = y;
		}
		line(frame, last_x, last_y, first_x, first_y, rgb);
		break;
	}
	case WAVE_BARS: {
		/* The spectrum in bars spaced as the ear hears it, the bass in the middle and the treble out to each side, each
		 * bar up and down from the middle, against the middle's level lately so quiet music fills it too. */
		const int bars = W / 8;
		const float scale = size * 0.25f / sqrtf(v->averages[1] + v->averages[0]);
		for (int i = 0; i < bars; i++) {
			const int from = 1 + (int)powf(FFT / 2 - 1, (float)i / (float)bars);
			const int to = 1 + (int)powf(FFT / 2 - 1, (float)(i + 1) / (float)bars);
			float peak = 0.0f;
			for (int bin = from; bin <= to && bin < FFT / 2; bin++)
				peak = v->spectrum[bin] > peak ? v->spectrum[bin] : peak;
			float level = sqrtf(peak) * scale;
			if (level > 1.0f)
				level = 1.0f;
			const int half = (int)(level * (float)H * 0.45f);
			for (int side = -1; side <= 1; side += 2) {
				const int x = W / 2 + side * (i * 4 + 2);
				line(frame, x, H / 2 - half, x, H / 2 + half, rgb);
				line(frame, x + side, H / 2 - half, x + side, H / 2 + half, rgb);
			}
		}
		break;
	}
	case WAVE_DOTS:
		for (int i = 0; i < 96; i++) {
			const float angle = 6.2831853f * (float)i / 96.0f + t * 0.5f;
			const float r = (float)H * 0.2f + fabsf(s[i * 5]) * size * (float)H;
			plot(frame, (int)((float)W * 0.5f + cosf(angle) * r * 1.4f), (int)((float)H * 0.5f + sinf(angle) * r),
				rgb);
		}
		break;
	}
}

const uint8_t *lm_visual_frame(lm_visual *v, const float *samples, uint64_t now_ms)
{
	const preset *p = &PRESETS[v->preset];
	const float t = (float)(now_ms % 3600000) / 1000.0f;
	analyse(v, samples);
	warp_mesh(v, p, t);
	const uint8_t *from = v->frames[v->current];
	uint8_t *to = v->frames[!v->current];
	warp(v, p, from, to);
	draw_wave(v, p, samples, t, to);
	v->current = !v->current;
	return to;
}
