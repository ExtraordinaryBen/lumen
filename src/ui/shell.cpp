#include "shell.h"

#include <RmlUi/Core.h>
#include <RmlUi/Core/URL.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <strings.h>
#include <ctime>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "ui_covers.h"
#include "ui_photos.h"
#include "ui_font.h"
#include "ui_model.h"
#include "ui_system.h"

extern "C" {
#include "lm_app.h"
#include "lm_db.h"
#include "lm_files.h"
#include "lm_platform.h"
#include "lm_visual.h"
}

namespace lumen {

namespace {

// As covers, those this many places either side of the selected game are loaded, and ones further than COVER_KEEP
// are released, so only a screenful or two of images is ever in memory.
constexpr size_t COVER_LOAD = 6;
constexpr size_t COVER_KEEP = 10;
// Covers this near the selected one either side have their distance as a class (MarkCovers): a screen's width of them.
constexpr size_t COVER_MARK = 6;
// Images loaded in a frame at most: each is read and uploaded as the page is laid out, so a screenful at once stalls
// a frame. The others show their cards until a later frame.
constexpr size_t LOADS_PER_FRAME = 3;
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
		// Made in geometry.Render below, while the frame is still the visualizer's latest, so it isn't copied first.
		texture = render->MakeCallbackTexture([frame](const Rml::CallbackTextureInterface& out) {
			const Rml::Span<const Rml::byte> pixels(frame, size_t(LM_VISUAL_WIDTH) * LM_VISUAL_HEIGHT * 4);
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

// <logo>: Lumen's mark, a sphere lit from the front in the element's color (the theme's accent): drawn here at the
// size it's shown rather than read from an image, so it's sharp at any size, follows the theme, and costs no read at
// start. Made again only when its size or colour changes.
class Logo final : public Rml::Element {
public:
	explicit Logo(const Rml::String& tag) : Rml::Element(tag) {}

protected:
	void OnRender() override
	{
		Rml::RenderManager* render = GetRenderManager();
		if (!render)
			return;
		const Rml::Vector2f size = GetBox().GetSize(Rml::BoxArea::Content);
		const int side = (int)std::lround(std::min(size.x, size.y));
		const Rml::Colourb colour = GetComputedValues().color();
		if (side <= 0)
			return;
		if (side != texture_side || colour != texture_colour) {
			texture_side = side;
			texture_colour = colour;
			std::vector<Rml::byte> pixels = Draw(side, colour);
			texture = render->MakeCallbackTexture([pixels = std::move(pixels), side](const Rml::CallbackTextureInterface& out) {
				return out.GenerateTexture(pixels, Rml::Vector2i(side, side));
			});
			Rml::Mesh mesh;
			Rml::MeshUtilities::GenerateQuad(mesh, Rml::Vector2f(0.0f), Rml::Vector2f((float)side),
				Rml::ColourbPremultiplied(255, 255, 255, 255), Rml::Vector2f(0.0f), Rml::Vector2f(1.0f));
			geometry = render->MakeGeometry(std::move(mesh));
		}
		const Rml::Vector2f at = GetAbsoluteOffset(Rml::BoxArea::Content) + (size - Rml::Vector2f((float)side)) * 0.5f;
		geometry.Render(Rml::Vector2f(std::round(at.x), std::round(at.y)), Rml::Texture(texture));
	}

private:
	// Premultiplied RGBA, side by side: the colour at the rim, mixed towards white to 88% at the middle as 1 - r^2
	// (as images/logo.png had it), the rim's pixels as much of the disc as they cover.
	static std::vector<Rml::byte> Draw(int side, Rml::Colourb colour)
	{
		std::vector<Rml::byte> pixels((size_t)side * side * 4);
		const float radius = side * 0.5f;
		for (int y = 0; y < side; y++) {
			for (int x = 0; x < side; x++) {
				const float dx = x + 0.5f - radius, dy = y + 0.5f - radius;
				const float distance = std::sqrt(dx * dx + dy * dy);
				const float cover = std::clamp(radius - distance + 0.5f, 0.0f, 1.0f);
				const float r = std::min(distance / radius, 1.0f);
				const float light = 0.88f * (1.0f - r * r);
				Rml::byte* p = &pixels[((size_t)y * side + x) * 4];
				const float alpha = cover * colour.alpha / 255.0f;
				const Rml::byte rgb[3] = { colour.red, colour.green, colour.blue };
				for (int c = 0; c < 3; c++)
					p[c] = (Rml::byte)std::lround((rgb[c] + (255 - rgb[c]) * light) * alpha);
				p[3] = (Rml::byte)std::lround(alpha * 255.0f);
			}
		}
		return pixels;
	}

	Rml::CallbackTexture texture;
	Rml::Geometry geometry;
	int texture_side = 0;
	Rml::Colourb texture_colour;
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
	// The cover cache, in cache/covers; null when its folder couldn't be made, and then covers are decoded as they're
	// shown.
	std::unique_ptr<CoverCache> cache;
	// The pictures beside a page, made on a thread of their own as covers are; null when cache/pictures can't be made,
	// and then each is decoded as it's shown.
	std::unique_ptr<CoverCache> pictures;
	// The photo viewer's loader, on a thread of its own (src/ui/ui_photos.h).
	std::unique_ptr<PhotoLoader> photo;
	// The viewer's state on screen: whether it's the page, the picture shown and its texture, what the app's view was
	// last asked about, and what the caption said.
	bool photo_active = false;
	Rml::String photo_src;
	// The pictures cross-fade between two layers: the one in front shows photo_src, and while one fades in over the other
	// that one's picture is photo_under_src. photo_fade: 0 none, 1 begun (the fade-in is set going next frame), 2 going.
	int photo_front = 0;
	Rml::String photo_under_src;
	int photo_fade = 0;
	uint64_t photo_fade_start = 0;
	uint32_t photo_fade_ms = 0;
	// When the picture open began to show, for the slideshow's interval, and whether it was going at the last look.
	uint64_t photo_shown_ms = 0;
	bool photo_sliding = false;
	std::string photo_shown;
	uint32_t photo_version = UINT32_MAX;
	// Where the viewer was at its last change and the way it's going (1 or -1), for which pictures to make ahead.
	size_t photo_index = SIZE_MAX;
	// When the open picture, if an animation, began to show, in app->now_ms.
	uint64_t photo_anim_start = 0;
	// The picture whose EXIF preview is showing, until it is made.
	Rml::String photo_preview;
	int photo_direction = 1;
	Rml::String photo_caption;
	Rml::Context* context = nullptr;
	bool small = false; // a 480p screen, laid out by ui/480p.rcss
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
	// The picture beside the list as last asked for ("" for none), and the texture shown for it ("" while it's made).
	Rml::String picture;
	Rml::String picture_src;
	Rml::String toasts;
	// The dialog as last shown.
	uint32_t dialog_version = 0;
	Rml::String dialog_buttons, dialog_picture;
	// The dialog shown, and whether its words are more than fit, so up and down scroll them.
	int dialog_id = 0;
	bool dialog_scrolls = false;
	// A menu's option chosen, to be brought into view once it's laid out.
	bool dialog_settle = false;
	time_t minute = 0;
	bool clock_12h = false;
	uint32_t clock_version = 0;
	// The app's theme version the palette was last set on the page at.
	uint32_t theme_version = UINT32_MAX;
	// The page's own stylesheet with the dialog's, which the theme's goes over, and the app's layout_version it did at.
	Rml::SharedPtr<Rml::StyleSheetContainer> page_sheet;
	uint32_t layout_version = 0;
	// The cover the cells' classes say how far they are from.
	size_t marked = SIZE_MAX;
	// Game Share's download as last shown (the app's download_version), and its row's place in the list or the cover
	// row, -1 without one.
	uint32_t download_version = UINT32_MAX;
	int download_index = -1;
	// After a remake, once it's laid out: the list's scroll put back (or to the top), and the selection in view.
	bool settle = false;
	float keep_scroll = 0;

	// Covers, by what they're for: a game in the library by its path (a music CD by its disc ID), a game on the network
	// by its title ID. Each looked for on first need, on the cover cache's thread, as each look for a file on a USB
	// drive takes a while: cover.jpg or cover.png in the game's folder, else covers/<title ID>.jpg or .png in Lumen's
	// folder, else covers/<folder name>; without any, the title's icon from lumen.db goes on the card with its name.
	// Pending while it's looked for or made, with a card with the name meanwhile. Kept when the page is remade, as
	// the games mostly stay the same, and looked for again when the app says covers may have changed (art_version).
	enum class Cover : uint8_t { Unknown, Pending, None, Found, Icon };
	struct Found {
		Cover state = Cover::Unknown;
		// The image: the cover's texture from the cache (or without the cache, its file), or the title's icon.
		Rml::String src;
		bool logged = false;
	};
	std::unordered_map<std::string, Found> found;
	// Per cell of the row (a page item): what its cover is for, a key of found's ("" for the download's card); its
	// game (an index into the library) or network game (into the app's net), -1 for none; the image it shows; whether
	// its cover is showing, and whether a card stands in until a frame has time to load its image.
	std::vector<std::string> cell_key;
	std::vector<int> cell_game;
	std::vector<int> cell_net;
	std::vector<Rml::String> cell_src;
	std::vector<bool> cover_shown;
	std::vector<bool> cell_waiting;
	bool waiting = false;
	// How many cells show each image, released when none do; images of a row remade, released once the new row has
	// taken those it shows too; and the images loaded this frame.
	std::unordered_map<Rml::String, int> loaded;
	std::vector<Rml::String> retired;
	size_t loads = 0;
	// The download's name, for its card.
	Rml::String download_title;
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
		// A folder's path has only the page it was opened from before it, and on a 480p screen nothing, or its end, which
		// matters most, would be cut off.
		size_t first = 0;
		if (app->depth && (app->stack[app->depth - 1]->kind == LM_PAGE_FILES || app->stack[app->depth - 1]->kind == LM_PAGE_BROWSE)) {
			const size_t shown = small || app->depth < 2 ? 1 : 2;
			first = app->depth - shown;
		}
		for (size_t i = first; i < app->depth; i++) {
			const bool top = i + 1 == app->depth;
			if (i > first)
				rml += " \xE2\x80\xBA ";
			rml += top ? "<span class=\"here\">" + escape(app->stack[i]->title) + "</span>" : escape(app->stack[i]->title);
		}
		if (rml != path) {
			path = rml;
			SetText("path", rml);
		}
	}

	// What the buttons do on this page, on one line. A 480p screen hasn't the room for all of them on the longest: it goes
	// without the triggers' on the games and the visualizer's on Now Playing.
	void ShowHints(const lm_page& page)
	{
		Rml::String rml;
		// The original Xbox's controller has White and Black where the 360's has its bumpers.
		static const char* const bumpers = strcmp(lm_platform_name, "xbox") == 0 ? "White Black" : "LB RB";
		auto hint = [&](const char* button, const char* key, const char* what) {
			rml += Rml::String("<span class=\"button ") + button + (rml.empty() ? " first" : "") + "\">" + key + "</span>" + what;
		};
		const bool on_download = page.kind == LM_PAGE_GAMES && page.selected < page.count &&
			(page.items[page.selected].action == LM_ACT_DOWNLOAD || page.items[page.selected].action == LM_ACT_NETGAME);
		if (app->dialog.id) {
			hint("a", "A", "choose");
			if (app->dialog.button_count > 1)
				hint("bumper", app->dialog.menu ? "Up Down" : "Left Right", app->dialog.menu ? "move" : "change");
			if (dialog_scrolls && !app->dialog.menu)
				hint("bumper", "Up Down", "scroll");
			hint("b", "B", escape(app->dialog.back).c_str());
			SetText("hints", rml);
			return;
		}
		if (on_download) {
			hint("a", "A", "details");
		} else if (page.kind == LM_PAGE_GAMES && page.count > 0) {
			hint("a", "A", "start");
			hint("x", "X", "favorite");
			hint("y", "Y", "more");
		}
		if (page.kind == LM_PAGE_GAMES) {
			// The favorites and every game at least.
			hint("bumper", bumpers, "category");
			hint("start", "Start", "menu");
			hint("start", "Back", "music");
		} else if (page.kind == LM_PAGE_BROWSE || page.kind == LM_PAGE_FILES) {
			const bool files = page.kind == LM_PAGE_FILES, drives = page.at_drives != 0;
			if (page.count)
				hint("a", "A", "open");
			hint("b", "B", drives ? "back" : "up");
			// In Files drives are only opened; an empty folder has only its own menu.
			if (page.count && !(files && drives))
				hint("x", "X", "mark");
			if (page.count && files && !drives)
				hint("y", "Y", "actions");
			if (files ? !drives || lm_files_busy(app) : !drives || page.status[0])
				hint("start", "Start", !files ? "add" : drives ? "progress" : "folder");
		} else if (page.kind == LM_PAGE_PLAYER) {
			hint("a", "A", "pause");
			hint("bumper", bumpers, "track");
			hint("bumper", "Left Right", "seek");
			if (!small)
				hint("bumper", "Up Down", "visualizer");
			hint("x", "X", "shuffle");
			hint("y", "Y", "stop");
			hint("b", "B", "back");
		} else if (page.kind == LM_PAGE_COLOR) {
			// The sliders move; the rest are chosen.
			if (page.selected < page.count && page.items[page.selected].action == LM_ACT_THEME_HSL) {
				hint("bumper", "Left Right", "change");
				hint("bumper", bumpers, "more");
			} else {
				hint("a", "A", "choose");
			}
			hint("b", "B", "done");
		} else if (page.kind == LM_PAGE_EDITOR) {
			hint("a", "A", "edit line");
			hint("b", "B", "close");
			hint("x", "X", "save");
			hint("y", "Y", "line");
		} else {
			// Not on a row that only says something.
			if (page.selected < page.count && page.items[page.selected].action != LM_ACT_NONE)
				hint("a", "A", "choose");
			if (app->depth > 1)
				hint("b", "B", "back");
		}
		// The triggers, on any list long enough to want them.
		const bool lists = page.kind == LM_PAGE_GAMES || page.kind == LM_PAGE_LIST || page.kind == LM_PAGE_BROWSE ||
			page.kind == LM_PAGE_FILES;
		if (lists && page.count >= LM_FAST_MIN_ITEMS && !(small && (page.kind == LM_PAGE_GAMES || page.kind == LM_PAGE_FILES)))
			hint("bumper", "LT RT", "scroll");
		SetText("hints", rml);
	}

	// A row's label, after its icon or its colour's swatch when it has one.
	static Rml::String LabelRml(const lm_item& item)
	{
		// By lm_icon: the classes ui/shell.rcss gives their pictures.
		static const char* const icons[] = { "", "drive", "folder", "file", "text", "image", "music", "program", "archive", "mark" };
		if (item.icon != LM_ICON_NONE)
			return Rml::String("<span class=\"kind-icon ") + icons[item.icon] + "\"></span>" + escape(item.label);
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
		cell_key.assign(page.count, std::string());
		cell_game.assign(page.count, -1);
		cell_net.assign(page.count, -1);
		cell_src.assign(page.count, Rml::String());
		cover_shown.assign(page.count, false);
		cell_waiting.assign(page.count, false);
		download_index = -1;
		download_title.clear();
		Rml::String rml;
		for (size_t i = 0; i < page.count; i++) {
			const lm_game* game = GameOf(page, i);
			const lm_app_netgame* net = NetOf(page, i);
			if (game) {
				cell_game[i] = (int)(game - app->library.games);
				cell_key[i] = strcmp(game->path, LM_MUSIC_CD_PATH) == 0 ? std::string("cd:") + app->cd.disc_id : game->path;
			} else if (net) {
				char key[16];
				snprintf(key, sizeof key, "net:%08X", (unsigned)net->game.title_id);
				cell_net[i] = (int)(net - app->net);
				cell_key[i] = key;
			}
			const bool download = page.items[i].action == LM_ACT_DOWNLOAD;
			if (download) {
				download_index = (int)i;
				download_title = page.items[i].label;
			}
			rml += Rml::String("<div class=\"cell far") + (IsDisc(page, i) ? " disc" : "") + (download ? " download" : "") +
				(net ? " network" : "") + (net && net->gone_ms ? " away" : "") + "\" id=\"c" + std::to_string(i) +
				"\"><div class=\"cover\" id=\"v" + std::to_string(i) + "\"></div></div>";
		}
		SetText("cover-row", rml);
		marked = SIZE_MAX;
	}

	// The file an image source on the page names, as RmlUi's image element works it out.
	Rml::String PageFile(const Rml::String& source)
	{
		Rml::String file;
		Rml::GetSystemInterface()->JoinPath(file, Rml::URL(document->GetSourceURL()).GetPath(), source);
		return file;
	}

	// Where a cover that comes with Lumen for title would be: its letters and digits, small, with "-" for what's between
	// them ("GOD Unlocker" is covers/god-unlocker.png); empty when it has none.
	static Rml::String BundledCover(const char* title)
	{
		Rml::String name;
		bool gap = false;
		for (const char* c = title; *c; c++) {
			const char lower = *c >= 'A' && *c <= 'Z' ? (char)(*c - 'A' + 'a') : *c;
			if ((lower >= 'a' && lower <= 'z') || (lower >= '0' && lower <= '9')) {
				if (gap && !name.empty())
					name += '-';
				name += lower;
				gap = false;
			} else {
				gap = true;
			}
		}
		return name.empty() ? name : "covers/" + name + ".png";
	}

	// Where a cell's cover may be, relative to the page, ui/shell.rml, in the order they're tried; and the title whose
	// icon stands in without one, and the name the log gives it by (nullptr not to log it).
	std::vector<Rml::String> CoverFiles(size_t index, uint32_t& title_id, const char*& name)
	{
		std::vector<Rml::String> files;
		title_id = 0;
		name = nullptr;
		char text[LM_PATH_BYTES];
		if (cell_net[index] >= 0) {
			// A game on the network: covers/<title ID> when this console has fetched one.
			const lm_app_netgame& net = app->net[(size_t)cell_net[index]];
			for (const char* ext : { ".jpg", ".png" }) {
				snprintf(text, sizeof text, "../covers/%08X%s", (unsigned)net.game.title_id, ext);
				if (net.game.title_id)
					files.push_back(text);
			}
			return files;
		}
		if (cell_game[index] < 0)
			return files;
		const lm_game& game = app->library.games[cell_game[index]];
		name = game.folder;
		// A music CD: its cover when a plugin has fetched one (covers/cd-<disc ID>.jpg), else the bundled picture of one.
		if (strcmp(game.path, LM_MUSIC_CD_PATH) == 0) {
			for (const char* ext : { ".jpg", ".png" })
				if (app->cd.disc_id[0])
					files.push_back(Rml::String("../covers/cd-") + app->cd.disc_id + ext);
			files.push_back("images/music-cd.png");
			return files;
		}
		for (const char* file : { "cover.jpg", "cover.png" })
			if (lm_path_join(text, sizeof text, game.dir, file) == 0)
				files.push_back(text);
		// Lumen's folder's covers/: by title ID, as a name may hold characters a file's can't, and by folder, as the name
		// a game is shown by can change.
		if (game.title_id) {
			for (const char* ext : { ".jpg", ".png" }) {
				snprintf(text, sizeof text, "../covers/%08X%s", (unsigned)game.title_id, ext);
				files.push_back(text);
			}
		}
		files.push_back(Rml::String("../covers/") + game.folder + ".jpg");
		files.push_back(Rml::String("../covers/") + game.folder + ".png");
		// Last, the covers that come with Lumen (ui/covers/), for homebrew nothing else has one for: by folder, then by the
		// name it's shown by.
		for (const char* title : { game.folder, game.name }) {
			const Rml::String bundled = BundledCover(title);
			if (!bundled.empty() && bundled != files.back())
				files.push_back(bundled);
		}
		title_id = game.title_id;
		return files;
	}

	// A cell's cover as found so far: looked for when it's not known, through the cache, which looks on its thread;
	// without the cache, here, its file shown as it is.
	const Found& Look(size_t index)
	{
		Found& cover = found[cell_key[index]];
		if (cover.state != Cover::Unknown && cover.state != Cover::Pending)
			return cover;
		uint32_t title_id = 0;
		const char* name = nullptr;
		const std::vector<Rml::String> files = CoverFiles(index, title_id, name);
		std::string path, file;
		CoverCache::State state = CoverCache::State::Failed;
		if (cache) {
			std::vector<std::string> sources;
			for (const Rml::String& candidate : files)
				sources.push_back(PageFile(candidate));
			state = cache->Find(sources, path, file);
		} else {
			for (const Rml::String& candidate : files) {
				if (Rml::FileHandle handle = Rml::GetFileInterface()->Open(PageFile(candidate))) {
					Rml::GetFileInterface()->Close(handle);
					state = CoverCache::State::Ready;
					path = candidate;
					break;
				}
			}
		}
		switch (state) {
		case CoverCache::State::Pending:
			cover.state = Cover::Pending;
			// Found, and being made: said once.
			if (!file.empty() && !cover.logged && name) {
				for (const Rml::String& candidate : files)
					if (PageFile(candidate) == file)
						lm_log("ui: %s: making %s", name, candidate.c_str());
				cover.logged = true;
			}
			return cover;
		case CoverCache::State::Ready:
			cover.state = Cover::Found;
			cover.src = path;
			break;
		case CoverCache::State::Failed:
			// The log says why, when there was a file; the title's icon or a card with the name stands in.
			cover.state = Cover::None;
			cover.src.clear();
			if (title_id && app->db && lm_db_has_title_icon(app->db, title_id)) {
				cover.state = Cover::Icon;
				cover.src = icon_path(title_id);
			}
			break;
		}
		if (name)
			lm_log("ui: %s: %s", name, cover.src.empty() ? "no cover" : cover.src.c_str());
		return cover;
	}

	// Covers the cache has found or made since the last frame, shown in place of their cards; and pictures, which the
	// next Sync shows.
	void PumpCovers()
	{
		if (pictures)
			pictures->Pump();
		if (photo)
			photo->Pump();
		if (!cache || !cache->Pump())
			return;
		for (size_t cell = 0; cell < cover_shown.size(); cell++) {
			if (!cover_shown[cell] || cell_key[cell].empty())
				continue;
			auto cover = found.find(cell_key[cell]);
			if (cover != found.end() && cover->second.state == Cover::Pending && Look(cell).state != Cover::Pending)
				ShowCover(cell);
		}
	}

	void Load(const Rml::String& src) { loaded[src]++; }

	void Unload(const Rml::String& src)
	{
		auto known = loaded.find(src);
		if (known == loaded.end() || --known->second > 0)
			return;
		loaded.erase(known);
		Rml::ReleaseTexture(PageFile(src));
	}

	// The case behind a cover and the light over it (ui_model.h), for themes that give it a depth, there while the cover is.
	void SetCase(Rml::Element* cover, const char* title)
	{
		Rml::Element* cell = cover->GetParentNode();
		Rml::Element* first = cell->GetFirstChild();
		if (first == cover) {
			if (!title)
				return;
			first = cell->InsertBefore(document->CreateElement("case"), cover);
			cell->AppendChild(document->CreateElement("gloss"));
		} else if (!title) {
			cell->RemoveChild(first);
			cell->RemoveChild(cell->GetLastChild());
			return;
		}
		if (first && first->GetAttribute<Rml::String>("title", "") != title)
			first->SetAttribute("title", title);
	}

	void ShowCover(size_t index)
	{
		Rml::Element* cover = Get(id_of("v", index));
		if (!cover)
			return;
		cover_shown[index] = true;
		// Game Share's download: a card with its name, a bar and its percentage, which ShowDownload keeps up to date.
		if ((int)index == download_index) {
			cover->SetInnerRML("<div class=\"blank download\">" + escape(download_title.c_str()) +
				"<div class=\"download-bar\"><div class=\"download-fill\" id=\"card-fill\"></div></div>"
				"<div class=\"download-percent\" id=\"card-percent\"></div></div>");
			download_version = UINT32_MAX;
			SetCase(cover, download_title.c_str());
			return;
		}
		if (cell_key[index].empty())
			return;
		const Found& found_cover = Look(index);
		const char* name = cell_game[index] >= 0 ? app->library.games[cell_game[index]].name :
			cell_net[index] >= 0 ? app->net[(size_t)cell_net[index]].game.title : "";
		SetCase(cover, name);
		// An image not loaded yet waits for a frame with time for it, its card meanwhile.
		Rml::String src = found_cover.state == Cover::Found || found_cover.state == Cover::Icon ? found_cover.src : "";
		const bool load = !src.empty() && !loaded.count(src);
		cell_waiting[index] = load && loads >= LOADS_PER_FRAME;
		if (cell_waiting[index]) {
			src.clear();
			waiting = true;
		} else if (load) {
			loads++;
		}
		// Without a cover, a card with the game's name, and its icon when there's one.
		if (!src.empty() && found_cover.state == Cover::Found)
			cover->SetInnerRML("<img src=\"" + escape(src.c_str()) + "\"/>");
		else if (!src.empty())
			cover->SetInnerRML("<div class=\"blank icon\"><img src=\"" + escape(src.c_str()) + "\"/>" + escape(name) + "</div>");
		else
			cover->SetInnerRML("<div class=\"blank\">" + escape(name) + "</div>");
		// Taken before the old one's let go, so the same image stays loaded.
		if (!src.empty())
			Load(src);
		if (!cell_src[index].empty())
			Unload(cell_src[index]);
		cell_src[index] = src;
	}

	void HideCover(size_t index)
	{
		if (Rml::Element* cover = Get(id_of("v", index))) {
			cover->SetInnerRML("");
			SetCase(cover, nullptr);
		}
		cover_shown[index] = false;
		cell_waiting[index] = false;
		if (!cell_src[index].empty())
			Unload(cell_src[index]);
		cell_src[index].clear();
	}

	// The row's cells let go of as it's remade or put away, their images kept until the new row has taken the ones it
	// shows too (ReleaseRetired).
	void RetireCovers()
	{
		for (size_t i = 0; i < cell_src.size(); i++)
			if (!cell_src[i].empty())
				retired.push_back(cell_src[i]);
		cell_key.clear();
		cell_game.clear();
		cell_net.clear();
		cell_src.clear();
		cover_shown.clear();
		cell_waiting.clear();
		waiting = false;
	}

	void ReleaseRetired()
	{
		for (const Rml::String& src : retired)
			Unload(src);
		retired.clear();
	}

	// The cells at distance from centre, the nearer first.
	template <typename F> void ByDistance(size_t centre, size_t most, F each)
	{
		for (size_t distance = 0; distance <= most; distance++) {
			if (centre >= distance && centre - distance < cover_shown.size())
				each(centre - distance, distance);
			if (distance && centre + distance < cover_shown.size())
				each(centre + distance, distance);
		}
	}

	// How far each cover is from the selected one, as classes a theme can use: "near" beside it, "mid" the next, "far"
	// the rest, as the row is made, those within COVER_MARK also "far3" to "far6", and "before" those on its left. Only the cells about the old and the new one are
	// looked at, as the others are off the screen, and by their place in the row, as finding one by its ID goes through
	// the page: a library can have thousands.
	void MarkCovers(size_t centre)
	{
		Rml::Element* row = Get("cover-row");
		if (!row || (size_t)row->GetNumChildren() < cover_shown.size())
			return;
		const auto mark = [&](size_t i, size_t) {
			Rml::Element* cell = row->GetChild((int)i);
			const size_t distance = i > centre ? i - centre : centre - i;
			cell->SetClass("near", distance == 1);
			cell->SetClass("mid", distance == 2);
			cell->SetClass("far", distance > 2);
			for (size_t far = 3; far <= COVER_MARK; far++)
				cell->SetClass("far" + std::to_string(far), distance == far);
			cell->SetClass("before", i < centre);
		};
		if (marked < cover_shown.size() && marked != centre)
			ByDistance(marked, COVER_MARK, mark);
		ByDistance(centre, COVER_MARK, mark);
		marked = centre;
	}

	// Covers near the selected game shown, the nearest first, far ones released.
	void ShowCovers(size_t centre)
	{
		MarkCovers(centre);
		ByDistance(centre, COVER_LOAD, [this](size_t i, size_t) {
			if (!cover_shown[i])
				ShowCover(i);
		});
		for (size_t i = 0; i < cover_shown.size(); i++) {
			const size_t distance = i > centre ? i - centre : centre - i;
			if (cover_shown[i] && distance > COVER_KEEP)
				HideCover(i);
		}
	}

	// Images that waited for a frame with time for them, the nearest first.
	void ShowWaiting()
	{
		if (!waiting || !covers)
			return;
		waiting = false;
		ByDistance(selected, COVER_KEEP, [this](size_t i, size_t) {
			if (cell_waiting[i])
				ShowCover(i);
		});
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

	// Text as its lines, each an element, as RmlUi draws no empty line.
	static Rml::String LinesRml(const char* text)
	{
		Rml::String rml;
		for (const char* line = text; *line;) {
			const size_t length = strcspn(line, "\n");
			rml += length ? "<div>" + escape(Rml::String(line, length).c_str()) + "</div>" : Rml::String("<div class=\"gap\"></div>");
			line += length + (line[length] == '\n');
		}
		return rml;
	}

	// The height of a line of the dialog's words.
	float DialogLine()
	{
		Rml::Element* text = Get("dialog-text");
		return text ? text->GetLineHeight() : 0.0f;
	}

	// The dialog, when it has changed: its words and buttons, and its bar's length.
	void ShowDialog(const lm_page& page)
	{
		const lm_dialog& dialog = app->dialog;
		Rml::Element* element = Get("dialog");
		if (!element)
			return;
		if (dialog.version != dialog_version) {
			dialog_version = dialog.version;
			element->SetClass("shown", dialog.id != 0);
			if (Rml::Element* footer = Get("footer"))
				footer->SetClass("dialog", dialog.id != 0);
			ShowHints(page);
			if (dialog.id) {
				SetText("dialog-title", escape(dialog.title));
				SetText("dialog-text", LinesRml(dialog.text));
				element->SetClass("progress", dialog.progress >= 0);
				element->SetClass("menu", dialog.menu != 0);
				element->SetClass("wordless", !dialog.text[0] && !dialog.picture[0]);
				if (Rml::Element* fill = Get("dialog-fill"))
					fill->SetProperty("width", std::to_string((float)std::max(dialog.progress, 0) * 100.0f / (float)LM_DIALOG_FULL) + "%");
				SetText("dialog-status", escape(dialog.status));
				Rml::String rml;
				for (int i = 0; i < dialog.button_count; i++)
					rml += "<div class=\"dialog-button\">" + escape(dialog.buttons[i]) + "</div>";
				// Another dialog's are made again even when they're the same, so its menu starts at its top.
				if (rml != dialog_buttons || dialog.id != dialog_id) {
					dialog_buttons = rml;
					SetText("dialog-buttons", "");
					SetText("dialog-buttons", rml);
				}
				if (Rml::Element* buttons = Get("dialog-buttons"))
					for (int i = 0; i < buttons->GetNumChildren(); i++)
						buttons->GetChild(i)->SetClass("selected", i == dialog.selected);
				dialog_settle = dialog.menu != 0;
			}
		}
		// Its words scrolled, two lines a press, when they're more than fit: known once they've been laid out.
		if (Rml::Element* body = dialog.id ? Get("dialog-body") : nullptr) {
			if (dialog.id != dialog_id)
				body->SetScrollTop(0);
			else if (dialog.scroll)
				body->SetScrollTop(std::max(0.0f, body->GetScrollTop() + (float)dialog.scroll * 2 * DialogLine()));
			const bool scrolls = body->GetScrollHeight() > body->GetClientHeight() + 1;
			if (scrolls != dialog_scrolls) {
				dialog_scrolls = scrolls;
				ShowHints(page);
			}
		}
		dialog_id = dialog.id;
		app->dialog.scroll = 0;
		// Its picture, once the picture cache has made it: the room is kept meanwhile, so the words don't move.
		const Rml::String want = dialog.id ? dialog.picture : "";
		Rml::String src;
		bool shown = !want.empty();
		if (shown && pictures) {
			std::string texture, file;
			const CoverCache::State state = pictures->Find({ want }, texture, file);
			if (state == CoverCache::State::Ready)
				src = texture;
			shown = state != CoverCache::State::Failed;
		}
		element->SetClass("pictured", shown);
		if (src != dialog_picture) {
			dialog_picture = src;
			if (Rml::Element* picture = Get("dialog-picture")) {
				if (src.empty())
					picture->RemoveProperty("decorator");
				else
					picture->SetProperty("decorator", "image(\"" + src + "\" contain center top)");
			}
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
		if (now / 60 == minute && twelve == clock_12h && clock_version == app->clock_version)
			return;
		minute = now / 60;
		clock_12h = twelve;
		clock_version = app->clock_version;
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

	// A stylesheet file, or null without one; one that's there and doesn't load is logged.
	Rml::SharedPtr<Rml::StyleSheetContainer> LoadSheet(const Rml::String& path)
	{
		const Rml::FileHandle file = files->Open(path);
		if (!file)
			return nullptr;
		files->Close(file);
		auto sheet = Rml::Factory::InstanceStyleSheetFile(path);
		if (!sheet)
			lm_log("ui: %s didn't load", path.c_str());
		return sheet;
	}

	// The page's stylesheet with the theme's over it, then on a small screen ui/480p.rcss and the theme's own 480p.rcss.
	// Without the theme's (its folder gone from themes/), Lumen's own look.
	void ApplyLayout()
	{
		layout_version = app->theme.layout_version;
		Rml::SharedPtr<Rml::StyleSheetContainer> sheet = page_sheet;
		if (!sheet)
			return;
		const auto over = [&sheet](const Rml::SharedPtr<Rml::StyleSheetContainer>& top) {
			if (top)
				sheet = sheet->CombineStyleSheetContainer(*top);
			return top != nullptr;
		};
		const Rml::String folder = app->theme.layout[0] ? Rml::String("themes/") + app->theme.layout + "/" : Rml::String();
		const bool themed = !folder.empty() && over(LoadSheet(folder + "theme.rcss"));
		if (themed) {
			lm_log("ui: theme %s", app->theme.layout);
		} else if (!folder.empty()) {
			lm_log("ui: no %stheme.rcss that loads, so Lumen's own look", folder.c_str());
			lm_app_notify(app, (Rml::String("Can't load the theme ") + app->theme.layout).c_str());
		}
		if (small) {
			if (!over(LoadSheet("ui/480p.rcss")))
				lm_log("ui: ui/480p.rcss didn't load, so the page is laid out for a larger screen");
			if (themed)
				over(LoadSheet(folder + "480p.rcss"));
		}
		document->SetStyleSheetContainer(sheet);
		// Its palette is the defaults the color scheme is over: read without the scheme's, which ShowTheme sets again.
		for (int i = 0; i < LM_THEME_COLORS; i++)
			document->RemoveProperty(Rml::String("--") + lm_theme_variable(i));
		theme_version = app->theme.version - 1;
		document->UpdateDocument();
		ReadPalette();
		// The row and the list may have another size: what's selected is put in view again.
		if (Rml::Element* list = Get("list"))
			keep_scroll = list->GetScrollTop();
		settle = true;
	}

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

	// One of the viewer's two layers, 0 or 1.
	Rml::Element* PhotoLayer(int i) { return Get(i ? "photo-view2" : "photo-view"); }

	// A fade ended: the picture beneath is put away, its memory given back.
	void FinishPhotoFade()
	{
		if (photo_fade == 0)
			return;
		if (Rml::Element* under = PhotoLayer(1 - photo_front)) {
			under->RemoveProperty("decorator");
			under->SetClass("on", false);
			under->SetClass("top", false);
			under->RemoveProperty("transition");
		}
		if (Rml::Element* front = PhotoLayer(photo_front))
			front->SetClass("top", false);
		if (!photo_under_src.empty())
			Rml::ReleaseTexture(PageFile(photo_under_src));
		photo_under_src.clear();
		photo_fade = 0;
	}

	// The next picture goes on the layer behind, over the one shown, and is faded in over ms (from the next frame, so the
	// layer has been drawn clear first).
	void StartPhotoFade(const Rml::String& src, uint32_t ms)
	{
		FinishPhotoFade();
		Rml::Element* from = PhotoLayer(photo_front);
		Rml::Element* to = PhotoLayer(1 - photo_front);
		if (!from || !to)
			return;
		photo_under_src = photo_src;
		photo_src = src;
		photo_front = 1 - photo_front;
		// The one beneath holds until the new is half in, then fades out as the rest comes: a smaller or differently shaped
		// picture would otherwise leave the old one's edges to go all at once at the end.
		from->SetProperty("transition",
			"opacity " + std::to_string(ms / 2000.0f) + "s linear-in-out " + std::to_string(ms / 2000.0f) + "s");
		from->SetClass("loading", false);
		from->SetClass("top", false);
		to->SetProperty("decorator", "image(\"" + src + "\" contain center center)");
		to->SetProperty("transition", "opacity " + std::to_string(ms / 1000.0f) + "s linear-in-out");
		to->SetClass("top", true);
		photo_fade = 1;
		photo_fade_ms = ms;
	}

	// The photo viewer on, or off: the page's header, list and footer put away for the picture, and back.
	void SetPhotoMode(bool on)
	{
		photo_active = on;
		document->SetClass("photo", on);
		if (on)
			return;
		FinishPhotoFade();
		for (int i = 0; i < 2; i++) {
			if (Rml::Element* view = PhotoLayer(i)) {
				view->RemoveProperty("decorator");
				view->RemoveProperty("transition");
				view->SetClass("loading", false);
				view->SetClass("on", false);
				view->SetClass("top", false);
			}
		}
		if (!photo_src.empty())
			Rml::ReleaseTexture(PageFile(photo_src));
		photo_src.clear();
		photo_front = 0;
		photo_sliding = false;
		photo_shown.clear();
		photo_version = UINT32_MAX;
		photo_index = SIZE_MAX;
		photo_direction = 1;
		photo_preview.clear();
		photo_caption.clear();
		// Leaving the viewer gives its memory back.
		if (photo)
			photo->Forget();
		// The page underneath is made again.
		page_id = -1;
		version = UINT32_MAX;
	}

	// "IMG_0001.JPG", where it is among the pictures, how big, when it was taken and with what, and the buttons.
	Rml::String PhotoCaption(const lm_photos_view& view, const Photo* shown)
	{
		const char* slash = strrchr(view.path, lm_sep);
		Rml::String info = std::to_string(view.index + 1) + " of " + std::to_string(view.count);
		if (shown && shown->ok) {
			char text[64];
			snprintf(text, sizeof text, " \xC2\xB7 %d\xC3\x97%d", shown->source_width, shown->source_height);
			info += text;
			if (shown->Frames() > 1)
				info += " \xC2\xB7 " + std::to_string(shown->Frames()) + " frames";
			lm_photos_size_text(shown->file_bytes, text, sizeof text);
			info += Rml::String(" \xC2\xB7 ") + text;
			if (shown->has_exif && shown->exif.taken[0])
				info += Rml::String(" \xC2\xB7 ") + shown->exif.taken;
			if (shown->has_exif && (shown->exif.make[0] || shown->exif.model[0])) {
				Rml::String camera = shown->exif.model;
				const size_t make_length = strlen(shown->exif.make);
				// "Canon" and "Canon EOS 5D" are one name.
				if (shown->exif.make[0] && strncasecmp(camera.c_str(), shown->exif.make, make_length) != 0)
					camera = Rml::String(shown->exif.make) + (camera.empty() ? "" : " ") + camera;
				info += " \xC2\xB7 " + camera;
			}
		}
		const Rml::String hints = view.slideshow ?
			"<span class=\"button a first\">A</span>caption<span class=\"button y\">Y</span>stop"
			"<span class=\"button x\">X</span>" + std::to_string(view.interval_ms / 1000) + " s"
			"<span class=\"button b\">B</span>stop" :
			"<span class=\"button a first\">A</span>caption<span class=\"button bumper\">Left Right</span>picture"
			"<span class=\"button y\">Y</span>slideshow<span class=\"button b\">B</span>back";
		return "<div class=\"photo-name\">" + escape(slash ? slash + 1 : view.path) + "</div><div class=\"photo-info\">" +
			escape(info.c_str()) + "</div><div class=\"photo-hints\">" + hints + "</div>";
	}

	// The open picture drawn: the one wanted, with those beside it, from the loader's thread, shown when it's made, the
	// last one dimmed meanwhile; and its caption.
	void ShowPhoto()
	{
		lm_photos_view view;
		Rml::Element* layer = PhotoLayer(photo_front);
		Rml::Element* message = Get("photo-message");
		Rml::Element* caption = Get("photo-caption");
		if (!layer || !message || !caption || !photo)
			return;
		if (!lm_photos_view_get(app, &view)) {
			SetText("photo-message", "No picture");
			return;
		}
		// A fade begun last frame goes now; one that has run its time is done.
		if (photo_fade == 1) {
			layer->SetClass("on", true);
			if (Rml::Element* under = PhotoLayer(1 - photo_front))
				under->SetClass("on", false);
			photo_fade_start = app->now_ms;
			photo_fade = 2;
		} else if (photo_fade == 2 && app->now_ms - photo_fade_start >= photo_fade_ms + 100u) {
			FinishPhotoFade();
		}
		if (photo_fade == 0)
			layer->SetClass("on", true);
		if (view.slideshow != photo_sliding) {
			photo_sliding = view.slideshow;
			photo_shown_ms = app->now_ms;
		}
		if (view.version != photo_version) {
			photo_version = view.version;
			// The way it's going, from where the last change left it (the shorter way round).
			if (view.count > 1 && photo_index != SIZE_MAX && view.index != photo_index) {
				const size_t forward = (view.index + view.count - photo_index) % view.count;
				photo_direction = forward <= view.count / 2 ? 1 : -1;
			}
			photo_index = view.index;
			// This one, then those around it, nearest first and ahead first: made in that order, and kept while the
			// loader's memory lasts, so going back and forth over a few is at once.
			std::vector<std::string> want = { view.path };
			// The whole folder, as the loader's memory takes it (a slideshow goes on through it): two ahead for each one
			// behind, nearest first.
			std::unordered_set<std::string> listed = { view.path };
			const long span = (long)std::min<size_t>(view.count, 300);
			for (long ahead = 1, behind = 1; ahead <= span || behind <= span;) {
				for (int i = 0; i < 2 && ahead <= span; i++, ahead++)
					if (const char* other = lm_photos_path(app, (long)view.index + ahead * photo_direction))
						if (listed.insert(other).second)
							want.push_back(other);
				if (behind <= span) {
					if (const char* other = lm_photos_path(app, (long)view.index - behind * photo_direction))
						if (listed.insert(other).second)
							want.push_back(other);
					behind++;
				}
			}
			photo->Want(want);
		}
		const Photo* made = photo->Find(view.path);
		if (made && made->ok) {
			const bool fresh = photo_shown != view.path;
			if (fresh) {
				photo_shown = view.path;
				photo_anim_start = app->now_ms;
				photo_shown_ms = app->now_ms;
			}
			// An animation's frame for how long it has been shown, round and round; a still is its one frame.
			size_t frame = 0;
			if (made->Frames() > 1) {
				uint64_t total = 0;
				for (int delay : made->delays)
					total += (uint64_t)delay;
				uint64_t at = (app->now_ms - photo_anim_start) % total;
				while (frame + 1 < made->Frames() && at >= (uint64_t)made->delays[frame]) {
					at -= (uint64_t)made->delays[frame];
					frame++;
				}
			}
			if (photo_src != made->FrameName(frame)) {
				if (fresh && !photo_src.empty() && photo_preview != view.path) {
					// A different picture from the one shown: faded in over it, quickly by hand, slowly in a slideshow.
					StartPhotoFade(made->FrameName(frame), view.slideshow ? 600u : 200u);
					layer = PhotoLayer(photo_front);
				} else {
					const Rml::String old = photo_src;
					photo_src = made->FrameName(frame);
					layer->SetProperty("decorator", "image(\"" + photo_src + "\" contain center center)");
					if (!old.empty())
						Rml::ReleaseTexture(PageFile(old));
				}
			}
			layer->SetClass("loading", false);
			SetText("photo-message", "");
		} else if (made) {
			if (photo_shown != view.path) {
				photo_shown_ms = app->now_ms;
				FinishPhotoFade();
				layer->RemoveProperty("decorator");
				if (!photo_src.empty())
					Rml::ReleaseTexture(PageFile(photo_src));
				photo_src.clear();
				photo_shown = view.path;
			}
			layer->SetClass("loading", false);
			SetText("photo-message", escape(("Can't open it: " + made->error).c_str()));
		} else if (const Photo* preview = photo->FindPreview(view.path)) {
			// Still being made: the small picture in its EXIF, a blur of it, until it is.
			if (photo_preview != view.path) {
				const Rml::String old = photo_src;
				photo_src = preview->name;
				photo_preview = view.path;
				photo_shown.clear();
				layer->SetProperty("decorator", "image(\"" + photo_src + "\" contain center center)");
				if (!old.empty())
					Rml::ReleaseTexture(PageFile(old));
			}
			layer->SetClass("loading", false);
			SetText("photo-message", "");
		} else {
			// Still being made: the last picture stays, dimmed; with none, a word.
			layer->SetClass("loading", !photo_src.empty());
			SetText("photo-message", photo_src.empty() ? "Loading..." : "");
		}
		const Rml::String text = PhotoCaption(view, made);
		if (text != photo_caption) {
			photo_caption = text;
			caption->SetInnerRML(text);
		}
		caption->SetClass("shown", view.caption != 0);
		// A slideshow goes on when the picture has been shown its time and the next is made: it waits for a slow one.
		if (view.slideshow && view.count > 1 && photo_shown == view.path && photo_fade != 1 &&
			app->now_ms - photo_shown_ms >= view.interval_ms) {
			if (const char* next = lm_photos_path(app, (long)view.index + 1))
				if (photo->Find(next))
					lm_photos_advance(app);
		}
	}

	// The page brought up to date with the app's top page.
	void Sync()
	{
		if (app->theme.layout_version != layout_version)
			ApplyLayout();
		ShowTheme();
		const lm_page* top = lm_app_top(app);
		if (!top)
			return;
		const lm_page& page = *top;
		const bool want_photo = page.kind == LM_PAGE_PHOTO;
		if (want_photo != photo_active)
			SetPhotoMode(want_photo);
		if (want_photo) {
			ShowPhoto();
			ShowDialog(page);
			ShowToasts();
			return;
		}
		const bool want_covers = page.kind == LM_PAGE_GAMES && app->covers;
		// Covers that may have changed are looked for again, the page remade as if new.
		const bool new_art = app->art_version != art_version;
		art_version = app->art_version;
		if (new_art) {
			found.clear();
			if (cache)
				cache->Forget();
		}
		const bool new_page = page.id != page_id || want_covers != covers || new_art;
		bool remade = false;
		if (new_page || page.version != version) {
			Rml::Element* list = Get("list");
			const bool same_rows = !new_page && !covers && page.count == rows.size();
			if (same_rows) {
				UpdateList(page);
			} else {
				keep_scroll = !new_page && list ? list->GetScrollTop() : 0.0f;
				RetireCovers();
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
			// The page's status takes the version's place in the footer.
			SetText("status", escape(page.status));
			if (Rml::Element* footer = Get("footer"))
				footer->SetClass("status", page.status[0] != '\0');
		}
		if (remade || page.selected != selected)
			Select(page, page.selected, remade);
		ShowPicture(page);
		ReleaseRetired();
		ShowPath();
		ShowDialog(page);
		ShowToasts();
		ShowClock();
		ShowDownload(page);
	}

	// The picture beside a page's list: the selected item's image or the page's, from the picture cache once it's made
	// there (its place kept meanwhile, so the list doesn't move); set again only when it changes.
	void ShowPicture(const lm_page& page)
	{
		const char* path = page.kind == LM_PAGE_LIST ? lm_page_picture(&page) : nullptr;
		const Rml::String want = path ? path : "";
		Rml::String src = want;
		bool shown = !want.empty();
		if (shown && pictures) {
			std::string texture, file;
			const CoverCache::State state = pictures->Find({ want }, texture, file);
			src = state == CoverCache::State::Ready ? texture : "";
			shown = state != CoverCache::State::Failed;
		}
		if (want == picture && src == picture_src)
			return;
		picture = want;
		picture_src = src;
		Rml::Element* element = Get("picture");
		Rml::Element* content = Get("content");
		if (!element || !content)
			return;
		content->SetClass("pictured", shown);
		if (src.empty())
			element->RemoveProperty("decorator");
		else
			element->SetProperty("decorator", "image(\"" + src + "\" scale-down center top)");
	}

	// After a remake's layout: the list's scroll back where it was, or the row centred, with the selection in view.
	void Settle()
	{
		if (dialog_settle) {
			dialog_settle = false;
			Rml::Element* buttons = Get("dialog-buttons");
			if (Rml::Element* option = buttons ? buttons->GetChild(app->dialog.selected) : nullptr)
				option->ScrollIntoView(Rml::ScrollIntoViewOptions(Rml::ScrollAlignment::Nearest, Rml::ScrollAlignment::Nearest,
					Rml::ScrollBehavior::Instant, Rml::ScrollParentage::Closest));
		}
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

// On the console a launch ends Lumen through exit(), which destroys the shell as a static, after the statics made since
// it (RmlUi's own, made as gradients are first used, among them): RmlUi's teardown then hung, holding every launch and
// restart. The process ends anyway, so only the caches' threads are stopped, finishing a texture being written;
// Shutdown, called before, tears RmlUi down.
Shell::~Shell()
{
	state->cache.reset();
	state->pictures.reset();
	state->photo.reset();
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
	if (!s.cache->Open(base + "cache" + lm_sep + "covers" + lm_sep, base, base + "covers.db"))
		s.cache.reset();
	s.photo = std::make_unique<PhotoLoader>();
	s.photo->Open();
	s.pictures = std::make_unique<CoverCache>(400, 400, CoverCache::Shape::Fit, "lumen:picture/");
	if (!s.pictures->Open(base + "cache" + lm_sep + "pictures" + lm_sep, base, ""))
		s.pictures.reset();
	// lumen:cover/<name>: a cover's texture from the cover cache.
	s.files->SetMemorySource([app = &app, &s](const Rml::String& path, std::vector<unsigned char>& data) {
		if (s.cache && s.cache->Read(path, data))
			return true;
		if (s.pictures && s.pictures->Read(path, data))
			return true;
		if (s.photo && s.photo->Read(path, data))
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
	static Rml::ElementInstancerGeneric<Logo> logo_instancer;
	Rml::Factory::RegisterElementInstancer("logo", &logo_instancer);
	ui_model_register();
	Visualizer::app = &app;
	s.context = Rml::CreateContext("main", Rml::Vector2i(width, height));
	// The page is laid out in dp, designed at 1280x720; a 480p screen (the original Xbox's) shows it smaller, with
	// ui/480p.rcss's sizes for what's read.
	const bool small = s.small = height < 640;
	if (s.context && small)
		s.context->SetDensityIndependentPixelRatio((float)height / 640.0f);
	s.document = s.context ? s.context->LoadDocument("ui/shell.rml") : nullptr;
	if (!s.document) {
		lm_log("ui: ui/shell.rml didn't load");
		return false;
	}
	// The dialog's rules under the page's own, and its elements when a page made before dialogs hasn't them.
	const auto dialog_sheet = Rml::Factory::InstanceStyleSheetFile("ui/dialog.rcss");
	if (dialog_sheet && s.document->GetStyleSheetContainer())
		s.document->SetStyleSheetContainer(dialog_sheet->CombineStyleSheetContainer(*s.document->GetStyleSheetContainer()));
	else
		lm_log("ui: ui/dialog.rcss didn't load, so dialogs have no look of their own");
	if (!s.document->GetElementById("dialog")) {
		Rml::ElementPtr dialog = s.document->CreateElement("div");
		dialog->SetId("dialog");
		dialog->SetInnerRML("<div id=\"dialog-box\"><div id=\"dialog-title\"/><div id=\"dialog-body\"><div id=\"dialog-picture\"/>"
							"<div id=\"dialog-text\"/></div><div id=\"dialog-progress\"><div id=\"dialog-track\">"
							"<div id=\"dialog-fill\"/></div><div id=\"dialog-status\"/></div><div id=\"dialog-buttons\"/></div>");
		s.document->AppendChild(std::move(dialog));
	}
	// A copy, as the document lets go of its own when the theme's is set.
	if (const Rml::StyleSheetContainer* page = s.document->GetStyleSheetContainer())
		s.page_sheet = page->CombineStyleSheetContainer(Rml::StyleSheetContainer());
	s.ApplyLayout();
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
	s.loads = 0;
	ui_image_times = UiImageTimes();
	s.Sync();
	const auto synced = clock::now();
	s.PumpCovers();
	s.ShowWaiting();
	const auto pumped = clock::now();
	s.context->Update();
	const auto laid_out = clock::now();
	s.Settle();
	s.AnimateRow(now_ms);
	const auto settled = clock::now();
	// The images loaded, in layout, at its end.
	if (ms(settled - start) >= 100)
		lm_log("slow frame: the UI took %u ms: the page %u, covers %u, layout %u, scrolling %u%s", ms(settled - start),
			ms(synced - start), ms(pumped - synced), ms(laid_out - pumped), ms(settled - laid_out),
			ui_image_times_text().c_str());
}

void Shell::Render()
{
	const auto start = std::chrono::steady_clock::now();
	ui_image_times = UiImageTimes();
	state->context->Render();
	const auto took = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
	if (took >= 100)
		lm_log("slow frame: drawing took %u ms%s", (unsigned)took, ui_image_times_text().c_str());
}

void Shell::Shutdown()
{
	State& s = *state;
	s.page_sheet.reset();
	if (s.initialised)
		Rml::Shutdown();
	// Its thread stopped.
	s.cache.reset();
	s.pictures.reset();
	s.photo.reset();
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
