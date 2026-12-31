// Lumen on the original Xbox: the core (src/core) and its UI (src/ui/shell.cpp) drawn through RmlUi by the NV2A renderer
// (render_pbkit.cpp), as src/xbox/main.cpp does on the 360. Runs from D:, the folder its XBE was started from, which holds
// ui\, lib\, plugins\ and lumen.ini beside default.xbe. Its log is D:\lumen.log; platform.c has what the core asks of
// the console.
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

#include <hal/debug.h>
#include <hal/video.h>
#include <hal/xbox.h>
#include <pbkit/pbkit.h>
#include <windows.h>

#include <SDL.h>

#include "frame_log.h"
#include "osk.h"
#include "render_pbkit.h"
#include "shell.h"
#include "ui_model.h"

extern "C" {
#include "lm_app.h"
#include "lm_platform.h"
void lm_ogxbox_mount_drives(void);
void lm_ogxbox_net_start(void);
int lm_ogxbox_text_wanted(const char **title, const char **initial, size_t *max_bytes);
void lm_ogxbox_text_done(const char *text);
}

namespace {

constexpr uint32_t BACKGROUND = 0xFF0E1420; // the page's own background
constexpr uint64_t ERROR_SHOWN_MS = 15000;
#if defined(LUMEN_OGXBOX_AUTOTEST) || defined(LUMEN_OGXBOX_MUSICTEST) || defined(LUMEN_OGXBOX_NAVTEST)
constexpr uint64_t LOG_EVERY_MS = 5000;
#else
constexpr uint64_t LOG_EVERY_MS = 30000;
#endif

// Microseconds, for timing the parts of a frame.
uint64_t now_us()
{
	static const uint64_t per_second = KeQueryPerformanceFrequency();
	return KeQueryPerformanceCounter() * 1000000u / per_second;
}

// Whether the buffer the next frame is drawn in is the one on the screen: the address the video output reads (PCRTC_START).
bool buffer_shown()
{
	const DWORD shown = *(volatile DWORD*)0xFD600800;
	return ((shown ^ (DWORD)pb_back_buffer()) & 0x03FFFFFF) == 0;
}

// 720p when the console's video settings allow it (the user turns HDTV modes on in the system settings), else 480.
void choose_video_mode()
{
	bool hd720 = false;
	VIDEO_MODE mode;
	void *position = nullptr;
	while (XVideoListModes(&mode, 0, 0, &position))
		if (mode.width == 1280 && mode.height == 720)
			hd720 = true;
	const int w = hd720 ? 1280 : 640, h = hd720 ? 720 : 480;
	if (!XVideoSetMode(w, h, 32, REFRESH_DEFAULT))
		lm_log("video: %dx%d refused", w, h);
}

// Controllers come and go: SDL tells us, and the buttons are read from whichever are open.
SDL_GameController *pads[4];

void pad_added(int index)
{
	for (SDL_GameController *&pad : pads)
		if (!pad) {
			pad = SDL_GameControllerOpen(index);
			return;
		}
}

void pad_removed(SDL_JoystickID id)
{
	for (SDL_GameController *&pad : pads)
		if (pad && SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(pad)) == id) {
			SDL_GameControllerClose(pad);
			pad = nullptr;
		}
}

// Every controller's buttons as lm_input bits; the d-pad and the left stick both move. White and Black are LB and RB.
uint32_t read_buttons(int *left_trigger, int *right_trigger)
{
	uint32_t held = 0;
	*left_trigger = *right_trigger = 0;
	for (SDL_GameController *pad : pads) {
		if (!pad)
			continue;
		const auto button = [pad](SDL_GameControllerButton b) { return SDL_GameControllerGetButton(pad, b) != 0; };
		const int x = SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_LEFTX);
		const int y = SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_LEFTY);
		constexpr int STICK = 16000;
		if (button(SDL_CONTROLLER_BUTTON_DPAD_UP) || y < -STICK) held |= LM_IN_UP;
		if (button(SDL_CONTROLLER_BUTTON_DPAD_DOWN) || y > STICK) held |= LM_IN_DOWN;
		if (button(SDL_CONTROLLER_BUTTON_DPAD_LEFT) || x < -STICK) held |= LM_IN_LEFT;
		if (button(SDL_CONTROLLER_BUTTON_DPAD_RIGHT) || x > STICK) held |= LM_IN_RIGHT;
		if (button(SDL_CONTROLLER_BUTTON_A)) held |= LM_IN_A;
		if (button(SDL_CONTROLLER_BUTTON_B)) held |= LM_IN_B;
		if (button(SDL_CONTROLLER_BUTTON_X)) held |= LM_IN_X;
		if (button(SDL_CONTROLLER_BUTTON_Y)) held |= LM_IN_Y;
		if (button(SDL_CONTROLLER_BUTTON_START)) held |= LM_IN_START;
		if (button(SDL_CONTROLLER_BUTTON_BACK)) held |= LM_IN_BACK;
		if (button(SDL_CONTROLLER_BUTTON_LEFTSHOULDER)) held |= LM_IN_LB;
		if (button(SDL_CONTROLLER_BUTTON_RIGHTSHOULDER)) held |= LM_IN_RB;
		const int lt = SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_TRIGGERLEFT) * 255 / 32767;
		const int rt = SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_TRIGGERRIGHT) * 255 / 32767;
		if (lt > *left_trigger) *left_trigger = lt;
		if (rt > *right_trigger) *right_trigger = rt;
	}
	return held;
}

#if defined(LUMEN_OGXBOX_AUTOTEST) || defined(LUMEN_OGXBOX_OSKTEST) || defined(LUMEN_OGXBOX_MUSICTEST)
void put32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }

// The back buffer, once the GPU has finished it, as a 24-bit BMP: the emulator's window can't be captured on Wayland,
// so the emulator test (tools in the DukeDash repo's history, docs/BUILDING.md) reads these out of the disk image.
void dump_frame(const char *path)
{
	while (pb_busy()) {}
	const int w = (int)pb_back_buffer_width(), h = (int)pb_back_buffer_height();
	const DWORD pitch = pb_back_buffer_pitch();
	const uint8_t *base = (const uint8_t *)pb_back_buffer();
	FILE *f = fopen(path, "wb");
	if (!f) {
		lm_log("dump: cannot open %s", path);
		return;
	}
	const int row_bytes = (w * 3 + 3) & ~3;
	uint8_t header[54] = { 'B', 'M' };
	put32(header + 2, (uint32_t)(54 + row_bytes * h)); put32(header + 10, 54); put32(header + 14, 40);
	put32(header + 18, (uint32_t)w); put32(header + 22, (uint32_t)h); header[26] = 1; header[28] = 24;
	put32(header + 34, (uint32_t)(row_bytes * h));
	fwrite(header, 1, 54, f);
	std::vector<uint8_t> row((size_t)row_bytes, 0);
	for (int y = h - 1; y >= 0; y--) {
		const uint32_t *src = (const uint32_t *)(base + (size_t)y * pitch);
		for (int x = 0; x < w; x++) {
			row[(size_t)x * 3] = src[x] & 0xff;
			row[(size_t)x * 3 + 1] = (src[x] >> 8) & 0xff;
			row[(size_t)x * 3 + 2] = (src[x] >> 16) & 0xff;
		}
		fwrite(row.data(), 1, (size_t)row_bytes, f);
	}
	fclose(f);
	lm_log("dump: wrote %s (%dx%d)", path, w, h);
}
#endif

#ifdef LUMEN_OGXBOX_AUTOTEST
// Buttons held at a frame of the self-test: right three times (to the last game), Y for its page, B back, then up five
// times to "Launch Test" (tools/ogxbox/testgame) and A, which starts it: its marker file, E:\\Games\\LaunchTest\\launched.txt,
// is how the test knows Lumen's launch worked.
uint32_t scripted_buttons(int frame)
{
	const auto press = [frame](int at) { return frame >= at && frame < at + 6; };
	uint32_t held = 0;
	if (press(150) || press(190) || press(230)) held |= LM_IN_RIGHT;
	if (press(300)) held |= LM_IN_Y;
	if (press(400)) held |= LM_IN_B;
	if (press(450) || press(480) || press(510) || press(540) || press(570)) held |= LM_IN_UP;
	if (press(650)) held |= LM_IN_A;
	return held;
}
#endif

#ifdef LUMEN_OGXBOX_MUSICTEST
// The sound's self-test, in milliseconds from the first frame: Back for Music, A for its first album, A for Play, which shows
// Now Playing, A to pause and A to go on; then, with the last track playing, B back to the games and A, which starts one.
uint32_t scripted_music_buttons(uint64_t ms)
{
	static const struct { uint32_t at, button; } steps[] = {
		{ 3000, LM_IN_BACK }, { 4000, LM_IN_A }, { 5000, LM_IN_A }, { 7000, LM_IN_A }, { 8500, LM_IN_A },
		{ 24000, LM_IN_B }, { 25000, LM_IN_B }, { 26000, LM_IN_B }, { 27500, LM_IN_A },
	};
	for (const auto &step : steps)
		if (ms >= step.at && ms < step.at + 250)
			return step.button;
	return 0;
}
#endif

#ifdef LUMEN_OGXBOX_OSKTEST
// The on-screen keyboard's self-test: the core's question is asked at frame 60, and these presses answer it. Typing on the
// lower-case page from q: A (q), right, A (w), Y (capitals), A (W), down, A (S), B (deletes it), X (a space), LB (the cursor
// back over it), A (S again), then START. "ab" was there, so the answer is "abqwWS ".
uint32_t scripted_osk_buttons(int frame)
{
	static const struct { int at; uint32_t button; } steps[] = {
		{ 100, LM_IN_A }, { 115, LM_IN_RIGHT }, { 130, LM_IN_A }, { 145, LM_IN_Y }, { 160, LM_IN_A },
		{ 175, LM_IN_DOWN }, { 190, LM_IN_A }, { 205, LM_IN_B }, { 220, LM_IN_X }, { 235, LM_IN_LB },
		{ 250, LM_IN_A }, { 290, LM_IN_START },
	};
	uint32_t held = 0;
	for (const auto &step : steps)
		if (frame >= step.at && frame < step.at + 6)
			held |= step.button;
	return held;
}
#endif

// A start that failed is shown, so the screen isn't just black: the debug screen with what went wrong, for a while.
[[noreturn]] void show_error(const char *what)
{
	lm_log("FATAL: %s", what);
	pb_show_debug_screen();
	debugPrint("Lumen could not start.\n%s\nRebooting in %u s.\n", what, (unsigned)(ERROR_SHOWN_MS / 1000));
	Sleep((DWORD)ERROR_SHOWN_MS);
	XReboot();
	for (;;)
		Sleep(1000);
}

} // namespace

int main()
{
	lm_log("start");
	choose_video_mode();
	if (SDL_Init(SDL_INIT_GAMECONTROLLER) < 0)
		show_error("SDL's controllers did not start.");
	if (pb_init() != 0)
		show_error("The GPU did not start (pbkit).");
	pb_show_front_screen();
	// The first frame's: pb_finished() targets the one after it. Each time interrupts the processor eight times.
	pb_target_back_buffer();
	const int width = (int)pb_back_buffer_width(), height = (int)pb_back_buffer_height();
	lm_log("video: %dx%d", width, height);

	// Before the app looks for games: E:, F: ... are the drives it scans.
	lm_ogxbox_mount_drives();
	lm_ogxbox_net_start();

	static lumen::RenderPbkit render(width, height);
	static lm_app app;
	if (lm_app_init(&app, "D:\\") != 0)
		show_error("The app did not start (see lumen.log).");
	static lumen::Shell shell;
	lumen::ui_model_soften_edges(true); // nothing smooths them here
	if (!shell.Init(render, width, height, app))
		show_error("RmlUi, the fonts in ui\\fonts or ui\\shell.rml failed (see lumen.log).");
	static lumen::Osk osk;
	if (!osk.Init(width, height))
		lm_log("osk: no on-screen keyboard (text can't be typed)");
	lm_log("ready");

	// Where the frames' time goes, for the log: the core, the page, making the draws, and waiting for the GPU and the screen.
	lumen::FrameLog frame_log(LOG_EVERY_MS);
	uint64_t gpu_us = 0, screen_us = 0, core_us = 0, last_start_us = now_us();
	unsigned frames = 0, late = 0, held = 0;
	[[maybe_unused]] int total_frames = 0;
	// The GPU draws a frame while the next one is worked out here: only making the next one's draws waits for it. A frame
	// starts at a refresh of the screen after the last one's start, or at once when that has passed already, so one that
	// takes a little too long isn't held up for another refresh. There are three buffers: the one shown, the one
	// waiting to be, and the one drawn in.
	DWORD refresh = pb_get_vbl_counter();
	for (;;) {
		const uint64_t waiting_us = now_us();
		while (pb_get_vbl_counter() == refresh)
			pb_wait_for_vbl();
		refresh = pb_get_vbl_counter();
		screen_us += now_us() - waiting_us;
		for (SDL_Event e; SDL_PollEvent(&e);) {
			if (e.type == SDL_CONTROLLERDEVICEADDED) pad_added(e.cdevice.which);
			else if (e.type == SDL_CONTROLLERDEVICEREMOVED) pad_removed(e.cdevice.which);
		}
		const uint64_t start_us = now_us();
		const uint64_t now_ms = lm_now_ms();
		int left = 0, right = 0;
		uint32_t buttons = read_buttons(&left, &right);
#ifdef LUMEN_OGXBOX_AUTOTEST
		buttons |= scripted_buttons(total_frames);
#endif
#ifdef LUMEN_OGXBOX_NAVTEST
		// Along the games for five seconds, back, and along again, once they're there.
		static const uint64_t nav_ms = now_ms;
		const uint64_t nav = now_ms - nav_ms;
		buttons |= nav < 5000 || nav >= 20000 ? 0 : nav / 5000 == 2 ? LM_IN_LEFT : LM_IN_RIGHT;
#endif
#ifdef LUMEN_OGXBOX_MUSICTEST
		static const uint64_t first_ms = now_ms;
		buttons |= scripted_music_buttons(now_ms - first_ms);
#endif
#ifdef LUMEN_OGXBOX_OSKTEST
		buttons = scripted_osk_buttons(total_frames);
		if (total_frames == 60)
			lm_text_ask("Server name", "ab", 24);
		{
			char answer[64];
			const int state = lm_text_answer(answer, sizeof answer);
			if (state)
				lm_log("osktest: answer %d [%s]", state, answer);
		}
#endif
		lm_app_set_triggers(&app, left, right);
#ifdef LUMEN_OGXBOX_OSKTEST
		// The test asks from here, not through the core, so the core mustn't also see the presses.
		lm_app_frame(&app, now_ms, 0);
#else
		lm_app_frame(&app, now_ms, buttons);
#endif
		core_us += now_us() - start_us;
		// A line the core asked for (lm_text_ask) is typed on the on-screen keyboard, which has the controller then.
		if (!osk.Active()) {
			const char *title, *initial;
			size_t max_bytes;
			if (lm_ogxbox_text_wanted(&title, &initial, &max_bytes))
				osk.Begin(title, initial, max_bytes, buttons);
		} else if (osk.Update(buttons, now_ms)) {
			lm_ogxbox_text_done(osk.Accepted() ? osk.Text().c_str() : nullptr);
		}
		shell.Update(now_ms);
		const uint64_t updated_us = now_us();

		render.WaitIdle();
		gpu_us += now_us() - updated_us;
		// Not into the buffer still on the screen: when a frame ran late, the one before it may be waiting for its refresh.
		const uint64_t shown_us = now_us();
		if (buffer_shown()) {
			held++;
			for (int i = 0; i < 3 && buffer_shown(); i++)
				pb_wait_for_vbl();
			// The next frame starts at the refresh after this one, or every frame from here on would wait here too.
			refresh = pb_get_vbl_counter();
		}
		screen_us += now_us() - shown_us;
		const uint64_t render_us = now_us();
		pb_reset();
		pb_fill(0, 0, width, height, BACKGROUND);
		render.BeginFrame();
		shell.Render();
		osk.Render();
		const uint64_t rendered_us = now_us();
		total_frames++;
#ifdef LUMEN_OGXBOX_OSKTEST
		if (total_frames == 90) dump_frame("D:\\shot_osk1.bmp");
		if (total_frames == 170) dump_frame("D:\\shot_osk2.bmp");
		if (total_frames == 280) dump_frame("D:\\shot_osk3.bmp");
#endif
#ifdef LUMEN_OGXBOX_MUSICTEST
		static bool dumped;
		if (!dumped && now_ms - first_ms > 11000) {
			dumped = true;
			dump_frame("D:\\shot_playing.bmp");
		}
#endif
#ifdef LUMEN_OGXBOX_AUTOTEST
		if (total_frames == 120) dump_frame("D:\\shot_home.bmp");
		if (total_frames == 280) dump_frame("D:\\shot_moved.bmp");
		if (total_frames == 380) dump_frame("D:\\shot_y.bmp");
		if (total_frames == 480) dump_frame("D:\\shot_back.bmp");
		if (total_frames == 620) dump_frame("D:\\shot_selected.bmp");
#endif
		const uint64_t swap_us = now_us();
		while (pb_finished())
			pb_wait_for_vbl();
		screen_us += now_us() - swap_us;

		frames++;
		// Shown for more than one refresh of the screen.
		if (start_us - last_start_us > 25000)
			late++;
		if (frame_log.Add(now_ms, updated_us - start_us, rendered_us - render_us, start_us - last_start_us)) {
			char waits[128];
			snprintf(waits, sizeof waits, "%u late, %u held for the screen; core %.2f, waiting for the GPU %.2f, the screen %.2f", late, held, (double)core_us / frames / 1000.0,
				(double)gpu_us / frames / 1000.0, (double)screen_us / frames / 1000.0);
			frame_log.Write(now_ms, waits);
			gpu_us = screen_us = core_us = 0;
			frames = late = held = 0;
		}
		last_start_us = start_us;
	}
}
