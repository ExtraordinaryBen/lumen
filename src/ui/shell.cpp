#include "shell.h"

#include <RmlUi/Core.h>
#include <RmlUi/Core/URL.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <string>
#include <vector>

#include "ui_covers.h"
#include "ui_font.h"
#include "ui_system.h"

extern "C" {
#include "lm_app.h"
#include "lm_db.h"
#include "lm_platform.h"
#include "lm_visual.h"
}

namespace lumen {

namespace {

// As covers, those this many places either side of the selected game are loaded, and ones further than COVER_KEEP
// are released, so only a screenful or two of images is ever in memory.
constexpr size_t COVER_LOAD = 6;
constexpr size_t COVER_KEEP = 10;
// The cover row eases to its new place with this time constant.
constexpr float ROW_EASE_MS = 60.0f;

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

// <visualizer>: the music's visualizer (src/core/lm_visual.c), its frame made a texture each time it's drawn and
// stretched over the element, while Now Playing is the top page.
class Visualizer final : public Rml::Element {
public:
	explicit Visualizer(const Rml::String& tag) : Rml::Element(tag) {}
	static inline lm_app* app = nullptr;

protected:
	void OnRender() override
	{
		const unsigned char* frame = app ? lm_music_visual(app) : nullptr;
		Rml::RenderManager* render = GetRenderManager();
		if (!frame || !render)
			return;
		std::vector<Rml::byte> pixels(frame, frame + size_t(LM_VISUAL_WIDTH) * LM_VISUAL_HEIGHT * 4);
		texture = render->MakeCallbackTexture([pixels = std::move(pixels)](const Rml::CallbackTextureInterface& out) {
			return out.GenerateTexture(pixels, Rml::Vector2i(LM_VISUAL_WIDTH, LM_VISUAL_HEIGHT));
		});
		const Rml::Vector2f size = GetBox().GetSize(Rml::BoxArea::Padding);
		if (size != geometry_size || !geometry) {
			Rml::Mesh mesh;
			Rml::MeshUtilities::GenerateQuad(mesh, Rml::Vector2f(0.0f), size, Rml::ColourbPremultiplied(255, 255, 255, 255),
				Rml::Vector2f(0.0f), Rml::Vector2f(1.0f));
			geometry = render->MakeGeometry(std::move(mesh));
			geometry_size = size;
		}
		geometry.Render(GetAbsoluteOffset(Rml::BoxArea::Padding), Rml::Texture(texture));
	}

private:
	Rml::CallbackTexture texture;
	Rml::Geometry geometry;
	Rml::Vector2f geometry_size;
};

Rml::String id_of(const char* prefix, size_t index)
{
	return prefix + std::to_string(index);
}

// A title's icon from lumen.db, as UiFiles' memory source gives it.
Rml::String icon_path(uint32_t title_id)
{
	char text[32];
	snprintf(text, sizeof text, "lumen:icon/%08X.png", (unsigned)title_id);
	return text;
}

} // namespace

struct Shell::State {
	lm_app* app = nullptr;
	std::unique_ptr<UiSystem> system;
	std::unique_ptr<UiFiles> files;
	std::unique_ptr<UiFontEngine> fonts;
	// covers.db; null when it couldn't be opened, and then covers are decoded as they're shown.
	std::unique_ptr<CoverCache> cache;
	Rml::Context* context = nullptr;
	Rml::ElementDocument* document = nullptr;
	bool initialised = false;

	// What the page shows now, to change only what the app changed.
	int page_id = -1;
	uint32_t version = 0;
	// The app's art_version the covers were last looked for at.
	uint32_t art_version = 0;
	bool covers = false;
	std::vector<std::pair<std::string, std::string>> rows;
	size_t selected = SIZE_MAX;
	Rml::String path;
	Rml::String toasts;
	time_t minute = 0;
	bool clock_12h = false;
	// The app's theme version the palette was last set on the page at.
	uint32_t theme_version = UINT32_MAX;
	// Game Share's download as last shown (the app's download_version), and its row's place in the list or the cover
	// row, -1 without one.
	uint32_t download_version = UINT32_MAX;
	int download_index = -1;
	// After a remake, once it's laid out: the list's scroll put back (or to the top), and the selection in view.
	bool settle = false;
	float keep_scroll = 0;

	// Covers, per game in the library: looked for on first need, cover.jpg or cover.png in the game's folder, else
	// covers/<title ID>.jpg or .png in Lumen's folder, else covers/<folder name>; without any, the title's icon from
	// lumen.db goes on the card with its name. A cover file is shown through the cover cache: Pending while it's made
	// from cover_file, with a card with the name meanwhile.
	enum class Cover : uint8_t { Unknown, None, Found, Icon, Pending };
	std::vector<Cover> cover_found;
	std::vector<Rml::String> cover_src;
	std::vector<Rml::String> cover_file;
	// Per cell of the row (a page item): its game, kept so covers can be released after the page has gone, and
	// whether its cover is showing.
	std::vector<int> cell_game;
	// Per cell, the network game it shows (an index into the app's net), -1 for none; and the cover file it shows, to
	// release when it's put away.
	std::vector<int> cell_net;
	std::vector<Rml::String> cell_src;
	// The download's name, for its card.
	Rml::String download_title;
	std::vector<bool> cover_shown;
	float row_target = 0;
	uint64_t row_ms = 0;

	Rml::Element* Get(const Rml::String& id) { return document->GetElementById(id); }

	void SetText(const char* id, const Rml::String& rml)
	{
		Rml::Element* element = Get(id);
		if (element && element->GetInnerRML() != rml)
			element->SetInnerRML(rml);
	}

	// The open pages' titles, the top one brighter.
	void ShowPath()
	{
		Rml::String rml;
		for (size_t i = 0; i < app->depth; i++) {
			const bool top = i + 1 == app->depth;
			if (i)
				rml += " \xE2\x80\xBA ";
			rml += top ? "<span class=\"here\">" + escape(app->stack[i]->title) + "</span>" : escape(app->stack[i]->title);
		}
		if (rml != path) {
			path = rml;
			SetText("path", rml);
		}
	}

	void ShowHints(const lm_page& page)
	{
		Rml::String rml;
		auto hint = [&](const char* button, const char* key, const char* what) {
			rml += Rml::String("<span class=\"button ") + button + (rml.empty() ? " first" : "") + "\">" + key + "</span>" + what;
		};
		const bool on_download = page.kind == LM_PAGE_GAMES && page.selected < page.count &&
			(page.items[page.selected].action == LM_ACT_DOWNLOAD || page.items[page.selected].action == LM_ACT_NETGAME);
		if (on_download) {
			hint("a", "A", "details");
		} else if (page.kind == LM_PAGE_GAMES && page.count > 0) {
			hint("a", "A", "start");
			hint("x", "X", "favorite");
		}
		if (page.kind == LM_PAGE_GAMES) {
			if (app->category != LM_CATEGORY_NETWORK)
				hint("y", "Y", app->show_all ? "favorites" : "all games");
			// LB and RB only when there's more than one kind of game to go through.
			bool kinds = app->gameshare != nullptr;
			for (size_t i = 1; i < app->library.count && !kinds; i++)
				kinds = app->library.games[i].kind != app->library.games[0].kind;
			if (kinds)
				hint("bumper", "LB RB", "category");
			hint("start", "Start", "menu");
			hint("start", "Back", "music");
		} else if (page.kind == LM_PAGE_BROWSE) {
			hint("a", "A", "open");
			hint("b", "B", "up");
			hint("x", "X", "mark");
		} else if (page.kind == LM_PAGE_FILES) {
			hint("a", "A", "open");
			hint("b", "B", "up");
			hint("x", "X", "mark");
			hint("y", "Y", "actions");
		} else if (page.kind == LM_PAGE_PLAYER) {
			hint("a", "A", "pause");
			hint("bumper", "LB RB", "track");
			hint("bumper", "Left Right", "seek");
			hint("bumper", "Up Down", "visualizer");
			hint("x", "X", "shuffle");
			hint("y", "Y", "stop");
			hint("b", "B", "back");
		} else if (page.kind == LM_PAGE_PROGRESS) {
			hint("b", "B", "cancel");
		} else if (page.kind == LM_PAGE_COLOR) {
			hint("a", "A", "choose");
			hint("bumper", "Left Right", "change");
			hint("bumper", "LB RB", "more");
			hint("b", "B", "done");
		} else if (page.kind == LM_PAGE_EDITOR) {
			hint("a", "A", "edit line");
			hint("b", "B", "close");
			hint("x", "X", "save");
			hint("y", "Y", "line");
		} else {
			hint("a", "A", "select");
			if (app->depth > 1)
				hint("b", "B", "back");
		}
		SetText("hints", rml);
	}

	// A row's label, after its colour's swatch when it has one.
	static Rml::String LabelRml(const lm_item& item)
	{
		if (!item.has_swatch)
			return escape(item.label);
		char style[64];
		snprintf(style, sizeof style, "background-color: #%08x;", (unsigned)item.swatch);
		return Rml::String("<span class=\"swatch\" style=\"") + style + "\"></span>" + escape(item.label);
	}

	// The page's items as rows, all remade.
	void FillList(const lm_page& page)
	{
		Rml::String rml;
		rows.assign(page.count, {});
		download_index = -1;
		for (size_t i = 0; i < page.count; i++) {
			const lm_item& item = page.items[i];
			if (item.action == LM_ACT_DOWNLOAD)
				download_index = (int)i;
			rows[i] = { LabelRml(item), item.detail };
			const lm_app_netgame* net = NetOf(page, i);
			rml += Rml::String("<div class=\"row") + (IsDisc(page, i) ? " disc" : "") + (net ? " network" : "") +
				(net && net->gone_ms ? " away" : "") + "\" id=\"r" + std::to_string(i) +
				"\"><div class=\"label\">" + rows[i].first +
				"</div><div class=\"detail\">" + escape(item.detail) + "</div></div>";
		}
		SetText("list", rml);
		download_version = UINT32_MAX;
	}

	// The same number of items: only the rows whose text changed, so a page that refreshes keeps its scroll.
	void UpdateList(const lm_page& page)
	{
		// The download's row is the shell's to keep up to date: shown again after this.
		download_version = UINT32_MAX;
		for (size_t i = 0; i < page.count; i++) {
			const lm_item& item = page.items[i];
			const Rml::String label = LabelRml(item);
			if (rows[i].first == label && rows[i].second == item.detail)
				continue;
			rows[i] = { label, item.detail };
			if (Rml::Element* row = Get(id_of("r", i))) {
				row->SetClass("disc", IsDisc(page, i));
				row->GetChild(0)->SetInnerRML(label);
				row->GetChild(1)->SetInnerRML(escape(item.detail));
			}
		}
	}

	const lm_game* GameOf(const lm_page& page, size_t index)
	{
		// Only a game's row: the download's and the network's games' aren't the library's.
		if (page.kind != LM_PAGE_GAMES || index >= page.count || page.items[index].action != LM_ACT_LAUNCH)
			return nullptr;
		const int game = page.items[index].arg;
		return game >= 0 && (size_t)game < app->library.count ? &app->library.games[game] : nullptr;
	}

	// A game on the network's row: its game, nullptr for any other.
	const lm_app_netgame* NetOf(const lm_page& page, size_t index)
	{
		if (page.kind != LM_PAGE_GAMES || index >= page.count || page.items[index].action != LM_ACT_NETGAME)
			return nullptr;
		const int net = page.items[index].arg;
		return net >= 0 && (size_t)net < app->net_count ? &app->net[net] : nullptr;
	}

	// The game in the disc drive, which is highlighted in its own colour.
	bool IsDisc(const lm_page& page, size_t index)
	{
		const lm_game* game = GameOf(page, index);
		return game && game->kind == LM_GAME_DISC;
	}

	void FillCovers(const lm_page& page)
	{
		HideCovers();
		cover_found.assign(app->library.count, Cover::Unknown);
		cover_src.assign(app->library.count, Rml::String());
		cover_file.assign(app->library.count, Rml::String());
		cover_shown.assign(page.count, false);
		cell_game.assign(page.count, -1);
		cell_net.assign(page.count, -1);
		cell_src.assign(page.count, Rml::String());
		download_index = -1;
		download_title.clear();
		Rml::String rml;
		for (size_t i = 0; i < page.count; i++) {
			if (const lm_game* game = GameOf(page, i))
				cell_game[i] = (int)(game - app->library.games);
			const bool download = page.items[i].action == LM_ACT_DOWNLOAD;
			if (download) {
				download_index = (int)i;
				download_title = page.items[i].label;
			}
			const lm_app_netgame* net = NetOf(page, i);
			cell_net[i] = net ? (int)(net - app->net) : -1;
			rml += Rml::String("<div class=\"cell") + (IsDisc(page, i) ? " disc" : "") + (download ? " download" : "") +
				(net ? " network" : "") + (net && net->gone_ms ? " away" : "") + "\" id=\"c" + std::to_string(i) +
				"\"><div class=\"cover\" id=\"v" + std::to_string(i) + "\"></div></div>";
		}
		SetText("cover-row", rml);
	}

	// The file an image source on the page names, as RmlUi's image element works it out.
	Rml::String PageFile(const Rml::String& source)
	{
		Rml::String file;
		Rml::GetSystemInterface()->JoinPath(file, Rml::URL(document->GetSourceURL()).GetPath(), source);
		return file;
	}

	const Rml::String& CoverSource(size_t game_index)
	{
		if (cover_found[game_index] != Cover::Unknown)
			return cover_src[game_index];
		cover_found[game_index] = Cover::None;
		const lm_game& game = app->library.games[game_index];
		// A music CD: its cover when a plugin has fetched one (covers/cd-<disc ID>.jpg), else the bundled picture of one.
		if (strcmp(game.path, LM_MUSIC_CD_PATH) == 0) {
			cover_found[game_index] = Cover::Found;
			cover_src[game_index] = "images/music-cd.png";
			for (const char* ext : { ".jpg", ".png" }) {
				const Rml::String fetched = Rml::String("../covers/cd-") + app->cd.disc_id + ext;
				if (!app->cd.disc_id[0])
					break;
				if (Rml::FileHandle handle = Rml::GetFileInterface()->Open(PageFile(fetched))) {
					Rml::GetFileInterface()->Close(handle);
					cover_src[game_index] = fetched;
					break;
				}
			}
			cover_file[game_index] = cover_src[game_index];
			FromCache(game_index);
			return cover_src[game_index];
		}
		Rml::String candidates[6];
		char path_text[LM_PATH_BYTES];
		if (lm_path_join(path_text, sizeof path_text, game.dir, "cover.jpg") == 0)
			candidates[0] = path_text;
		if (lm_path_join(path_text, sizeof path_text, game.dir, "cover.png") == 0)
			candidates[1] = path_text;
		// Relative to the page, ui/shell.rml: Lumen's folder's covers/. By title ID, as a name may hold characters a
		// file's can't, and by folder, as the name a game is shown by can change.
		if (game.title_id) {
			snprintf(path_text, sizeof path_text, "../covers/%08X", (unsigned)game.title_id);
			candidates[2] = Rml::String(path_text) + ".jpg";
			candidates[3] = Rml::String(path_text) + ".png";
		}
		candidates[4] = Rml::String("../covers/") + game.folder + ".jpg";
		candidates[5] = Rml::String("../covers/") + game.folder + ".png";
		for (const Rml::String& candidate : candidates) {
			if (candidate.empty())
				continue;
			if (Rml::FileHandle handle = Rml::GetFileInterface()->Open(PageFile(candidate))) {
				Rml::GetFileInterface()->Close(handle);
				cover_found[game_index] = Cover::Found;
				cover_src[game_index] = candidate;
				cover_file[game_index] = candidate;
				FromCache(game_index);
				break;
			}
		}
		if (cover_found[game_index] == Cover::None && game.title_id && app->db) {
			size_t bytes = 0;
			unsigned char* icon = lm_db_title_icon(app->db, game.title_id, &bytes);
			if (icon) {
				cover_found[game_index] = Cover::Icon;
				cover_src[game_index] = icon_path(game.title_id);
			}
			free(icon);
		}
		if (cover_found[game_index] == Cover::Pending)
			lm_log("ui: %s: making %s", game.folder, cover_file[game_index].c_str());
		else
			lm_log("ui: %s: %s", game.folder, cover_src[game_index].empty() ? "no cover" : cover_src[game_index].c_str());
		return cover_src[game_index];
	}

	// The game's cover file through the cache: its texture when it's made, Pending while it's being made, or none when
	// it can't be made. Without the cache, the file itself.
	void FromCache(size_t game_index)
	{
		if (!cache)
			return;
		std::string path;
		switch (cache->Get(PageFile(cover_file[game_index]), path)) {
		case CoverCache::State::Ready:
			cover_found[game_index] = Cover::Found;
			cover_src[game_index] = path;
			break;
		case CoverCache::State::Pending:
			cover_found[game_index] = Cover::Pending;
			cover_src[game_index].clear();
			break;
		case CoverCache::State::Failed:
			// The log says why; the card with the name stands in.
			cover_found[game_index] = Cover::None;
			cover_src[game_index].clear();
			break;
		}
	}

	// Covers the cache has finished since the last frame, shown in place of their cards.
	void PumpCovers()
	{
		if (!cache || !cache->Pump())
			return;
		for (size_t game = 0; game < cover_found.size(); game++) {
			if (cover_found[game] != Cover::Pending)
				continue;
			FromCache(game);
			if (cover_found[game] == Cover::Pending)
				continue;
			for (size_t cell = 0; cell < cell_game.size(); cell++)
				if (cell_game[cell] == (int)game && cover_shown[cell])
					ShowCover(cell);
		}
	}

	void ShowCover(size_t index)
	{
		const int game_index = cell_game[index];
		Rml::Element* cover = Get(id_of("v", index));
		// Game Share's download: a card with its name, a bar and its percentage, which ShowDownload keeps up to date.
		if ((int)index == download_index && cover) {
			cover->SetInnerRML("<div class=\"blank download\">" + escape(download_title.c_str()) +
				"<div class=\"download-bar\"><div class=\"download-fill\" id=\"card-fill\"></div></div>"
				"<div class=\"download-percent\" id=\"card-percent\"></div></div>");
			cover_shown[index] = true;
			download_version = UINT32_MAX;
			return;
		}
		// A game on the network: covers/<title ID>.jpg or .png when this console has fetched one, else a card.
		if (index < cell_net.size() && cell_net[index] >= 0 && cover) {
			const lm_app_netgame& net = app->net[(size_t)cell_net[index]];
			Rml::String source;
			char name[32];
			for (const char* ext : { ".jpg", ".png" }) {
				snprintf(name, sizeof name, "../covers/%08X%s", (unsigned)net.game.title_id, ext);
				if (!net.game.title_id || !source.empty())
					break;
				if (Rml::FileHandle handle = Rml::GetFileInterface()->Open(PageFile(name))) {
					Rml::GetFileInterface()->Close(handle);
					source = name;
				}
			}
			cell_src[index] = source;
			if (!source.empty())
				cover->SetInnerRML("<img src=\"" + escape(source.c_str()) + "\"/>");
			else
				cover->SetInnerRML("<div class=\"blank\">" + escape(net.game.title) + "</div>");
			cover_shown[index] = true;
			return;
		}
		if (game_index < 0 || !cover)
			return;
		const lm_game* game = &app->library.games[game_index];
		const Rml::String& source = CoverSource((size_t)game_index);
		// Without a cover, a card with the game's name, and its icon when there's one.
		if (cover_found[game_index] == Cover::Found && !source.empty())
			cover->SetInnerRML("<img src=\"" + escape(source.c_str()) + "\"/>");
		else if (cover_found[game_index] == Cover::Icon)
			cover->SetInnerRML("<div class=\"blank icon\"><img src=\"" + escape(source.c_str()) + "\"/>" + escape(game->name) + "</div>");
		else
			cover->SetInnerRML("<div class=\"blank\">" + escape(game->name) + "</div>");
		cover_shown[index] = true;
	}

	void HideCover(size_t index)
	{
		if (Rml::Element* cover = Get(id_of("v", index)))
			cover->SetInnerRML("");
		cover_shown[index] = false;
		const int game_index = cell_game[index];
		if (game_index >= 0 && (size_t)game_index < cover_src.size() && !cover_src[game_index].empty())
			Rml::ReleaseTexture(PageFile(cover_src[game_index]));
		if (index < cell_src.size() && !cell_src[index].empty()) {
			Rml::ReleaseTexture(PageFile(cell_src[index]));
			cell_src[index].clear();
		}
	}

	// Every cover released, when the row is remade or put away.
	void HideCovers()
	{
		for (size_t i = 0; i < cover_shown.size(); i++)
			if (cover_shown[i])
				HideCover(i);
		cover_shown.clear();
		cell_game.clear();
		cell_net.clear();
		cell_src.clear();
	}

	// Covers near the selected game shown, far ones released.
	void ShowCovers(size_t centre)
	{
		for (size_t i = 0; i < cover_shown.size(); i++) {
			const size_t distance = i > centre ? i - centre : centre - i;
			if (distance <= COVER_LOAD && !cover_shown[i])
				ShowCover(i);
			else if (cover_shown[i] && distance > COVER_KEEP)
				HideCover(i);
		}
	}

	// The row's scroll that puts the selected cover in the middle, there at once or eased to by AnimateRow. The row's
	// overflow is hidden, so RmlUi's own scrolling leaves it alone.
	void CentreRow(bool instant)
	{
		Rml::Element* row = Get("cover-row");
		Rml::Element* cell = Get(id_of("c", selected));
		if (!row || !cell)
			return;
		const float left = cell->GetAbsoluteOffset(Rml::BoxArea::Border).x - row->GetAbsoluteOffset(Rml::BoxArea::Border).x + row->GetScrollLeft();
		row_target = std::max(0.0f, left + cell->GetOffsetWidth() / 2 - row->GetClientWidth() / 2);
		if (instant)
			row->SetScrollLeft(row_target);
	}

	void AnimateRow(uint64_t now_ms)
	{
		const float dt = row_ms ? (float)(now_ms - row_ms) : 0.0f;
		row_ms = now_ms;
		Rml::Element* row = covers ? Get("cover-row") : nullptr;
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

	void Select(const lm_page& page, size_t index, bool remade)
	{
		const char* prefix = covers ? "c" : "r";
		if (!remade && selected < page.count)
			if (Rml::Element* old = Get(id_of(prefix, selected)))
				old->SetClass("selected", false);
		selected = index;
		// What A does follows the selection: details on the download's card.
		ShowHints(page);
		Rml::Element* element = Get(id_of(prefix, index));
		if (!element)
			return;
		element->SetClass("selected", true);
		if (covers) {
			const lm_game* game = GameOf(page, index);
			const lm_app_netgame* net = NetOf(page, index);
			const bool download = (int)index == download_index;
			SetText("cover-title", game ? escape(game->name) : download ? escape(download_title.c_str()) :
				net ? escape(net->game.title) : "");
			SetText("cover-count", Rml::String(IsDisc(page, index) ? "Disc \xC2\xB7 " : "") +
				(download ? "Downloading \xC2\xB7 " + escape(app->download_progress) + " \xC2\xB7 " : Rml::String()) +
				(net ? escape(page.items[index].detail) + " \xC2\xB7 " : Rml::String()) +
				std::to_string(index + 1) + " of " + std::to_string(page.count));
			ShowCovers(index);
			if (!remade)
				CentreRow(false);
		} else if (!remade) {
			element->ScrollIntoView(Rml::ScrollIntoViewOptions(Rml::ScrollAlignment::Nearest, Rml::ScrollAlignment::Nearest,
				Rml::ScrollBehavior::Smooth, Rml::ScrollParentage::Closest));
		}
	}

	// Notifications still showing, oldest first.
	void ShowToasts()
	{
		std::vector<const lm_toast*> live;
		for (const lm_toast& toast : app->toasts)
			if (toast.until_ms > app->now_ms)
				live.push_back(&toast);
		std::sort(live.begin(), live.end(), [](const lm_toast* a, const lm_toast* b) { return a->until_ms < b->until_ms; });
		Rml::String rml;
		for (const lm_toast* toast : live)
			rml += "<div class=\"toast\">" + escape(toast->text) + "</div>";
		if (rml != toasts) {
			toasts = rml;
			SetText("toasts", rml);
		}
	}

	// The time, each minute or when the clock setting changes: "21:05", or "9:05 PM".
	// Game Share's download as the app has it now: the header's bar and line, and the download's card or row on the
	// games, without remaking the page.
	void ShowDownload(const lm_page& page)
	{
		if (app->download_version == download_version)
			return;
		download_version = app->download_version;
		const bool active = app->download.active && app->download_header[0];
		const int percent = app->download_percent < 0 ? 0 : app->download_percent;
		char width[16];
		snprintf(width, sizeof width, "%d%%", percent);
		if (Rml::Element* header = Get("download"))
			header->SetClass("active", active);
		SetText("download-text", escape(app->download_header));
		if (Rml::Element* fill = Get("download-fill"))
			fill->SetProperty("width", width);
		if (page.kind != LM_PAGE_GAMES || download_index < 0)
			return;
		if (covers) {
			if (Rml::Element* fill = Get("card-fill"))
				fill->SetProperty("width", width);
			SetText("card-percent", escape(app->download_card));
			if ((int)selected == download_index)
				SetText("cover-count", "Downloading \xC2\xB7 " + escape(app->download_progress) + " \xC2\xB7 " +
					std::to_string(selected + 1) + " of " + std::to_string(page.count));
		} else if (Rml::Element* row = Get(id_of("r", (size_t)download_index))) {
			if (row->GetNumChildren() > 1)
				row->GetChild(1)->SetInnerRML(escape(app->download_progress));
			if ((size_t)download_index < rows.size())
				rows[(size_t)download_index].second = app->download_progress;
		}
	}

	void ShowClock()
	{
		const time_t now = time(nullptr);
		const bool twelve = app->settings[LM_SET_CLOCK] == 1;
		if (now / 60 == minute && twelve == clock_12h)
			return;
		minute = now / 60;
		clock_12h = twelve;
		struct tm local;
		localtime_r(&now, &local);
		char text[16];
		if (twelve)
			snprintf(text, sizeof text, "%d:%02d %s", local.tm_hour % 12 ? local.tm_hour % 12 : 12, local.tm_min,
				local.tm_hour < 12 ? "AM" : "PM");
		else
			strftime(text, sizeof text, "%H:%M", &local);
		SetText("clock", text);
	}

	// The page brought up to date with the app's top page.
	// The theme's colours read from the stylesheet, as the defaults the theme editor shows and goes back to.
	void ReadPalette()
	{
		for (int i = 0; i < LM_THEME_COLORS; i++) {
			const Rml::String name = Rml::String("--") + lm_theme_variable(i);
			const Rml::Property* property = document->GetProperty(name);
			const Rml::String value = property ? property->Get<Rml::String>() : "";
			unsigned rgba = 0;
			char rest = 0;
			if (sscanf(value.c_str(), "#%8x%c", &rgba, &rest) == 1 && value.size() == 9)
				app->theme.defaults[i] = rgba;
			else if (sscanf(value.c_str(), "#%6x%c", &rgba, &rest) == 1 && value.size() == 7)
				app->theme.defaults[i] = (rgba << 8) | 0xff;
			else
				lm_log("ui: the stylesheet's %s is \"%s\", not #rrggbb or #rrggbbaa; the theme editor uses Lumen's", name.c_str(),
					value.c_str());
		}
	}

	// The theme's changed colours set on the page's body, over the stylesheet's; the others as the stylesheet has them.
	void ShowTheme()
	{
		if (app->theme.version == theme_version)
			return;
		theme_version = app->theme.version;
		for (int i = 0; i < LM_THEME_COLORS; i++) {
			const Rml::String name = Rml::String("--") + lm_theme_variable(i);
			if (app->theme.set[i]) {
				char value[16];
				snprintf(value, sizeof value, "#%08x", (unsigned)app->theme.colors[i]);
				document->SetProperty(name, value);
			} else {
				document->RemoveProperty(name);
			}
		}
	}

	void Sync()
	{
		ShowTheme();
		const lm_page* top = lm_app_top(app);
		if (!top)
			return;
		const lm_page& page = *top;
		const bool want_covers = page.kind == LM_PAGE_GAMES && app->covers;
		// Covers that may have changed are looked for again, the page remade as if new.
		const bool new_art = app->art_version != art_version;
		art_version = app->art_version;
		const bool new_page = page.id != page_id || want_covers != covers || new_art;
		bool remade = false;
		if (new_page || page.version != version) {
			Rml::Element* list = Get("list");
			const bool same_rows = !new_page && !covers && page.count == rows.size();
			if (same_rows) {
				UpdateList(page);
			} else {
				keep_scroll = !new_page && list ? list->GetScrollTop() : 0.0f;
				if (covers)
					HideCovers();
				covers = want_covers;
				page_id = page.id;
				if (covers) {
					FillCovers(page);
					SetText("list", "");
				} else {
					SetText("cover-row", "");
					FillList(page);
				}
				if (Rml::Element* content = Get("content")) {
					content->SetClass("covers", covers);
					content->SetClass("player", page.kind == LM_PAGE_PLAYER);
				}
				ShowHints(page);
				remade = true;
				settle = true;
			}
			version = page.version;
			// What Y does on the games changes with the page, without its rows being remade.
			ShowHints(page);
			if (Rml::Element* content = Get("content"))
				content->SetClass("empty", page.count == 0);
			// With nothing to show, no caption either: the last game's name stayed under an empty row.
			if (page.count == 0) {
				SetText("cover-title", "");
				SetText("cover-count", "");
			}
			SetText("empty", escape(page.empty));
		}
		if (remade || page.selected != selected)
			Select(page, page.selected, remade);
		ShowPath();
		ShowToasts();
		ShowClock();
		ShowDownload(page);
	}

	// After a remake's layout: the list's scroll back where it was, or the row centred, with the selection in view.
	void Settle()
	{
		if (!settle)
			return;
		settle = false;
		if (covers) {
			CentreRow(true);
			return;
		}
		Rml::Element* list = Get("list");
		if (!list)
			return;
		list->SetScrollTop(keep_scroll);
		if (Rml::Element* row = Get(id_of("r", selected)))
			row->ScrollIntoView(Rml::ScrollIntoViewOptions(Rml::ScrollAlignment::Nearest, Rml::ScrollAlignment::Nearest,
				Rml::ScrollBehavior::Instant, Rml::ScrollParentage::Closest));
	}
};

Shell::Shell() : state(std::make_unique<State>()) {}

Shell::~Shell()
{
	Shutdown();
}

bool Shell::Init(Rml::RenderInterface& render, int width, int height, lm_app& app)
{
	State& s = *state;
	s.app = &app;
	s.system = std::make_unique<UiSystem>();
	// Lumen's folder, ending in its separator, as UiFiles joins it.
	Rml::String base = app.base;
	if (!base.empty() && base.back() != lm_sep && base.back() != ':')
		base += lm_sep;
	s.files = std::make_unique<UiFiles>(base);
	// lumen:icon/<title ID>.png: the title's icon from lumen.db.
	s.cache = std::make_unique<CoverCache>();
	if (!s.cache->Open(base + "covers.db", base))
		s.cache.reset();
	// lumen:cover/<n>: a cover's texture from covers.db.
	s.files->SetMemorySource([app = &app, &s](const Rml::String& path, std::vector<unsigned char>& data) {
		if (s.cache && s.cache->Read(path, data))
			return true;
		unsigned title_id = 0;
		char rest[8] = "";
		if (!app->db || sscanf(path.c_str(), "lumen:icon/%8X%7s", &title_id, rest) != 2 || strcmp(rest, ".png") != 0)
			return false;
		size_t bytes = 0;
		unsigned char* icon = lm_db_title_icon(app->db, title_id, &bytes);
		if (icon)
			data.assign(icon, icon + bytes);
		free(icon);
		return icon != nullptr;
	});
	s.fonts = std::make_unique<UiFontEngine>();
	Rml::SetRenderInterface(&render);
	Rml::SetSystemInterface(s.system.get());
	Rml::SetFileInterface(s.files.get());
	Rml::SetFontEngineInterface(s.fonts.get());
	if (!Rml::Initialise()) {
		lm_log("ui: RmlUi didn't initialise");
		return false;
	}
	s.initialised = true;
	if (!Rml::LoadFontFace("ui/fonts/LatoLatin-Regular.ttf") || !Rml::LoadFontFace("ui/fonts/LatoLatin-Bold.ttf")) {
		lm_log("ui: the fonts in ui/fonts didn't load");
		return false;
	}
	static Rml::ElementInstancerGeneric<Visualizer> visualizer_instancer;
	Rml::Factory::RegisterElementInstancer("visualizer", &visualizer_instancer);
	Visualizer::app = &app;
	s.context = Rml::CreateContext("main", Rml::Vector2i(width, height));
	s.document = s.context ? s.context->LoadDocument("ui/shell.rml") : nullptr;
	if (!s.document) {
		lm_log("ui: ui/shell.rml didn't load");
		return false;
	}
	s.document->UpdateDocument();
	s.ReadPalette();
	s.SetText("version", "Lumen " LM_VERSION);
	s.document->Show();
	lm_log("ui: RmlUi %s, %dx%d", Rml::GetVersion().c_str(), width, height);
	return true;
}

void Shell::Update(uint64_t now_ms)
{
	State& s = *state;
	// Each step's time, for a frame slow enough to log (as the core does its own).
	using clock = std::chrono::steady_clock;
	const auto ms = [](clock::duration d) { return (unsigned)std::chrono::duration_cast<std::chrono::milliseconds>(d).count(); };
	const auto start = clock::now();
	s.Sync();
	const auto synced = clock::now();
	s.PumpCovers();
	const auto pumped = clock::now();
	s.context->Update();
	const auto laid_out = clock::now();
	s.Settle();
	s.AnimateRow(now_ms);
	const auto settled = clock::now();
	if (ms(settled - start) >= 100)
		lm_log("slow frame: the UI took %u ms: the page %u, covers %u, layout %u, scrolling %u", ms(settled - start),
			ms(synced - start), ms(pumped - synced), ms(laid_out - pumped), ms(settled - laid_out));
}

void Shell::Render()
{
	const auto start = std::chrono::steady_clock::now();
	state->context->Render();
	const auto took = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
	if (took >= 100)
		lm_log("slow frame: drawing took %u ms", (unsigned)took);
}

void Shell::Shutdown()
{
	State& s = *state;
	if (s.initialised)
		Rml::Shutdown();
	// Its thread stopped, and covers.db closed.
	s.cache.reset();
	s.initialised = false;
	s.context = nullptr;
	s.document = nullptr;
}

void Shell::Describe(char* text, size_t text_bytes) const
{
	size_t faces = 0, glyphs = 0, atlas = 0;
	if (state->fonts)
		state->fonts->Stats(faces, glyphs, atlas);
	snprintf(text, text_bytes, "%zu font faces, %zu glyphs, %zu KB atlases", faces, glyphs, atlas / 1024);
}

} // namespace lumen
