#pragma once
// Frame times gathered by a platform's loop and logged every so often with what the platform adds (memory, the
// renderer), so a console's log says how Lumen runs there.

#include <algorithm>
#include <cstdint>
#include <cstdio>

extern "C" {
#include "lm_platform.h"
}

namespace lumen {

class FrameLog {
public:
	explicit FrameLog(uint64_t every_ms) : every_ms(every_ms) {}

	// One frame: the core and the UI's update, building the frame's draws, and the time since the last frame began.
	// True when a line is due; Write then logs it.
	bool Add(uint64_t now_ms, uint64_t update_us, uint64_t render_us, uint64_t frame_us)
	{
		if (start_ms == 0)
			start_ms = now_ms;
		frames++;
		update_sum += update_us;
		render_sum += render_us;
		frame_sum += frame_us;
		update_max = std::max(update_max, update_us);
		render_max = std::max(render_max, render_us);
		frame_max = std::max(frame_max, frame_us);
		return now_ms - start_ms >= every_ms;
	}

	void Write(uint64_t now_ms, const char* extra)
	{
		auto average = [this](uint64_t sum) { return frames ? (double)sum / (double)frames / 1000.0 : 0.0; };
		lm_log("frames: %llu: frame %.2f ms (max %.2f), update %.2f (max %.2f), render %.2f (max %.2f); %s",
			(unsigned long long)frames, average(frame_sum), frame_max / 1000.0, average(update_sum), update_max / 1000.0,
			average(render_sum), render_max / 1000.0, extra);
		*this = FrameLog(every_ms);
		start_ms = now_ms;
	}

private:
	uint64_t every_ms;
	uint64_t start_ms = 0;
	uint64_t frames = 0;
	uint64_t update_sum = 0, update_max = 0;
	uint64_t render_sum = 0, render_max = 0;
	uint64_t frame_sum = 0, frame_max = 0;
};

} // namespace lumen
