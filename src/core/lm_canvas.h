#ifndef LM_CANVAS_H
#define LM_CANVAS_H

#include <stdint.h>

/* What the UI draws with, in pixels on a 1280x720 screen. The font is fixed width, LM_CELL_W by LM_CELL_H pixels at
 * scale 1 (xsdk's misc-fixed 10x20), so the UI measures text by counting characters. */

enum {
	LM_SCREEN_W = 1280,
	LM_SCREEN_H = 720,
	LM_CELL_W = 10,
	LM_CELL_H = 20,
};

typedef struct lm_canvas {
	void *context;
	/* A rectangle of colour argb (0xAARRGGBB), blended by its alpha. */
	void (*fill)(void *context, int32_t x, int32_t y, int32_t w, int32_t h, uint32_t argb);
	/* UTF-8 text with its top-left at (x, y), each character LM_CELL_W * scale wide. */
	void (*text)(void *context, int32_t x, int32_t y, uint32_t scale, uint32_t argb, const char *utf8);
} lm_canvas;

#endif
