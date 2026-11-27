#pragma once
// The RmlUi trial (docs/RMLUI_TRIAL.md): one RML page, trial/trial.rml, with a row of tiles and the game library as a
// list, moved through with the controller by RmlUi's spatial navigation. It logs how long RmlUi takes to start, to
// update and to render, and what memory it holds, so the console can say whether RmlUi suits Lumen.

#include <RmlUi/Core/RenderInterface.h>

#include <cstddef>
#include <cstdint>
#include <memory>

namespace lumen {

struct TrialPlatform {
	// Lumen's folder, ending in its separator, and the folders to look for games in.
	const char* base;
	const char* const* roots;
	size_t root_count;
	// Microseconds from a fixed point, for the timings.
	uint64_t (*now_us)(void);
	// A line on the memory in use, for the log.
	void (*memory)(char* text, size_t text_bytes);
};

// What a frame cost, as the platform measured it.
struct TrialTimes {
	uint64_t update_us;
	uint64_t render_us;
	// From the last frame's start to this one's: what the display shows.
	uint64_t frame_us;
};

class Trial {
public:
	Trial();
	~Trial();

	bool Init(Rml::RenderInterface& render, int width, int height, const TrialPlatform& platform);
	// The frame's input (lm_input bits) and RmlUi's update; false once the trial is to end: Back, or Exit chosen.
	bool Update(uint64_t now_ms, uint32_t buttons);
	void Render();
	// Each frame's times, shown on screen each second and logged with memory every few seconds.
	void Record(uint64_t now_ms, const TrialTimes& times);
	void Shutdown();

	struct State;

private:
	std::unique_ptr<State> state;
};

} // namespace lumen
