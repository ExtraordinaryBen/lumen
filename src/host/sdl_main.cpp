// Lumen in a window on a PC: the core with its plugins, and the UI drawn by SDL3's renderer, played live with the
// keyboard or a gamepad, for trying Lumen and writing plugins and themes:
//   lumen_sdl [--base <folder>] [--no-vsync] [--shot <ms> <file.png>]
// The base, Lumen's folder (ui/, lib/, plugins/, lumen.ini, games/), defaults to dist/Lumen beside the program.
// --shot saves the window after that many milliseconds and ends, to check it runs; F12 saves one at any time.
// Keys: arrows or WASD move, Enter or Space is A, Backspace is B, X is X (a favorite), V is Y (favorites or every game),
// Q and E or Page Up and Page Down are LB and RB (the kinds of game), Tab is Start (Settings), Escape ends it. A gamepad works as on the console. When Lumen asks for text,
// as the console's on-screen keyboard would, the keyboard types it, shown in the window's title: Enter gives it, and
// Escape cancels.
#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <malloc.h>
#include <string>

#include <SDL3/SDL.h>

#include "frame_log.h"
#include "render_sdl.h"
#include "shell.h"
#include "ui_model.h"

extern "C" {
#include "lm_app.h"
#include "platform_host.h"
}

namespace {

constexpr int WIDTH = 1280;
constexpr int HEIGHT = 720;
// How far a stick goes before it counts as the D-pad, of 32767.
constexpr int STICK = 16000;
// The keyboard's Z and C, as triggers, are this far down, of 0 to 255: a medium pace.
constexpr int KEY_TRIGGER = 128;

uint64_t now_us()
{
	return (uint64_t)std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

void memory(char* text, size_t text_bytes)
{
	const struct mallinfo2 info = mallinfo2();
	snprintf(text, text_bytes, "heap %zu KB in use", info.uordblks / 1024);
}

uint32_t read_keyboard()
{
	static const struct {
		SDL_Scancode key;
		uint32_t bit;
	} keys[] = {
		{ SDL_SCANCODE_UP, LM_IN_UP }, { SDL_SCANCODE_W, LM_IN_UP }, { SDL_SCANCODE_DOWN, LM_IN_DOWN },
		{ SDL_SCANCODE_S, LM_IN_DOWN }, { SDL_SCANCODE_LEFT, LM_IN_LEFT }, { SDL_SCANCODE_A, LM_IN_LEFT },
		{ SDL_SCANCODE_RIGHT, LM_IN_RIGHT }, { SDL_SCANCODE_D, LM_IN_RIGHT }, { SDL_SCANCODE_RETURN, LM_IN_A },
		{ SDL_SCANCODE_KP_ENTER, LM_IN_A }, { SDL_SCANCODE_SPACE, LM_IN_A }, { SDL_SCANCODE_BACKSPACE, LM_IN_B },
		{ SDL_SCANCODE_X, LM_IN_X }, { SDL_SCANCODE_V, LM_IN_Y }, { SDL_SCANCODE_TAB, LM_IN_START },
		{ SDL_SCANCODE_M, LM_IN_BACK },
		{ SDL_SCANCODE_Q, LM_IN_LB }, { SDL_SCANCODE_PAGEUP, LM_IN_LB }, { SDL_SCANCODE_E, LM_IN_RB },
		{ SDL_SCANCODE_PAGEDOWN, LM_IN_RB },
	};
	const bool* state = SDL_GetKeyboardState(nullptr);
	uint32_t buttons = 0;
	for (const auto& entry : keys)
		if (state[entry.key])
			buttons |= entry.bit;
	return buttons;
}

uint32_t read_gamepad(SDL_Gamepad* pad)
{
	if (!pad)
		return 0;
	static const struct {
		SDL_GamepadButton button;
		uint32_t bit;
	} buttons_map[] = {
		{ SDL_GAMEPAD_BUTTON_DPAD_UP, LM_IN_UP }, { SDL_GAMEPAD_BUTTON_DPAD_DOWN, LM_IN_DOWN },
		{ SDL_GAMEPAD_BUTTON_DPAD_LEFT, LM_IN_LEFT }, { SDL_GAMEPAD_BUTTON_DPAD_RIGHT, LM_IN_RIGHT },
		{ SDL_GAMEPAD_BUTTON_SOUTH, LM_IN_A }, { SDL_GAMEPAD_BUTTON_EAST, LM_IN_B }, { SDL_GAMEPAD_BUTTON_WEST, LM_IN_X },
		{ SDL_GAMEPAD_BUTTON_NORTH, LM_IN_Y }, { SDL_GAMEPAD_BUTTON_START, LM_IN_START },
		{ SDL_GAMEPAD_BUTTON_BACK, LM_IN_BACK }, { SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, LM_IN_LB },
		{ SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, LM_IN_RB },
	};
	uint32_t buttons = 0;
	for (const auto& entry : buttons_map)
		if (SDL_GetGamepadButton(pad, entry.button))
			buttons |= entry.bit;
	const int x = SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFTX);
	const int y = SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFTY);
	if (x < -STICK)
		buttons |= LM_IN_LEFT;
	if (x > STICK)
		buttons |= LM_IN_RIGHT;
	if (y < -STICK)
		buttons |= LM_IN_UP;
	if (y > STICK)
		buttons |= LM_IN_DOWN;
	return buttons;
}

bool save_shot(SDL_Renderer* renderer, const char* path)
{
	SDL_Surface* surface = SDL_RenderReadPixels(renderer, nullptr);
	const bool saved = surface && SDL_SavePNG(surface, path);
	SDL_DestroySurface(surface);
	if (saved)
		fprintf(stderr, "log: sdl: saved %s\n", path);
	else
		fprintf(stderr, "log: sdl: couldn't save %s: %s\n", path, SDL_GetError());
	return saved;
}

} // namespace

// The music player's sound (lm_audio_*), through an SDL audio stream on the default device. A write waits while more
// than a tenth of a second is queued, so the player's thread runs at the pace the sound plays.
static SDL_AudioStream* audio_stream;

static int sdl_audio_open()
{
	if (audio_stream)
		return 0;
	const SDL_AudioSpec spec = { SDL_AUDIO_F32, 2, LM_AUDIO_RATE };
	audio_stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, nullptr, nullptr);
	if (audio_stream == nullptr) {
		fprintf(stderr, "log: sdl: no sound: %s\n", SDL_GetError());
		return -1;
	}
	SDL_ResumeAudioStreamDevice(audio_stream);
	return 0;
}

static void sdl_audio_write(const float* frames, size_t count)
{
	if (audio_stream == nullptr)
		return;
	const int bytes_ahead = LM_AUDIO_RATE / 10 * 2 * (int)sizeof(float);
	while (SDL_GetAudioStreamQueued(audio_stream) > bytes_ahead)
		SDL_Delay(5);
	SDL_PutAudioStreamData(audio_stream, frames, (int)(count * 2 * sizeof(float)));
}

static void sdl_audio_close()
{
	if (audio_stream)
		SDL_DestroyAudioStream(audio_stream);
	audio_stream = nullptr;
}

int main(int argc, char** argv)
{
	std::string base;
	bool vsync = true;
	uint64_t shot_ms = 0;
	const char* shot_path = nullptr;
	for (int i = 1; i < argc; i++) {
		if (strcmp(argv[i], "--base") == 0 && i + 1 < argc) {
			base = argv[++i];
		} else if (strcmp(argv[i], "--no-vsync") == 0) {
			vsync = false;
		} else if (strcmp(argv[i], "--shot") == 0 && i + 2 < argc) {
			shot_ms = strtoull(argv[i + 1], nullptr, 10);
			shot_path = argv[i + 2];
			i += 2;
		} else {
			fprintf(stderr, "usage: %s [--base <folder>] [--no-vsync] [--shot <ms> <file.png>]\n", argv[0]);
			return 2;
		}
	}

	if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD | SDL_INIT_AUDIO)) {
		fprintf(stderr, "SDL didn't start: %s\n", SDL_GetError());
		return 1;
	}
	if (base.empty())
		base = std::string(SDL_GetBasePath()) + "dist/Lumen";
	// Absolute, as the console's game:\ is, so the UI can tell game folders from its own files.
	base = std::filesystem::absolute(base).lexically_normal().string();

	SDL_Window* window;
	SDL_Renderer* renderer;
	if (!SDL_CreateWindowAndRenderer("Lumen", WIDTH, HEIGHT, SDL_WINDOW_RESIZABLE, &window, &renderer)) {
		fprintf(stderr, "SDL couldn't open a window: %s\n", SDL_GetError());
		SDL_Quit();
		return 1;
	}
	// The page is laid out at 720p, as on the console, and scaled to the window.
	SDL_SetRenderLogicalPresentation(renderer, WIDTH, HEIGHT, SDL_LOGICAL_PRESENTATION_LETTERBOX);
	SDL_SetRenderVSync(renderer, vsync ? 1 : 0);
	fprintf(stderr, "log: sdl: %s renderer, vsync %s\n", SDL_GetRendererName(renderer), vsync ? "on" : "off");

	host_audio_open = sdl_audio_open;
	host_audio_write = sdl_audio_write;
	host_audio_close = sdl_audio_close;
	const char* cd_device = getenv("LUMEN_CD_DEVICE");
	host_cd_device = cd_device && cd_device[0] ? cd_device : "/dev/sr0";
	static lm_app app;
	host_now_ms = SDL_GetTicks();
	if (lm_app_init(&app, base.c_str()) != 0) {
		fprintf(stderr, "Lumen didn't start\n");
		return 1;
	}
	int status = 0;
	{
		lumen::RenderSdl render(renderer);
		lumen::Shell shell;
		lumen::ui_model_soften_edges(true); // as on the original Xbox, nothing else smooths them
		if (!shell.Init(render, WIDTH, HEIGHT, app)) {
			fprintf(stderr, "Lumen's UI didn't start; the log above says why\n");
			status = 1;
		} else {
			SDL_Gamepad* pad = nullptr;
			const uint64_t opened_ms = SDL_GetTicks();
			int shots = 0;
			bool shot_wanted = false;
			lumen::FrameLog frames(10000);
			uint64_t last = now_us();
			bool running = true;
			// Text being typed for lm_text_ask, as the title shows it.
			bool typing = false;
			// After typing, the keys are ignored until all are up, so the Enter that gave the text isn't an A too.
			bool keys_quiet = false;
			std::string typed;
			auto show_typed = [&] {
				SDL_SetWindowTitle(window, ("Lumen \xE2\x80\x94 " + std::string(host_text_title) + ": " + typed + "|").c_str());
			};
			auto stop_typing = [&] {
				typing = false;
				keys_quiet = true;
				SDL_StopTextInput(window);
				SDL_SetWindowTitle(window, "Lumen");
			};
			while (running && !host_exited && !host_launched[0]) {
				if (host_text_pending && !typing) {
					typing = true;
					typed = host_text_initial;
					SDL_StartTextInput(window);
					show_typed();
				}
				SDL_Event event;
				while (SDL_PollEvent(&event)) {
					if (typing && event.type == SDL_EVENT_TEXT_INPUT) {
						typed += event.text.text;
						show_typed();
					} else if (typing && event.type == SDL_EVENT_KEY_DOWN) {
						if (event.key.scancode == SDL_SCANCODE_BACKSPACE && !typed.empty()) {
							// A whole UTF-8 character.
							size_t cut = typed.size() - 1;
							while (cut > 0 && (typed[cut] & 0xC0) == 0x80)
								cut--;
							typed.erase(cut);
							show_typed();
						} else if (event.key.scancode == SDL_SCANCODE_RETURN || event.key.scancode == SDL_SCANCODE_KP_ENTER) {
							host_text_reply(typed.c_str());
							stop_typing();
						} else if (event.key.scancode == SDL_SCANCODE_ESCAPE) {
							host_text_cancel();
							stop_typing();
						}
					} else if (event.type == SDL_EVENT_QUIT) {
						running = false;
					} else if (event.type == SDL_EVENT_GAMEPAD_ADDED && !pad) {
						pad = SDL_OpenGamepad(event.gdevice.which);
						if (pad)
							fprintf(stderr, "log: sdl: gamepad %s\n", SDL_GetGamepadName(pad));
					} else if (event.type == SDL_EVENT_GAMEPAD_REMOVED && pad && event.gdevice.which == SDL_GetGamepadID(pad)) {
						SDL_CloseGamepad(pad);
						pad = nullptr;
					} else if (event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat) {
						if (event.key.scancode == SDL_SCANCODE_F12)
							shot_wanted = true;
						else if (event.key.scancode == SDL_SCANCODE_ESCAPE)
							running = false;
					}
				}
				const uint64_t start = now_us();
				host_now_ms = SDL_GetTicks();
				// While typing, the keys are text, not buttons.
				uint32_t keys = typing ? 0 : read_keyboard();
				if (keys_quiet) {
					keys_quiet = keys != 0;
					keys = 0;
				}
				// Triggers: a gamepad's, from 0 to 32767, or the keyboard's Z (up) and C (down).
				int left = pad ? SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFT_TRIGGER) / 129 : 0;
				int right = pad ? SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) / 129 : 0;
				if (!typing && SDL_GetKeyboardState(nullptr)[SDL_SCANCODE_Z])
					left = KEY_TRIGGER;
				if (!typing && SDL_GetKeyboardState(nullptr)[SDL_SCANCODE_C])
					right = KEY_TRIGGER;
				lm_app_set_triggers(&app, left, right);
				lm_app_frame(&app, host_now_ms, keys | read_gamepad(pad));
				shell.Update(host_now_ms);
				const uint64_t updated = now_us();
				SDL_SetRenderClipRect(renderer, nullptr);
				SDL_SetRenderDrawColor(renderer, 0x0E, 0x14, 0x20, 0xFF);
				SDL_RenderClear(renderer);
				shell.Render();
				const uint64_t rendered = now_us();
				if (shot_wanted) {
					const std::string path = "lumen_" + std::to_string(++shots) + ".png";
					save_shot(renderer, path.c_str());
					shot_wanted = false;
				}
				if (shot_path && host_now_ms - opened_ms >= shot_ms) {
					if (!save_shot(renderer, shot_path))
						status = 1;
					running = false;
				}
				SDL_RenderPresent(renderer);
				if (frames.Add(host_now_ms, updated - start, rendered - updated, start - last)) {
					char text[256], fonts[96];
					memory(text, sizeof text);
					shell.Describe(fonts, sizeof fonts);
					snprintf(text + strlen(text), sizeof text - strlen(text), "; %zu textures; %s", render.Textures(), fonts);
					frames.Write(host_now_ms, text);
				}
				last = start;
			}
			if (pad)
				SDL_CloseGamepad(pad);
			if (host_launched[0])
				fprintf(stderr, "log: sdl: a game was started, so Lumen ends here as it would on the console\n");
		}
		shell.Shutdown();
		fprintf(stderr, "log: left over: %zu geometries, %zu textures\n", render.Geometries(), render.Textures());
	}
	lm_app_free(&app);
	SDL_DestroyRenderer(renderer);
	SDL_DestroyWindow(window);
	SDL_Quit();
	return status;
}
