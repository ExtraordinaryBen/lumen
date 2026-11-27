// Lumen on the console: the core (src/core) and its UI (src/ui/shell.cpp) drawn through RmlUi by the GPU renderer
// (render_xsdk.cpp). Runs from game:\, which holds ui\, lib\, plugins\ and lumen.ini beside lumen.xex. Its log is
// beside the .xex; platform.c has what the core asks of the console.
#include <cstdio>
#include <cstring>
#include <ctime>
#include <malloc.h>

#include "frame_log.h"
#include "render_xsdk.h"
#include "shell.h"

#include "xsdk/gpu.h"
#include "xsdk/kernel.h"
#include "xsdk/log.h"
#include "xsdk/present.h"
#include "xsdk/text.h"

extern "C" {
#include "lm_app.h"
#include "lm_platform.h"
#include "xbox_platform.h"
}

namespace {

constexpr uint32_t BUFFERS = 2;
constexpr uint32_t SWAP_INTERVAL = 1;
// The Guide's first opening held a frame up 2.7 s (xsdk docs/HARDWARE.md, "The Guide, milestone 37").
constexpr uint32_t BEGIN_TIMEOUT_MS = 5000;
// What the screen is cleared to under the page, the page's own background.
constexpr uint32_t BACKGROUND = 0xFF0E1420;
constexpr uint64_t ERROR_SHOWN_MS = 15000;
constexpr uint64_t LOG_EVERY_MS = 30000;

lumen::RenderXsdk render;

uint64_t now_us()
{
	struct timespec now;
	clock_gettime(CLOCK_MONOTONIC, &now);
	return (uint64_t)now.tv_sec * 1000000 + (uint64_t)now.tv_nsec / 1000;
}

void memory(char* text, size_t text_bytes)
{
	const struct mallinfo heap = mallinfo();
	MM_QUERY_STATISTICS_RESULT mm = {};
	mm.size = sizeof mm;
	const bool have_mm = NT_SUCCESS(MmQueryStatistics(&mm));
	const lumen::RenderXsdkStats gpu = render.Stats();
	snprintf(text, text_bytes,
		"heap %u KB in use; title memory %u MB free of %u MB; %zu textures, %zu KB; up to %u draws and %u KB a frame; %u draws "
		"skipped",
		(unsigned)(heap.uordblks / 1024), have_mm ? (unsigned)(mm.title.available_pages / 256) : 0u,
		have_mm ? (unsigned)(mm.title.total_virtual_memory_bytes >> 20) : 0u, gpu.textures, gpu.texture_bytes / 1024,
		(unsigned)gpu.peak_draws, (unsigned)(gpu.peak_bytes / 1024), (unsigned)gpu.skipped);
}

// A message in xsdk's bitmap font, when the UI couldn't start, until a button or a while has passed.
void show_error(uint32_t width, uint32_t height, const char* message)
{
	if (!NT_SUCCESS(xsdk_text_open()))
		return;
	const uint64_t until = lm_now_ms() + ERROR_SHOWN_MS;
	while (lm_now_ms() < until && !(xbox_read_buttons() & (LM_IN_A | LM_IN_B | LM_IN_BACK))) {
		uint32_t address;
		if (!NT_SUCCESS(xsdk_present_begin(&address, BEGIN_TIMEOUT_MS)))
			break;
		xsdk_gpu_set_target(width, height);
		xsdk_text_draw(80, 80, 2, 0xFFE05555, "Lumen's screen didn't start");
		xsdk_text_draw(80, 140, 2, 0xFFDFE6EE, message);
		xsdk_text_draw(80, 200, 2, 0xFFDFE6EE, "lumen.log, beside lumen.xex, says why.");
		xsdk_gpu_resolve(address, width, height, BACKGROUND);
		xsdk_present_end();
	}
	xsdk_text_close();
}

} // namespace

int main()
{
	lm_log("log: %s", xsdk_log_path() ? xsdk_log_path() : "(none)");
	NTSTATUS status = xsdk_gpu_open();
	if (!NT_SUCCESS(status)) {
		lm_log("xsdk_gpu_open failed: 0x%08X", (unsigned)status);
		return 1;
	}
	uint32_t width = 0, height = 0;
	status = xsdk_present_open(XSDK_DISPLAY_720P, BUFFERS, SWAP_INTERVAL, &width, &height);
	if (!NT_SUCCESS(status)) {
		lm_log("xsdk_present_open failed: 0x%08X", (unsigned)status);
		return 1;
	}
	lm_log("display %ux%u", (unsigned)width, (unsigned)height);
	// One frame cleared first, so the first shown isn't what eDRAM held.
	uint32_t address;
	if (NT_SUCCESS(xsdk_present_begin(&address, BEGIN_TIMEOUT_MS))) {
		xsdk_gpu_set_target(width, height);
		xsdk_gpu_resolve(address, width, height, BACKGROUND);
		xsdk_present_end();
	}

	static lm_app app;
	if (lm_app_init(&app, "game:\\") != 0) {
		lm_log("lumen didn't start");
		return 1;
	}
	static lumen::Shell shell;
	if (!render.Open(width, height) || !shell.Init(render, (int)width, (int)height, app)) {
		show_error(width, height, "RmlUi, the fonts in ui\\fonts or ui\\shell.rml failed.");
		shell.Shutdown();
		lm_app_free(&app);
		render.Close();
		xsdk_present_close();
		xsdk_gpu_close();
		return 1;
	}

	lumen::FrameLog frames(LOG_EVERY_MS);
	uint64_t last_start = now_us();
	for (;;) {
		const uint64_t start = now_us();
		const uint64_t now_ms = lm_now_ms();
		lm_app_frame(&app, now_ms, xbox_read_buttons());
		shell.Update(now_ms);
		const uint64_t updated = now_us();
		status = xsdk_present_begin(&address, BEGIN_TIMEOUT_MS);
		if (!NT_SUCCESS(status)) {
			lm_log("xsdk_present_begin failed: 0x%08X", (unsigned)status);
			break;
		}
		const uint64_t began = now_us();
		xsdk_gpu_set_target(width, height);
		render.Begin();
		shell.Render();
		const uint64_t rendered = now_us();
		// The resolve shows what was drawn and clears eDRAM for the next frame.
		xsdk_gpu_resolve(address, width, height, BACKGROUND);
		render.End(xsdk_gpu_fence());
		xsdk_present_end();
		if (frames.Add(now_ms, updated - start, rendered - began, start - last_start)) {
			char text[320], fonts[96];
			memory(text, sizeof text);
			shell.Describe(fonts, sizeof fonts);
			snprintf(text + strlen(text), sizeof text - strlen(text), "; %s", fonts);
			frames.Write(now_ms, text);
		}
		last_start = start;
	}
	shell.Shutdown();
	lm_app_free(&app);
	render.Close();
	xsdk_present_close();
	xsdk_gpu_close();
	return 0;
}
