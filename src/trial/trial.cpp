#include "trial.h"

#include <RmlUi/Core.h>
#include <RmlUi/Core/URL.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <vector>

#include "ui_font.h"
#include "ui_system.h"

extern "C" {
#include "lm_app.h"
#include "lm_platform.h"
}

namespace lumen {

namespace {

// Held directions repeat after this long, then at this interval, as Lumen's lists do (src/core/lm_app.c).
constexpr uint64_t REPEAT_DELAY_MS = 400;
constexpr uint64_t REPEAT_MS = 90;
// LB and RB move this many games.
constexpr int PAGE_STEPS = 8;
// In the cover view, covers this many places either side of the focused game are loaded, and ones further than
// COVER_KEEP are released, so only a screenful or two of images is ever in memory.
constexpr size_t COVER_LOAD = 6;
constexpr size_t COVER_KEEP = 10;
// The cover row eases to its new place with this time constant.
constexpr float ROW_EASE_MS = 60.0f;
constexpr uint64_t STATS_MS = 1000;
constexpr uint64_t LOG_MS = 5000;

Rml::String escape(const char* text)
{
	Rml::String out;
	for (const char* p = text; *p; p++) {
		switch (*p) {
		case '&': out += "&amp;"; break;
		case '<': out += "&lt;"; break;
		case '>': out += "&gt;"; break;
		case '"': out += "&quot;"; break;
		default: out += *p;
		}
	}
	return out;
}

struct Totals {
	uint64_t frames = 0;
	uint64_t update_sum = 0, update_max = 0;
	uint64_t render_sum = 0, render_max = 0;
	uint64_t frame_sum = 0, frame_max = 0;

	void Add(const TrialTimes& t)
	{
		frames++;
		update_sum += t.update_us;
		render_sum += t.render_us;
		frame_sum += t.frame_us;
		update_max = std::max(update_max, t.update_us);
		render_max = std::max(render_max, t.render_us);
		frame_max = std::max(frame_max, t.frame_us);
	}
	double Average(uint64_t sum) const { return frames ? (double)sum / (double)frames / 1000.0 : 0.0; }
};

} // namespace

struct Trial::State : Rml::EventListener {
	TrialPlatform platform = {};
	std::unique_ptr<UiSystem> system;
	std::unique_ptr<UiFiles> files;
	std::unique_ptr<UiFontEngine> fonts;
	Rml::Context* context = nullptr;
	Rml::ElementDocument* document = nullptr;
	lm_library library = {};
	bool initialised = false;
	bool quit = false;

	uint32_t held = 0;
	uint64_t held_since = 0;
	uint64_t next_repeat = 0;

	Rml::String focus_id;
	Rml::String last_tile = "tile-games";
	size_t last_game = 0;

	// The cover view: the same game elements laid out as a row of covers (Y switches). Each game's cover is found on
	// first need: cover.jpg or cover.png in its folder, else covers/<name>.jpg or .png in Lumen's folder.
	enum class Cover : uint8_t { Unknown, None, Found };
	bool covers_view = false;
	bool centre_pending = false;
	float row_target = 0;
	uint64_t row_ms = 0;
	std::vector<Cover> cover_found;
	std::vector<Rml::String> cover_src;
	std::vector<bool> cover_shown;
	time_t shown_minute = 0;

	Totals second;
	Totals window;
	uint64_t second_start = 0;
	uint64_t window_start = 0;

	void SetText(const char* id, const Rml::String& rml)
	{
		Rml::Element* element = document->GetElementById(id);
		if (element && element->GetInnerRML() != rml)
			element->SetInnerRML(rml);
	}

	void Status(const Rml::String& text)
	{
		lm_log("trial: status: %s", text.c_str());
		SetText("status", escape(text.c_str()));
		SetText("cover-status", escape(text.c_str()));
	}

	Rml::Element* GameElement(size_t index)
	{
		char id[32];
		snprintf(id, sizeof id, "game%zu", index);
		return index < library.count ? document->GetElementById(id) : nullptr;
	}

	// A game took focus: the caption under the covers, where down from the tiles goes back to, and in the cover view
	// the covers around it and the row's scroll.
	void FocusGame(size_t index)
	{
		if (index >= library.count)
			return;
		last_game = index;
		char text[48];
		snprintf(text, sizeof text, "%zu of %zu", index + 1, library.count);
		SetText("cover-title", escape(library.games[index].name));
		SetText("cover-count", text);
		snprintf(text, sizeof text, "#game%zu", index);
		for (const char* tile : { "tile-games", "tile-plugins", "tile-system", "tile-exit" })
			if (Rml::Element* element = document->GetElementById(tile))
				element->SetProperty("nav-down", text);
		if (covers_view) {
			ShowCovers(index);
			CentreRow(false);
		}
	}

	// The file an image source on the page names, as RmlUi's image element works it out.
	Rml::String PageFile(const Rml::String& source)
	{
		Rml::String file;
		Rml::GetSystemInterface()->JoinPath(file, Rml::URL(document->GetSourceURL()).GetPath(), source);
		return file;
	}

	// The cover's source for a game, looked for once; empty when it has none.
	const Rml::String& CoverSource(size_t index)
	{
		if (cover_found[index] != Cover::Unknown)
			return cover_src[index];
		cover_found[index] = Cover::None;
		const lm_game& game = library.games[index];
		Rml::String candidates[4];
		char path[LM_PATH_BYTES];
		if (lm_path_join(path, sizeof path, game.dir, "cover.jpg") == 0)
			candidates[0] = path;
		if (lm_path_join(path, sizeof path, game.dir, "cover.png") == 0)
			candidates[1] = path;
		// Relative to the page, trial/trial.rml: Lumen's folder's covers/.
		candidates[2] = Rml::String("../covers/") + game.name + ".jpg";
		candidates[3] = Rml::String("../covers/") + game.name + ".png";
		for (const Rml::String& candidate : candidates) {
			if (candidate.empty())
				continue;
			if (Rml::FileHandle handle = Rml::GetFileInterface()->Open(PageFile(candidate))) {
				Rml::GetFileInterface()->Close(handle);
				cover_found[index] = Cover::Found;
				cover_src[index] = candidate;
				break;
			}
		}
		return cover_src[index];
	}

	void ShowCover(size_t index)
	{
		char id[32];
		snprintf(id, sizeof id, "cover%zu", index);
		Rml::Element* cover = document->GetElementById(id);
		if (!cover)
			return;
		const Rml::String& source = CoverSource(index);
		// Without a cover, a card with the game's name.
		cover->SetInnerRML(source.empty() ? "<div class=\"blank\">" + escape(library.games[index].name) + "</div>"
										  : "<img src=\"" + escape(source.c_str()) + "\"/>");
		cover_shown[index] = true;
	}

	void HideCover(size_t index)
	{
		char id[32];
		snprintf(id, sizeof id, "cover%zu", index);
		if (Rml::Element* cover = document->GetElementById(id))
			cover->SetInnerRML("");
		if (!cover_src[index].empty())
			Rml::ReleaseTexture(PageFile(cover_src[index]));
		cover_shown[index] = false;
	}

	// Covers near the focused game shown, far ones (or all, in the list view) released.
	void ShowCovers(size_t centre)
	{
		for (size_t i = 0; i < library.count; i++) {
			const size_t distance = i > centre ? i - centre : centre - i;
			if (covers_view && distance <= COVER_LOAD && !cover_shown[i])
				ShowCover(i);
			else if (cover_shown[i] && (!covers_view || distance > COVER_KEEP))
				HideCover(i);
		}
	}

	// The cover row's scroll that puts the focused game's cover in the middle, there at once or eased to by AnimateRow.
	// The row's overflow is hidden, so RmlUi's own scrolling (into view, and smooth) leaves it alone.
	void CentreRow(bool instant)
	{
		Rml::Element* row = document->GetElementById("games");
		Rml::Element* game = GameElement(last_game);
		if (!row || !game)
			return;
		const float left = game->GetAbsoluteOffset(Rml::BoxArea::Border).x - row->GetAbsoluteOffset(Rml::BoxArea::Border).x + row->GetScrollLeft();
		row_target = std::max(0.0f, left + game->GetOffsetWidth() / 2 - row->GetClientWidth() / 2);
		if (instant)
			row->SetScrollLeft(row_target);
	}

	void AnimateRow(uint64_t now_ms)
	{
		const float dt = row_ms ? (float)(now_ms - row_ms) : 0.0f;
		row_ms = now_ms;
		Rml::Element* row = covers_view ? document->GetElementById("games") : nullptr;
		if (!row)
			return;
		const float left = row->GetScrollLeft();
		if (std::fabs(row_target - left) < 0.5f) {
			if (left != row_target)
				row->SetScrollLeft(row_target);
			return;
		}
		row->SetScrollLeft(left + (row_target - left) * (1.0f - std::exp(-dt / ROW_EASE_MS)));
	}

	// Y: the list or the covers.
	void ToggleView()
	{
		Rml::Element* main = document->GetElementById("main");
		if (!main)
			return;
		covers_view = !covers_view;
		main->SetClass("covers", covers_view);
		lm_log("trial: view %s", covers_view ? "covers" : "list");
		ShowCovers(last_game);
		// The layout changes on the next update; the scroll follows it.
		centre_pending = true;
	}

	// After a view change's layout: the focused game in view, in the middle of the row or the list.
	void Recentre()
	{
		if (!centre_pending)
			return;
		centre_pending = false;
		Rml::Element* row = document->GetElementById("games");
		if (!row)
			return;
		row->SetScrollLeft(0);
		row->SetScrollTop(0);
		if (covers_view) {
			CentreRow(true);
		} else if (Rml::Element* game = GameElement(last_game)) {
			game->ScrollIntoView(Rml::ScrollIntoViewOptions(Rml::ScrollAlignment::Center, Rml::ScrollAlignment::Nearest,
				Rml::ScrollBehavior::Instant, Rml::ScrollParentage::Closest));
		}
	}

	void FillGames()
	{
		lm_library_scan(&library);
		Rml::String rml;
		char line[LM_NAME_BYTES * 2 + 160];
		for (size_t i = 0; i < library.count; i++) {
			// The first game goes up to the tiles; the list is a scroll container, which automatic navigation doesn't
			// leave (docs/RMLUI_TRIAL.md).
			snprintf(line, sizeof line,
				"<div class=\"game\" id=\"game%zu\" action=\"game\" index=\"%zu\"%s><div class=\"cover\" id=\"cover%zu\"></div>"
				"<div class=\"game-name\">%s</div></div>",
				i, i, i == 0 ? " style=\"nav-up: #tile-games;\"" : "", i, escape(library.games[i].name).c_str());
			rml += line;
		}
		cover_found.assign(library.count, Cover::Unknown);
		cover_src.assign(library.count, Rml::String());
		cover_shown.assign(library.count, false);
		if (library.count == 0) {
			rml = "<p class=\"empty\">No games found. Looked in:";
			for (size_t i = 0; i < library.root_count; i++)
				rml += "<br/>" + escape(library.roots[i]);
			rml += "</p>";
		}
		SetText("games", rml);
		snprintf(line, sizeof line, "%zu", library.count);
		SetText("game-count", line);
	}

	void Describe(Rml::Element* element)
	{
		const Rml::String action = element->GetAttribute<Rml::String>("action", "");
		if (action == "game") {
			const size_t index = (size_t)element->GetAttribute<int>("index", 0);
			if (index < library.count) {
				SetText("detail-title", escape(library.games[index].name));
				SetText("detail-text", escape(library.games[index].xex));
			}
			return;
		}
		SetText("detail-title", escape(element->GetAttribute<Rml::String>("title", "").c_str()));
		SetText("detail-text", escape(element->GetAttribute<Rml::String>("about", "").c_str()));
	}

	void ProcessEvent(Rml::Event& event) override
	{
		Rml::Element* target = event.GetTargetElement();
		const Rml::String action = target->GetAttribute<Rml::String>("action", "");
		if (action.empty())
			return;
		if (event == Rml::EventId::Focus) {
			Describe(target);
			SetText("status", "");
			SetText("cover-status", "");
			if (target->IsClassSet("tile"))
				last_tile = target->GetId();
			if (action == "game")
				FocusGame((size_t)target->GetAttribute<int>("index", 0));
			return;
		}
		if (action == "games") {
			if (Rml::Element* game = GameElement(last_game))
				game->Focus(true);
			else
				Status("No games to show");
		} else if (action == "game") {
			const size_t index = (size_t)target->GetAttribute<int>("index", 0);
			if (index < library.count)
				Status(Rml::String("Would start ") + library.games[index].name);
		} else if (action == "exit") {
			quit = true;
		} else {
			Status(target->GetAttribute<Rml::String>("title", "") + ": not in the trial");
		}
	}

	void Key(Rml::Input::KeyIdentifier key)
	{
		context->ProcessKeyDown(key, 0);
		context->ProcessKeyUp(key, 0);
	}

	// B: from the list back to the tile it was entered from.
	void Back()
	{
		Rml::Element* focus = context->GetFocusElement();
		if (focus && focus->IsClassSet("game"))
			if (Rml::Element* tile = document->GetElementById(last_tile))
				tile->Focus(true);
	}

	void Steps(uint32_t buttons)
	{
		if (buttons & LM_IN_UP)
			Key(Rml::Input::KI_UP);
		if (buttons & LM_IN_DOWN)
			Key(Rml::Input::KI_DOWN);
		if (buttons & LM_IN_LEFT)
			Key(Rml::Input::KI_LEFT);
		if (buttons & LM_IN_RIGHT)
			Key(Rml::Input::KI_RIGHT);
		Rml::Element* focus = context->GetFocusElement();
		const bool in_list = focus && focus->IsClassSet("game");
		for (int i = 0; in_list && i < PAGE_STEPS; i++) {
			if (buttons & LM_IN_LB)
				Key(covers_view ? Rml::Input::KI_LEFT : Rml::Input::KI_UP);
			if (buttons & LM_IN_RB)
				Key(covers_view ? Rml::Input::KI_RIGHT : Rml::Input::KI_DOWN);
		}
	}

	void Input(uint64_t now_ms, uint32_t buttons)
	{
		const uint32_t pressed = buttons & ~held;
		constexpr uint32_t repeating = LM_IN_UP | LM_IN_DOWN | LM_IN_LEFT | LM_IN_RIGHT | LM_IN_LB | LM_IN_RB;
		if (pressed & LM_IN_BACK)
			quit = true;
		if (pressed & LM_IN_A)
			Key(Rml::Input::KI_RETURN);
		if (pressed & LM_IN_B)
			Back();
		if (pressed & LM_IN_Y)
			ToggleView();
		if (pressed & repeating) {
			Steps(pressed & repeating);
			held_since = now_ms;
			next_repeat = now_ms + REPEAT_DELAY_MS;
		} else if ((buttons & held & repeating) && now_ms >= next_repeat) {
			Steps(buttons & held & repeating);
			next_repeat = now_ms + REPEAT_MS;
		}
		held = buttons;
	}

	void Clock()
	{
		const time_t now = time(nullptr);
		if (now / 60 == shown_minute)
			return;
		shown_minute = now / 60;
		struct tm local;
		localtime_r(&now, &local);
		char text[16];
		strftime(text, sizeof text, "%H:%M", &local);
		SetText("clock", text);
	}

	void LogFocus()
	{
		Rml::Element* focus = context->GetFocusElement();
		const Rml::String id = focus ? focus->GetId() : Rml::String();
		if (id != focus_id) {
			focus_id = id;
			lm_log("trial: focus %s", id.empty() ? "(none)" : id.c_str());
		}
	}
};

Trial::Trial() : state(std::make_unique<State>()) {}
Trial::~Trial()
{
	Shutdown();
}

bool Trial::Init(Rml::RenderInterface& render, int width, int height, const TrialPlatform& platform)
{
	State& s = *state;
	s.platform = platform;
	const uint64_t start = platform.now_us();
	s.system = std::make_unique<UiSystem>();
	s.files = std::make_unique<UiFiles>(platform.base);
	s.fonts = std::make_unique<UiFontEngine>();
	Rml::SetRenderInterface(&render);
	Rml::SetSystemInterface(s.system.get());
	Rml::SetFileInterface(s.files.get());
	Rml::SetFontEngineInterface(s.fonts.get());
	if (!Rml::Initialise()) {
		lm_log("trial: RmlUi didn't initialise");
		return false;
	}
	s.initialised = true;
	const uint64_t initialised = platform.now_us();
	const bool fonts = Rml::LoadFontFace("trial/fonts/LatoLatin-Regular.ttf") && Rml::LoadFontFace("trial/fonts/LatoLatin-Bold.ttf");
	if (!fonts) {
		lm_log("trial: the fonts didn't load");
		return false;
	}
	const uint64_t fonts_loaded = platform.now_us();
	s.context = Rml::CreateContext("main", Rml::Vector2i(width, height));
	s.document = s.context ? s.context->LoadDocument("trial/trial.rml") : nullptr;
	if (!s.document) {
		lm_log("trial: trial/trial.rml didn't load");
		return false;
	}
	s.document->AddEventListener(Rml::EventId::Click, &s);
	s.document->AddEventListener(Rml::EventId::Focus, &s, true);
	const uint64_t loaded = platform.now_us();

	for (size_t i = 0; i < platform.root_count; i++)
		lm_library_add_root(&s.library, platform.roots[i]);
	s.FillGames();
	if (s.library.count)
		s.FocusGame(0);
	const uint64_t filled = platform.now_us();
	s.SetText("version", "RmlUi " + Rml::GetVersion());
	s.document->Show();
	if (Rml::Element* tile = s.document->GetElementById("tile-games"))
		tile->Focus(true);
	s.Clock();
	s.context->Update();
	const uint64_t shown = platform.now_us();
	lm_log("trial: RmlUi %s ready in %.1f ms: initialise %.1f, fonts %.1f, document %.1f, %zu games %.1f, first layout %.1f",
		Rml::GetVersion().c_str(), (shown - start) / 1000.0, (initialised - start) / 1000.0, (fonts_loaded - initialised) / 1000.0,
		(loaded - fonts_loaded) / 1000.0, s.library.count, (filled - loaded) / 1000.0, (shown - filled) / 1000.0);
	s.LogFocus();
	return true;
}

bool Trial::Update(uint64_t now_ms, uint32_t buttons)
{
	State& s = *state;
	s.Input(now_ms, buttons);
	s.Clock();
	s.context->Update();
	s.Recentre();
	s.AnimateRow(now_ms);
	s.LogFocus();
	return !s.quit;
}

void Trial::Render()
{
	state->context->Render();
}

void Trial::Record(uint64_t now_ms, const TrialTimes& times)
{
	State& s = *state;
	if (s.second_start == 0)
		s.second_start = s.window_start = now_ms;
	s.second.Add(times);
	s.window.Add(times);
	if (now_ms - s.second_start >= STATS_MS) {
		char text[128];
		snprintf(text, sizeof text, "%.0f fps · update %.1f ms · render %.1f ms",
			s.second.frames * 1000.0 / (double)(now_ms - s.second_start), s.second.Average(s.second.update_sum),
			s.second.Average(s.second.render_sum));
		s.SetText("stats", text);
		s.second = Totals();
		s.second_start = now_ms;
	}
	if (now_ms - s.window_start >= LOG_MS) {
		char memory[160] = "";
		if (s.platform.memory)
			s.platform.memory(memory, sizeof memory);
		size_t faces = 0, glyphs = 0, atlas = 0;
		s.fonts->Stats(faces, glyphs, atlas);
		const Totals& w = s.window;
		lm_log("trial: %llu frames: frame %.2f ms (max %.2f), update %.2f (max %.2f), render %.2f (max %.2f); "
			   "%zu font faces, %zu glyphs, %zu KB atlases; %s",
			(unsigned long long)w.frames, w.Average(w.frame_sum), w.frame_max / 1000.0, w.Average(w.update_sum), w.update_max / 1000.0,
			w.Average(w.render_sum), w.render_max / 1000.0, faces, glyphs, atlas / 1024, memory);
		s.window = Totals();
		s.window_start = now_ms;
	}
}

void Trial::Shutdown()
{
	State& s = *state;
	if (s.document) {
		s.document->RemoveEventListener(Rml::EventId::Click, &s);
		s.document->RemoveEventListener(Rml::EventId::Focus, &s, true);
	}
	if (s.initialised)
		Rml::Shutdown();
	s.initialised = false;
	lm_library_free(&s.library);
	s.context = nullptr;
	s.document = nullptr;
}

} // namespace lumen
