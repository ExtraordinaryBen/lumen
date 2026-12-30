// test_rmlui.cpp: Lumen's changes to RmlUi (third_party/rmlui.patch). After each change of a page's text, every element has to
// be where a layout of the whole page puts it, and only the page's own changed part may have been laid out where that's enough.
#include <RmlUi/Core.h>
#include <RmlUi/Core/ElementInstancer.h>

#include <cmath>
#include <cstdio>
#include <random>
#include <string>
#include <vector>

namespace {

int failures;
int layouts; // of the page's <counted>, which is outside of every part

void check(bool ok, const std::string& what)
{
	if (!ok) {
		printf("FAIL: %s\n", what.c_str());
		failures++;
	}
}

struct Render : Rml::RenderInterface {
	Rml::CompiledGeometryHandle CompileGeometry(Rml::Span<const Rml::Vertex>, Rml::Span<const int>) override { return 1; }
	void RenderGeometry(Rml::CompiledGeometryHandle, Rml::Vector2f, Rml::TextureHandle) override {}
	void ReleaseGeometry(Rml::CompiledGeometryHandle) override {}
	Rml::TextureHandle LoadTexture(Rml::Vector2i& size, const Rml::String&) override { size = { 40, 30 }; return 1; }
	Rml::TextureHandle GenerateTexture(Rml::Span<const Rml::byte>, Rml::Vector2i) override { return 1; }
	void ReleaseTexture(Rml::TextureHandle) override {}
	void EnableScissorRegion(bool) override {}
	void SetScissorRegion(Rml::Rectanglei) override {}
};

struct System : Rml::SystemInterface {
	double now = 0;
	double GetElapsedTime() override { return now; }
	bool LogMessage(Rml::Log::Type type, const Rml::String& message) override
	{
		if (type <= Rml::Log::LT_WARNING)
			check(false, "log: " + message);
		return true;
	}
};

// Every letter half as wide as the font's size.
struct Font : Rml::FontEngineInterface {
	Rml::FontMetrics metrics[200] = {};
	Rml::FontFaceHandle GetFontFaceHandle(const Rml::String&, Rml::Style::FontStyle, Rml::Style::FontWeight, int size) override { return size; }
	const Rml::FontMetrics& GetFontMetrics(Rml::FontFaceHandle handle) override
	{
		Rml::FontMetrics& m = metrics[handle];
		m.size = (int)handle;
		m.ascent = 0.8f * handle;
		m.descent = 0.2f * handle;
		m.line_spacing = 1.2f * handle;
		m.x_height = 0.5f * handle;
		return m;
	}
	int GetStringWidth(Rml::FontFaceHandle handle, Rml::StringView string, const Rml::TextShapingContext&, Rml::Character) override
	{
		return (int)(string.size() * handle / 2);
	}
};

struct Counted : Rml::Element {
	using Element::Element;
	void OnLayout() override { layouts++; }
};

void dump(Rml::Element* element, std::string& out)
{
	const Rml::Vector2f at = element->GetAbsoluteOffset(Rml::BoxArea::Border), size = element->GetBox().GetSize(Rml::BoxArea::Border);
	char line[240];
	snprintf(line, sizeof line, "%s %.2f,%.2f %.2fx%.2f scroll %.2fx%.2f\n", element->GetAddress(false, false).c_str(), at.x, at.y, size.x,
		size.y, element->GetScrollWidth(), element->GetScrollHeight());
	out += line;
	for (int i = 0; i < element->GetNumChildren(); i++)
		dump(element->GetChild(i), out);
}

const char* const PAGE = R"(<rml><head><style>
body { display: block; position: absolute; width: 640px; height: 480px; padding: 10px; font-family: x; font-size: 20px; }
div, counted { display: block; }
span, em { display: inline; }
.clip { overflow: hidden; }
.line { white-space: nowrap; text-overflow: ellipsis; }
#centred { text-align: center; margin: 5px 7px; padding: 3px; }
#row { display: flex; width: 500px; }
#item { flex: 0 0 auto; width: 120px; }
#stretch { flex: 1; }
#scrolls { height: 60px; overflow: auto; }
#float { float: left; }
#shrink { position: absolute; right: 0; top: 0; }
#within { position: relative; }
#cells { display: flex; }
.cell { width: 90px; height: 60px; }
#layered { position: relative; }
.under { position: absolute; left: 0; bottom: 0; width: 100%; height: 50%; }
.cover { width: 100%; height: 100%; box-sizing: border-box; border: 2px #fff; }
.cover img { display: block; width: 100%; height: 100%; }
.column { display: flex; flex-direction: column; }
#percent { height: 100%; }
.out { position: absolute; left: 4px; top: 4px; width: 50%; }
.moved { transform: translateX(30px); opacity: 0.5; }
.move { transition: transform opacity 0.2s linear-in-out; }
</style></head><body>
<counted>x</counted>
<div id="centred"><div id="title" class="clip line">Title</div><div id="count" class="clip">1 of 9</div></div>
<div id="open">Open</div>
<div id="tall" class="clip" style="height: 50px">Tall</div>
<div id="row"><div id="item"><div id="initem" class="clip line">Item</div></div><div id="stretch"><div id="instretch" class="clip">S</div></div>
<div id="auto"><div id="inauto" class="clip line">Auto</div></div></div>
<div id="scrolls"><div id="inscrolls" class="clip">Scrolls</div><div id="more">More</div></div>
<div id="float"><div id="infloat" class="clip line">Float</div></div>
<div id="shrink"><div id="inshrink" class="clip line">Shrink</div></div>
<div id="within"><div id="flat" class="clip">Flat</div></div>
<div id="cells"><div id="layered" class="cell"><div class="under"></div><div id="layer" class="cover">Layered</div></div><div class="cell"><div id="cover" class="cover">Cover</div></div></div>
<div class="cell"><div id="beside" class="cover">Beside a float</div></div>
<div class="column"><div><div id="incolumn" class="clip line">Column</div></div>
<div style="align-self: center"><div id="incentred" class="clip line">Centred</div></div>
<div style="margin-left: auto"><div id="inpushed" class="clip line">Pushed</div></div></div>
<div class="column" style="position: absolute; left: 300px; top: 0"><div><div id="inshrunk" class="clip line">Shrunk</div></div></div>
<div id="grows"><div id="percent" class="clip">Percent</div></div>
<div id="moving" class="move">Moving <span>part</span><em>more</em></div>
</body></rml>)";

} // namespace

// With a number, the random changes start from it: other orders than the usual.
int main(int argc, char** argv)
{
	Render render;
	System system;
	Font font;
	Rml::SetRenderInterface(&render);
	Rml::SetSystemInterface(&system);
	Rml::SetFontEngineInterface(&font);
	Rml::Initialise();
	Rml::ElementInstancerGeneric<Counted> counted;
	Rml::Factory::RegisterElementInstancer("counted", &counted);
	Rml::Context* context = Rml::CreateContext("test", { 640, 480 });
	Rml::ElementDocument* page = context->LoadDocumentFromMemory(PAGE);
	page->Show();
	context->Update();

	// The page as it is, then after laying out all of it.
	const auto whole = [&](const std::string& what) {
		std::string before, after;
		dump(page, before);
		page->SetProperty("padding-left", "11px");
		context->Update();
		page->SetProperty("padding-left", "10px");
		context->Update();
		dump(page, after);
		check(before == after, what + ":\n" + before + "--- should be\n" + after);
	};
	const auto set = [&](const char* id, const std::string& rml, bool partial) {
		layouts = 0;
		page->GetElementById(id)->SetInnerRML(rml);
		context->Update();
		check((layouts == 0) == partial, std::string(id) + " = " + rml + (partial ? ": laid out the page" : ": laid out only a part"));
		whole(std::string(id) + " = " + rml);
	};

	set("title", "Another, longer title", true);
	set("title", std::string(200, 'w'), true);
	set("title", "Short", true);
	set("count", "2 of 9 <span>and</span> <em>so on</em>", true);
	set("count", "one two three four five six seven eight nine ten eleven twelve thirteen fourteen fifteen sixteen", false); // two lines
	set("count", "3 of 9", false);
	set("title", "", false);
	set("title", "Back", false);
	set("open", "Not clipped", false);
	set("tall", "a<br/>b<br/>c<br/>d<br/>e<br/>f", true);
	set("initem", "In an item with a width", true);
	set("instretch", "In an item without one", false);
	set("inauto", "In an item of its contents' width", false);
	set("inscrolls", "Scrolled", true);
	set("inscrolls", "a<br/>b<br/>c<br/>d<br/>e<br/>f", false);
	set("inscrolls", "Fits again", false); // the scrollbar goes
	set("infloat", "As wide as this", false);
	set("inshrink", "As wide as this", false);
	set("flat", "<div class=\"out\">Placed by the element around it</div>Flat", false);
	set("flat", "Flat", true);

	set("cover", "<img src=\"a\"/>", true);
	set("cover", "Two<br/>lines", true);
	set("cover", "More<br/>lines<br/>than<br/>fit", false);
	set("cover", "Fits", false);
	set("cover", "<div style=\"float: left\">Floats</div>", false);
	set("cover", "Fits", true);
	set("layer", "In it", true);
	set("layered", "<div class=\"under\">Under</div><div id=\"layer\" class=\"cover\">Over</div><div class=\"under\">Top</div>", true);
	set("layered", "<div id=\"layer\" class=\"cover\"><div class=\"under\">Inside</div></div>", true);
	set("incolumn", "In a column", true);
	set("incentred", "In its middle", false);
	set("inpushed", "At its side", false);
	set("inshrunk", "In one as wide as its contents", false);
	set("beside", "Text by it", false);
	set("percent", "As<br/>tall<br/>as this", false);
	set("percent", "Shorter", false);

	// Two parts at once, one of them gone before it's laid out; and a clipped part whose own size changes.
	layouts = 0;
	page->GetElementById("title")->SetInnerRML("Both");
	page->GetElementById("count")->SetInnerRML("4 of 9");
	context->Update();
	check(layouts == 0, "two parts laid out the page");
	whole("two parts");
	page->GetElementById("instretch")->SetInnerRML("Going");
	page->GetElementById("row")->RemoveChild(page->GetElementById("stretch"));
	context->Update();
	whole("a part removed");
	page->GetElementById("title")->SetInnerRML("Padded");
	page->GetElementById("title")->SetProperty("padding", "9px");
	context->Update();
	whole("a part's padding");
	page->GetElementById("title")->SetClass("clip", false);
	page->GetElementById("title")->SetInnerRML("No longer clipped");
	context->Update();
	whole("a part no longer clipped");
	page->GetElementById("title")->SetClass("clip", true);
	context->Update();

	// Any order of changes, several a frame.
	std::mt19937 random(argc > 1 ? (unsigned)std::stoul(argv[1]) : 7);
	const std::vector<const char*> ids = { "title", "count", "open", "tall", "initem", "inauto", "inscrolls", "more", "infloat", "inshrink", "flat", "cover", "beside", "percent", "layer", "incolumn", "incentred", "inpushed", "inshrunk" };
	for (int round = 0; round < 400 && failures < 5; round++) {
		std::string what = "round " + std::to_string(round);
		for (unsigned n = random() % 3 + 1; n > 0; n--) {
			const char* id = ids[random() % ids.size()];
			std::string rml;
			for (unsigned words = random() % 12; words > 0; words--)
				rml += std::string(random() % 9 + 1, 'a') + (random() % 5 == 0 ? "<br/>" : " ");
			page->GetElementById(id)->SetInnerRML(rml);
			what += std::string(", ") + id + " = " + rml;
		}
		context->Update();
		whole(what);
	}

	// An animation: its values halfway and at the end, and its children's.
	Rml::Element* moving = page->GetElementById("moving");
	const auto look = [&](float opacity, float x, const char* when) {
		const Rml::Element* part = moving->GetChild(1);
		check(std::fabs(moving->GetComputedValues().opacity() - opacity) < 0.01f, std::string("opacity ") + when);
		check(std::fabs(part->GetComputedValues().opacity() - opacity) < 0.01f, std::string("a child's opacity ") + when);
		const Rml::TransformPtr transform = moving->GetComputedValues().transform();
		check((transform != nullptr) == (x >= 0) && moving->GetComputedValues().has_local_transform() == (x >= 0), std::string("transform ") + when);
		check(std::string(part->GetTagName()) == "span" && part->GetComputedValues().font_size() == 20.0f, std::string("font ") + when);
	};
	look(1, -1, "at first");
	moving->SetClass("moved", true);
	context->Update();
	layouts = 0;
	for (int i = 0; i < 10; i++) {
		system.now += 0.01;
		context->Update();
	}
	check(layouts == 0, "an animation laid out the page");
	const float half = moving->GetComputedValues().opacity();
	check(half > 0.5f && half < 1.0f, "opacity halfway");
	look(half, 1, "halfway");
	system.now += 1;
	context->Update();
	context->Update();
	look(0.5f, 1, "at the end");
	moving->SetClass("move", false);
	moving->SetClass("moved", false);
	context->Update(); // still with the old rules' transition, so it takes that time
	system.now += 1;
	context->Update();
	context->Update();
	look(1, -1, "taken back");
	moving->SetProperty("opacity", "0.25");
	context->Update();
	look(0.25f, -1, "set");
	moving->GetChild(1)->SetProperty("opacity", "0.75");
	moving->SetProperty("opacity", "0.5");
	context->Update();
	check(std::fabs(moving->GetChild(1)->GetComputedValues().opacity() - 0.75f) < 0.01f, "a child's own opacity");
	check(std::fabs(moving->GetChild(2)->GetComputedValues().opacity() - 0.5f) < 0.01f, "the other child's opacity");

	Rml::Shutdown();
	printf(failures ? "%d failed\n" : "PASS\n", failures);
	return failures ? 1 : 0;
}
