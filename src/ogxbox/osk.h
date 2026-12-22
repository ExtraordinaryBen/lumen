// The on-screen keyboard on the original Xbox, which has none of its own: lm_text_ask (src/ogxbox/platform.c) lands here,
// and a second RmlUi context draws it over the page. The logic is src/ogxbox/osk_model.h; this shows it and reads the pad.
#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>

namespace Rml {
class Context;
class ElementDocument;
} // namespace Rml

namespace lumen {

class OskModel;

class Osk {
public:
	Osk();
	~Osk();
	// After the shell has started RmlUi; false (logged) when the keyboard's page can't be made.
	bool Init(int width, int height);
	bool Active() const { return model != nullptr; }
	// Opens it on the title and the text so far, up to max_bytes.
	void Begin(const char* title, const char* initial, size_t max_bytes, uint32_t buttons_held);
	// With the controller's buttons (lm_input bits): moves, types, and ends. True when it ended; Text and Accepted say how.
	bool Update(uint32_t buttons, uint64_t now_ms);
	void Render();
	bool Accepted() const { return accepted; }
	const std::string& Text() const { return result; }

private:
	void Refresh();

	Rml::Context* context = nullptr;
	Rml::ElementDocument* document = nullptr;
	std::unique_ptr<OskModel> model;
	std::string title, result;
	bool accepted = false;
	uint32_t previous = 0;
	uint64_t repeat_at = 0;
};

} // namespace lumen
