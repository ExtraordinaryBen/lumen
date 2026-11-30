#ifndef LM_VISUAL_H
#define LM_VISUAL_H

#include <stddef.h>
#include <stdint.h>

/* The music's visualizer, Lumen's own, after Milkdrop's way of working: each frame is the last one warped (zoomed,
 * turned and rippled through a coarse mesh, the bass pushing it) and faded, with the sound drawn over it, as a
 * waveform, a ring or a spectrum. Presets set how. It's drawn in software, small, and scaled up on screen, so every
 * renderer shows it the same (docs/MUSIC.md, "Visualizer"). */

enum {
	LM_VISUAL_WIDTH = 256,
	LM_VISUAL_HEIGHT = 144,
	/* The samples a frame takes, the latest played. */
	LM_VISUAL_SAMPLES = 1024,
};

typedef struct lm_visual lm_visual;

lm_visual *lm_visual_open(void);
void lm_visual_close(lm_visual *visual);
/* The next frame from the latest samples (mono, LM_VISUAL_SAMPLES of them, -1 to 1), at now_ms: opaque RGBA,
 * LM_VISUAL_WIDTH by LM_VISUAL_HEIGHT, rows top first. It lasts until the next call. */
const uint8_t *lm_visual_frame(lm_visual *visual, const float *samples, uint64_t now_ms);
/* The preset moved on by `by` (back for a negative number), and its name. */
void lm_visual_preset(lm_visual *visual, int by);
const char *lm_visual_preset_name(const lm_visual *visual);
int lm_visual_preset_count(void);

#endif
