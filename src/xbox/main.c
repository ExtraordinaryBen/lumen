/* Lumen on the console: xsdk's display, controllers and text drawing around the core (src/core). Runs from game:\,
 * which holds lib\, plugins\ and lumen.ini beside lumen.xex. Its log is game:\lumen.log; platform.c has what the
 * core asks of the console. */
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "xsdk/gpu.h"
#include "xsdk/present.h"
#include "xsdk/splash.h"
#include "xsdk/text.h"

#include "lm_app.h"
#include "lm_platform.h"
#include "xbox_platform.h"

enum {
	BUFFERS = 2,
	SWAP_INTERVAL = 1,
	/* The Guide's first opening held a frame up 2.7 s (xsdk docs/HARDWARE.md, "The Guide, milestone 37"). */
	BEGIN_TIMEOUT_MS = 5000,
	/* The largest scale xsdk's text takes. */
	MAX_SCALE = 8,
};

/* The canvas on xsdk's text: a fill is the font's full block (U+2588) drawn large, clipped by the scissor. */

static void canvas_fill(void *context, int32_t x, int32_t y, int32_t w, int32_t h, uint32_t argb)
{
	(void)context;
	if (w <= 0 || h <= 0)
		return;
	const int32_t right = x + w > LM_SCREEN_W ? LM_SCREEN_W : x + w;
	const int32_t bottom = y + h > LM_SCREEN_H ? LM_SCREEN_H : y + h;
	if (x < 0)
		x = 0;
	if (y < 0)
		y = 0;
	if (right <= x || bottom <= y)
		return;
	uint32_t scale = (uint32_t)(bottom - y) / LM_CELL_H;
	scale = scale < 1 ? 1 : scale > MAX_SCALE ? MAX_SCALE : scale;
	const int32_t cell_w = LM_CELL_W * (int32_t)scale;
	const int32_t cell_h = LM_CELL_H * (int32_t)scale;
	const int32_t columns = (right - x + cell_w - 1) / cell_w;
	char row[3 * (LM_SCREEN_W / LM_CELL_W) + 1];
	int32_t used = 0;
	for (int32_t i = 0; i < columns && used + 3 < (int32_t)sizeof row; i++) {
		memcpy(row + used, "\xE2\x96\x88", 3);
		used += 3;
	}
	row[used] = '\0';
	xsdk_gpu_set_scissor((uint32_t)x, (uint32_t)y, (uint32_t)(right - x), (uint32_t)(bottom - y));
	for (int32_t top = y; top < bottom; top += cell_h)
		xsdk_text_draw(x, top, scale, argb, row);
	xsdk_gpu_set_scissor(0, 0, LM_SCREEN_W, LM_SCREEN_H);
}

static void canvas_text(void *context, int32_t x, int32_t y, uint32_t scale, uint32_t argb, const char *utf8)
{
	(void)context;
	xsdk_text_draw(x, y, scale, argb, utf8);
}

static bool present_frame(lm_app *app, uint32_t width, uint32_t height)
{
	static const lm_canvas canvas = { NULL, canvas_fill, canvas_text };
	uint32_t address;
	const NTSTATUS status = xsdk_present_begin(&address, BEGIN_TIMEOUT_MS);
	if (!NT_SUCCESS(status)) {
		lm_log("xsdk_present_begin failed: 0x%08X", (unsigned)status);
		return false;
	}
	xsdk_gpu_set_target(width, height);
	if (app)
		lm_app_draw(app, &canvas);
	/* The resolve shows what was drawn and clears eDRAM for the next frame. */
	xsdk_gpu_resolve(address, width, height, lm_app_background());
	xsdk_present_end();
	return true;
}

int main(void)
{
	NTSTATUS status = xsdk_gpu_open();
	if (!NT_SUCCESS(status)) {
		lm_log("xsdk_gpu_open failed: 0x%08X", (unsigned)status);
		return 1;
	}
	uint32_t width = 0;
	uint32_t height = 0;
	status = xsdk_present_open(XSDK_DISPLAY_720P, BUFFERS, SWAP_INTERVAL, &width, &height);
	if (!NT_SUCCESS(status)) {
		lm_log("xsdk_present_open failed: 0x%08X", (unsigned)status);
		return 1;
	}
	status = xsdk_text_open();
	if (!NT_SUCCESS(status)) {
		lm_log("xsdk_text_open failed: 0x%08X", (unsigned)status);
		return 1;
	}
	lm_log("display %ux%u", (unsigned)width, (unsigned)height);
	/* One frame cleared before anything is drawn, so the first shown isn't what eDRAM held. */
	present_frame(NULL, width, height);

	static lm_app app;
	if (lm_app_init(&app, "game:\\") != 0) {
		lm_log("lumen didn't start");
		return 1;
	}
	while (present_frame(&app, width, height))
		lm_app_frame(&app, lm_now_ms(), xbox_read_buttons());
	lm_app_free(&app);
	xsdk_text_close();
	xsdk_present_close();
	xsdk_gpu_close();
	return 0;
}
