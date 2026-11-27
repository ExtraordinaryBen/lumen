// The RmlUi trial on a PC (src/trial): the console's page drawn by the software renderer, run by a script of steps
// on a simulated clock, as lumen_host runs the core:
//   lumen_trial_host --base <dist/Lumen> [steps...]
// Steps: up down left right a b x y lb rb back (a press of one frame), wait:<ms>, shot:<file.png>, and pixel:<x>,<y>,
// which prints what was drawn there as AARRGGBB. Games are looked for in <base>/games. The log goes to stderr.
#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <malloc.h>
#include <string>

#include "render_soft.h"
#include "trial.h"

extern "C" {
#include "lm_app.h"
#include "platform_host.h"
}

namespace {

constexpr int WIDTH = 1280;
constexpr int HEIGHT = 720;
constexpr uint64_t FRAME_MS = 16;
constexpr uint32_t BACKGROUND = 0xFF0E1420;

uint64_t now_us()
{
	return (uint64_t)std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

void memory(char* text, size_t text_bytes)
{
	const struct mallinfo2 info = mallinfo2();
	snprintf(text, text_bytes, "heap %zu KB in use", info.uordblks / 1024);
}

struct Runner {
	lumen::RenderSoft render{ WIDTH, HEIGHT };
	lumen::Trial trial;
	bool running = true;

	void Frame(uint32_t buttons)
	{
		if (!running)
			return;
		const uint64_t start = now_us();
		running = trial.Update(host_now_ms, buttons);
		const uint64_t updated = now_us();
		render.Clear(BACKGROUND);
		trial.Render();
		const uint64_t rendered = now_us();
		trial.Record(host_now_ms, { updated - start, rendered - updated, FRAME_MS * 1000 });
		host_now_ms += FRAME_MS;
	}
};

uint32_t button(const char* name)
{
	static const struct {
		const char* name;
		uint32_t bit;
	} names[] = {
		{ "up", LM_IN_UP }, { "down", LM_IN_DOWN }, { "left", LM_IN_LEFT }, { "right", LM_IN_RIGHT }, { "a", LM_IN_A },
		{ "b", LM_IN_B }, { "x", LM_IN_X }, { "y", LM_IN_Y }, { "lb", LM_IN_LB }, { "rb", LM_IN_RB }, { "back", LM_IN_BACK }, { "start", LM_IN_START },
	};
	for (const auto& entry : names)
		if (strcmp(entry.name, name) == 0)
			return entry.bit;
	return 0;
}

} // namespace

int main(int argc, char** argv)
{
	std::string base = ".";
	int first = 1;
	if (argc > 2 && strcmp(argv[1], "--base") == 0) {
		base = argv[2];
		first = 3;
	}
	if (base.back() != '/')
		base += '/';
	// Absolute, as the console's are, so covers in game folders aren't taken as under Lumen's folder.
	const std::string games = std::filesystem::absolute(base + "games").lexically_normal().string();
	const char* roots[] = { games.c_str() };
	const lumen::TrialPlatform platform = { base.c_str(), roots, 1, now_us, memory };

	static Runner runner;
	if (!runner.trial.Init(runner.render, WIDTH, HEIGHT, platform)) {
		fprintf(stderr, "the trial didn't start\n");
		runner.trial.Shutdown();
		return 1;
	}
	runner.Frame(0);
	int status = 0;
	for (int i = first; i < argc && runner.running; i++) {
		const char* step = argv[i];
		if (strncmp(step, "wait:", 5) == 0) {
			const uint64_t until = host_now_ms + strtoull(step + 5, nullptr, 10);
			while (host_now_ms < until && runner.running)
				runner.Frame(0);
		} else if (strncmp(step, "shot:", 5) == 0) {
			if (runner.render.SavePng(step + 5)) {
				printf("shot: %s\n", step + 5);
			} else {
				fprintf(stderr, "couldn't write %s\n", step + 5);
				status = 1;
			}
		} else if (strncmp(step, "pixel:", 6) == 0) {
			int x = -1, y = -1;
			if (sscanf(step + 6, "%d,%d", &x, &y) != 2 || x < 0 || y < 0 || x >= WIDTH || y >= HEIGHT) {
				fprintf(stderr, "bad step: %s\n", step);
				return 2;
			}
			printf("pixel %d,%d = %08X\n", x, y, runner.render.Pixel(x, y));
		} else if (const uint32_t bit = button(step)) {
			runner.Frame(bit);
			runner.Frame(0);
		} else {
			fprintf(stderr, "unknown step: %s\n", step);
			return 2;
		}
	}
	printf("%s\n", runner.running ? "still running" : "ended");
	runner.trial.Shutdown();
	printf("left over: %zu geometries, %zu textures\n", runner.render.Geometries(), runner.render.Textures());
	return status;
}
