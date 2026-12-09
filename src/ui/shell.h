#pragma once
// Lumen's UI on RmlUi: ui/shell.rml, filled from the core's page stack (src/core/lm_app.h) each frame. The core owns
// the pages, their items, the selection and the input; the shell only shows them, so plugin pages look like Lumen's
// own. docs/UI.md has the page's ids and classes, and the renderer interface each platform supplies.

#include <RmlUi/Core/RenderInterface.h>

#include <cstddef>
#include <cstdint>
#include <memory>

extern "C" {
struct lm_app;
}

namespace lumen {

class Shell {
public:
	Shell();
	// Stops the cover cache's thread but leaves RmlUi as it is: call Shutdown first to tear it down (shell.cpp says why).
	~Shell();

	// Starts RmlUi on the renderer and loads the page from Lumen's folder, the app's base; false (with the reason
	// logged) when it can't.
	bool Init(Rml::RenderInterface& render, int width, int height, lm_app& app);
	// The page brought up to date with the app, and RmlUi's layout and animations.
	void Update(uint64_t now_ms);
	void Render();
	void Shutdown();
	// A line on the fonts, for the log.
	void Describe(char* text, size_t text_bytes) const;

	struct State;

private:
	std::unique_ptr<State> state;
};

} // namespace lumen
