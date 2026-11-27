// The RmlUi trial on the console (src/trial, docs/RMLUI_TRIAL.md): lumen_trial.xex, beside lumen.xex, drawing
// game:\trial\trial.rml through RmlUi with the GPU renderer (render_xsdk.cpp). Games come from lumen.ini's scan lines,
// or Lumen's default folders. Back ends it. Its log is beside the .xex.
#include <cstdio>
#include <cstring>
#include <ctime>
#include <malloc.h>
#include <string>
#include <vector>

#include "render_xsdk.h"
#include "trial.h"

#include "xsdk/gpu.h"
#include "xsdk/kernel.h"
#include "xsdk/log.h"
#include "xsdk/present.h"
#include "xsdk/text.h"

extern "C" {
#include "lm_app.h"
#include "xbox_platform.h"
}

namespace {

constexpr uint32_t BUFFERS = 2;
constexpr uint32_t SWAP_INTERVAL = 1;
// The Guide's first opening held a frame up 2.7 s (xsdk docs/HARDWARE.md, "The Guide, milestone 37").
constexpr uint32_t BEGIN_TIMEOUT_MS = 5000;
constexpr uint32_t BACKGROUND = 0xFF0E1420;
constexpr uint64_t ERROR_SHOWN_MS = 8000;
constexpr const char* BASE = "game:\\";
const char* const DEFAULT_ROOTS[] = { "hdd:\\Games", "hdd:\\Apps", "usb0:\\Games", "usb1:\\Games" };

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

// lumen.ini's "scan = <folder>" lines, as Lumen reads them (src/core/lm_app.c); Lumen's defaults without any.
std::vector<std::string> scan_roots()
{
	std::vector<std::string> roots;
	FILE* file = fopen("game:\\lumen.ini", "r");
	char line[600];
	while (file && fgets(line, sizeof line, file)) {
		char* p = line;
		while (*p == ' ' || *p == '\t')
			p++;
		if (strncmp(p, "scan", 4) != 0)
			continue;
		p += 4;
		while (*p == ' ' || *p == '\t')
			p++;
		if (*p++ != '=')
			continue;
		while (*p == ' ' || *p == '\t')
			p++;
		size_t length = strlen(p);
		while (length > 0 && (p[length - 1] == '\n' || p[length - 1] == '\r' || p[length - 1] == ' ' || p[length - 1] == '\t'))
			length--;
		if (length > 0)
			roots.emplace_back(p, length);
	}
	if (file)
		fclose(file);
	if (roots.empty())
		roots.assign(std::begin(DEFAULT_ROOTS), std::end(DEFAULT_ROOTS));
	return roots;
}

// A message in xsdk's bitmap font for a while, when RmlUi couldn't start.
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
		xsdk_text_draw(80, 80, 2, 0xFFE05555, "The RmlUi trial didn't start");
		xsdk_text_draw(80, 140, 2, 0xFFDFE6EE, message);
		xsdk_text_draw(80, 200, 2, 0xFFDFE6EE, "Its log, lumen_trial.log or as xsdk names it, says why.");
		xsdk_gpu_resolve(address, width, height, BACKGROUND);
		xsdk_present_end();
	}
	xsdk_text_close();
}

} // namespace

int main()
{
	lm_log("trial: Lumen's RmlUi trial; log %s", xsdk_log_path() ? xsdk_log_path() : "(none)");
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
	lm_log("trial: display %ux%u", (unsigned)width, (unsigned)height);
	// One frame cleared first, so the first shown isn't what eDRAM held.
	uint32_t address;
	if (NT_SUCCESS(xsdk_present_begin(&address, BEGIN_TIMEOUT_MS))) {
		xsdk_gpu_set_target(width, height);
		xsdk_gpu_resolve(address, width, height, BACKGROUND);
		xsdk_present_end();
	}

	const std::vector<std::string> roots = scan_roots();
	std::vector<const char*> root_names;
	for (const std::string& root : roots)
		root_names.push_back(root.c_str());
	const lumen::TrialPlatform platform = { BASE, root_names.data(), root_names.size(), now_us, memory };
	static lumen::Trial trial;
	if (!render.Open(width, height) || !trial.Init(render, (int)width, (int)height, platform)) {
		show_error(width, height, "RmlUi, its fonts or trial\\trial.rml failed.");
		trial.Shutdown();
		render.Close();
		xsdk_present_close();
		xsdk_gpu_close();
		return 1;
	}

	uint64_t last_start = now_us();
	for (bool running = true; running;) {
		const uint64_t start = now_us();
		running = trial.Update(lm_now_ms(), xbox_read_buttons());
		const uint64_t updated = now_us();
		status = xsdk_present_begin(&address, BEGIN_TIMEOUT_MS);
		if (!NT_SUCCESS(status)) {
			lm_log("xsdk_present_begin failed: 0x%08X", (unsigned)status);
			break;
		}
		const uint64_t began = now_us();
		xsdk_gpu_set_target(width, height);
		render.Begin();
		trial.Render();
		const uint64_t rendered = now_us();
		// The resolve shows what was drawn and clears eDRAM for the next frame.
		xsdk_gpu_resolve(address, width, height, BACKGROUND);
		render.End(xsdk_gpu_fence());
		xsdk_present_end();
		trial.Record(lm_now_ms(), { updated - start, rendered - began, start - last_start });
		last_start = start;
	}
	lm_log("trial: ending");
	trial.Shutdown();
	render.Close();
	xsdk_present_close();
	xsdk_gpu_close();
	lm_log("trial: done");
	return 0;
}
