// Lumen on the console: the core (src/core) and its UI (src/ui/shell.cpp) drawn through RmlUi by the GPU renderer
// (render_xsdk.cpp). Runs from game:\, which holds ui\, lib\, plugins\ and lumen.ini beside lumen.xex. Its log is
// beside the .xex; platform.c has what the core asks of the console.
#include <cstdio>
#include <sys/stat.h>
#include <cerrno>
#include <cstring>
#include <strings.h>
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
#include "xsdk/texture.h"
#include "xsdk/xam.h"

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
// The start-up banner's colours: the page's accent, and its dim text.
constexpr uint32_t BANNER_NAME = 0xFF4FC3B0;
constexpr uint32_t BANNER_TEXT = 0xFF8A97A8;
constexpr uint32_t BANNER_NAME_SCALE = 6;
constexpr uint32_t BANNER_TEXT_SCALE = 2;
constexpr uint64_t ERROR_SHOWN_MS = 15000;
constexpr uint64_t LOG_EVERY_MS = 30000;
// Anti-aliasing: the page drawn at this many samples a pixel, which smooths every edge RmlUi draws (rounded corners,
// borders, scaled covers). 1280x720 at 4 samples doesn't fit eDRAM, so the frame goes in bands (xsdk's tiled passes):
// its draws recorded once and run for each band, each band's samples averaged into its rows of the front buffer.
constexpr uint32_t SAMPLES = 4;
// The recording's room to start with, in dwords; doubled when a frame outgrows it.
constexpr uint32_t COMMAND_DWORDS = 256 * 1024;
// The frame whose background pixel is read back once and logged, as a check that the bands reach the front buffer as
// the untiled resolve does.
constexpr uint32_t CHECK_FRAME = 120;

lumen::RenderXsdk render;

// The frame's tiled pass, when the console takes it.
struct Smoothing {
	XsdkTiling tiling = {};
	XsdkCommandBuffer commands = {};
	uint32_t bands = 0;
	float clear[4] = {};
	bool on = false;
};
Smoothing smoothing;

void smoothing_open(uint32_t width, uint32_t height)
{
	XsdkTiling& t = smoothing.tiling;
	t.width = width;
	t.height = height;
	t.samples = SAMPLES;
	t.targets[0].format = XSDK_TARGET_8_8_8_8;
	t.count = 1;
	smoothing.bands = xsdk_gpu_tiling_bands(&t);
	for (int c = 0; c < 4; c++)
		smoothing.clear[c] = (float)((BACKGROUND >> (c == 3 ? 24 : 16 - 8 * c)) & 0xFF) / 255.0f;
	smoothing.on = smoothing.bands > 0 && NT_SUCCESS(xsdk_gpu_command_buffer_create(&smoothing.commands, COMMAND_DWORDS));
	if (smoothing.on)
		lm_log("render: %ux anti-aliasing, in %u bands", (unsigned)SAMPLES, (unsigned)smoothing.bands);
	else
		lm_log("render: no anti-aliasing: %ux%u at %u samples can't be tiled", (unsigned)width, (unsigned)height,
			(unsigned)SAMPLES);
}

// The front buffer at address as a tiled texture of its size. The display reads its bytes blue, green, red, alpha, as
// xsdk_gpu_resolve writes them, so a tiled pass resolves into it as B8G8R8A8 (xsdk docs/HARDWARE.md, "Byte-order
// resolves"); resolved as A8R8G8B8 the screen lost its green. It's read back as A8R8G8B8 (read_pixel).
XsdkTexture front_buffer(uint32_t address, uint32_t width, uint32_t height, uint32_t format)
{
	XsdkTexture texture = {};
	xsdk_texture_init(&texture, format, width, height, 1, true);
	xsdk_texture_attach(&texture, xsdk_present_pixels(address));
	return texture;
}

// The page drawn into the front buffer at address: in bands at SAMPLES samples while smoothing is on, else at one,
// as before. A frame that outgrows the recording is drawn at one sample, and the next has twice the room.
template <typename Draw> void draw_frame(uint32_t address, uint32_t width, uint32_t height, Draw draw)
{
	if (smoothing.on) {
		const XsdkTexture front = front_buffer(address, width, height, XSDK_FORMAT_B8G8R8A8);
		XsdkTileResolve resolve = {};
		resolve.target = 0;
		resolve.texture = &front;
		memcpy(resolve.clear_rgba, smoothing.clear, sizeof resolve.clear_rgba);
		if (NT_SUCCESS(xsdk_gpu_begin_tiles(&smoothing.tiling, &smoothing.commands))) {
			draw();
			const NTSTATUS status = xsdk_gpu_end_tiles(&resolve, 1);
			if (NT_SUCCESS(status))
				return;
			const uint32_t grown = smoothing.commands.capacity_dwords * 2;
			lm_log("render: a frame outgrew %u dwords of recording (0x%08X); %u from the next",
				(unsigned)smoothing.commands.capacity_dwords, (unsigned)status, (unsigned)grown);
			xsdk_gpu_command_buffer_free(&smoothing.commands);
			smoothing.on = NT_SUCCESS(xsdk_gpu_command_buffer_create(&smoothing.commands, grown));
		}
	}
	xsdk_gpu_set_target(width, height);
	draw();
	// The resolve shows what was drawn and clears eDRAM for the next frame.
	xsdk_gpu_resolve(address, width, height, BACKGROUND);
}

// The front buffer's pixel at (x, y) once the GPU has finished it, as 0xAARRGGBB.
uint32_t read_pixel(uint32_t address, uint32_t width, uint32_t height, uint32_t x, uint32_t y)
{
	const XsdkTexture front = front_buffer(address, width, height, XSDK_FORMAT_A8R8G8B8);
	static uint32_t row[1920];
	if (width > sizeof row / sizeof row[0])
		return 0;
	xsdk_texture_download_rows(&front, 0, y, 1, row, width * 4);
	// A front buffer's words read so are 0xBBGGRRAA (xsdk docs/GUIDE.md, "Reading a frame back").
	const uint32_t w = row[x];
	return (w & 0xFF) << 24 | ((w >> 8) & 0xFF) << 16 | ((w >> 16) & 0xFF) << 8 | (w >> 24);
}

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

// One line of text centred across the screen at y.
void draw_centred(uint32_t width, int32_t y, uint32_t scale, uint32_t argb, const char* text)
{
	uint32_t text_width = 0, text_height = 0;
	xsdk_text_measure(text, scale, &text_width, &text_height);
	xsdk_text_draw((int32_t)(width - text_width) / 2, y, scale, argb, text);
}

// eDRAM cleared at address, the frame being made, before anything is drawn. A resolve copies eDRAM out and only then
// clears it, so a title's first frame would show what eDRAM held when it started, the dashboard's leftovers: in the
// first banner, its colours below a line of the screen. The frame's own resolve then overwrites what this one wrote. The
// target is set again after it, as drawing after a resolve without one hangs the GPU, which xsdk asserts against.
void clear_edram(uint32_t address, uint32_t width, uint32_t height)
{
	static bool cleared = false;
	if (cleared)
		return;
	cleared = true;
	xsdk_gpu_resolve(address, width, height, BACKGROUND);
	xsdk_gpu_set_target(width, height);
}

// The start-up banner, in xsdk's bitmap font while RmlUi isn't up yet: Lumen's name and what it's doing, shown until
// the next frame is presented, which is the banner again with the next step, or the page.
void show_banner(uint32_t width, uint32_t height, const char* doing)
{
	uint32_t address;
	if (!NT_SUCCESS(xsdk_present_begin(&address, BEGIN_TIMEOUT_MS)))
		return;
	xsdk_gpu_set_target(width, height);
	clear_edram(address, width, height);
	const int32_t middle = (int32_t)height / 2;
	draw_centred(width, middle - (int32_t)(XSDK_TEXT_CELL_HEIGHT * BANNER_NAME_SCALE), BANNER_NAME_SCALE, BANNER_NAME,
		"Lumen");
	draw_centred(width, middle + 24, BANNER_TEXT_SCALE, BANNER_TEXT, doing);
	xsdk_gpu_resolve(address, width, height, BACKGROUND);
	xsdk_present_end();
	lm_log("start: %s", doing);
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

// Whether two files hold the same bytes.
bool same_file(const char* a, const char* b)
{
	FILE* left = fopen(a, "rb");
	FILE* right = fopen(b, "rb");
	bool same = left && right;
	static char left_buffer[64 * 1024], right_buffer[64 * 1024];
	while (same) {
		const size_t got = fread(left_buffer, 1, sizeof left_buffer, left);
		same = fread(right_buffer, 1, sizeof right_buffer, right) == got && memcmp(left_buffer, right_buffer, got) == 0;
		if (got < sizeof left_buffer)
			break;
	}
	if (left)
		fclose(left);
	if (right)
		fclose(right);
	return same;
}

bool copy_file(const char* from, const char* to)
{
	FILE* in = fopen(from, "rb");
	FILE* out = in ? fopen(to, "wb") : nullptr;
	bool ok = in && out;
	static char buffer[64 * 1024];
	while (ok) {
		const size_t got = fread(buffer, 1, sizeof buffer, in);
		ok = fwrite(buffer, 1, got, out) == got;
		if (got < sizeof buffer)
			break;
	}
	ok = ok && in && !ferror(in);
	if (in)
		fclose(in);
	if (out && fclose(out) != 0)
		ok = false;
	return ok;
}

// A new build sent over the network (src/core/lm_dev.c) is lumen-update.xex, as lumen.xex can't be replaced while it
// runs. Started as lumen-update.xex, it copies itself over lumen.xex, which isn't running now, and starts that. Started
// as lumen.xex, a lumen-update.xex the same as it is one put in place, and goes; one that isn't is a build not started
// yet (Lumen was started from the dashboard since it came), and starts. Returns only to run on as Lumen.
void finish_update()
{
	static const char UPDATE[] = "game:\\lumen-update.xex", MAIN[] = "game:\\lumen.xex", PART[] = "game:\\lumen.xex.part";
	const char* image = ExLoadedImageName ? ExLoadedImageName : "";
	const char* name = strrchr(image, '\\');
	name = name ? name + 1 : image;
	struct stat info;
	if (strcasecmp(name, "lumen-update.xex") == 0) {
		remove(PART);
		if (copy_file(UPDATE, PART) && (remove(MAIN), rename(PART, MAIN) == 0)) {
			lm_log("update: lumen.xex replaced by the new build; starting it");
			xsdk_launch(MAIN, nullptr, 0);
			lm_log("update: lumen.xex wouldn't start: %s", strerror(errno));
		} else {
			remove(PART);
			lm_log("update: lumen.xex couldn't be replaced; running as lumen-update.xex");
		}
		return;
	}
	if (stat(UPDATE, &info) != 0)
		return;
	if (same_file(UPDATE, MAIN)) {
		remove(UPDATE);
		lm_log("update: the new build is in place");
		return;
	}
	lm_log("update: a new build hasn't been started yet; starting it");
	xsdk_launch(UPDATE, nullptr, 0);
	lm_log("update: lumen-update.xex wouldn't start: %s", strerror(errno));
}

} // namespace

// Registered first, so run last of exit's handlers and destructors: what comes after is xsdk closing the display and
// the GPU, then its "exit:" line.
void exit_logged()
{
	lm_log("exit: handlers and destructors done");
}

int main()
{
	lm_log("log: %s", xsdk_log_path() ? xsdk_log_path() : "(none)");
	atexit(exit_logged);
	finish_update();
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
	// The banner from the first frame until the page is ready; without the text, a frame of the background alone.
	const bool banner = NT_SUCCESS(xsdk_text_open());
	if (banner)
		show_banner(width, height, "Finding your games and plugins...");
	uint32_t address;
	if (!banner && NT_SUCCESS(xsdk_present_begin(&address, BEGIN_TIMEOUT_MS))) {
		xsdk_gpu_set_target(width, height);
		clear_edram(address, width, height);
		xsdk_gpu_resolve(address, width, height, BACKGROUND);
		xsdk_present_end();
	}

	static lm_app app;
	if (lm_app_init(&app, "game:\\") != 0) {
		lm_log("lumen didn't start");
		return 1;
	}
	if (banner)
		show_banner(width, height, "Loading the screen...");
	static lumen::Shell shell;
	const bool ui = render.Open(width, height) && shell.Init(render, (int)width, (int)height, app);
	// The banner stays on screen until the page's first frame replaces it; its text isn't needed after.
	if (banner)
		xsdk_text_close();
	if (!ui) {
		show_error(width, height, "RmlUi, the fonts in ui\\fonts or ui\\shell.rml failed.");
		shell.Shutdown();
		lm_app_free(&app);
		render.Close();
		xsdk_present_close();
		xsdk_gpu_close();
		return 1;
	}

	smoothing_open(width, height);
	lumen::FrameLog frames(LOG_EVERY_MS);
	uint64_t last_start = now_us();
	uint32_t frame_count = 0;
	for (;;) {
		const uint64_t start = now_us();
		const uint64_t now_ms = lm_now_ms();
		int left_trigger, right_trigger;
		xbox_read_triggers(&left_trigger, &right_trigger);
		lm_app_set_triggers(&app, left_trigger, right_trigger);
		lm_app_frame(&app, now_ms, xbox_read_buttons());
		shell.Update(now_ms);
		const uint64_t updated = now_us();
		status = xsdk_present_begin(&address, BEGIN_TIMEOUT_MS);
		if (!NT_SUCCESS(status)) {
			lm_log("xsdk_present_begin failed: 0x%08X", (unsigned)status);
			break;
		}
		const uint64_t began = now_us();
		draw_frame(address, width, height, [] {
			render.Begin();
			shell.Render();
		});
		const uint64_t rendered = now_us();
		const uint32_t fence = xsdk_gpu_fence();
		render.End(fence);
		if (++frame_count == CHECK_FRAME && NT_SUCCESS(xsdk_gpu_wait(fence, BEGIN_TIMEOUT_MS))) {
			const uint32_t corner = read_pixel(address, width, height, 5, 5);
			lm_log("render: the frame's corner pixel is %08X, %s", (unsigned)corner,
				corner == BACKGROUND ? "the background, as it should be" : "not the background: the screen's colours are wrong");
		}
		xsdk_present_end();
		if (frames.Add(now_ms, updated - start, rendered - began, start - last_start)) {
			char text[384], fonts[96];
			memory(text, sizeof text);
			shell.Describe(fonts, sizeof fonts);
			XsdkPresentStats present;
			xsdk_present_stats(&present);
			snprintf(text + strlen(text), sizeof text - strlen(text),
				"; %s; %u refreshes without a new frame, the longest wait for a buffer %u us", fonts, (unsigned)present.missed,
				(unsigned)present.longest_wait_us);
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
