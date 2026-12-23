#include "osk.h"

#include <RmlUi/Core.h>

#include <cstdio>

#include "osk_model.h"

extern "C" {
#include "lm_platform.h"
#include "lm_app.h"
}

namespace lumen {

namespace {

constexpr uint64_t REPEAT_FIRST_MS = 380;
constexpr uint64_t REPEAT_MS = 90;
constexpr size_t SHOWN_BYTES = 34; // the line's width; a longer one scrolls to keep the cursor in view

const char* const PAGE = R"(<rml><head><style>
body { width: 100%; height: 100%; font-family: LatoLatin; font-size: 20dp; color: #dfe6ee; }
#scrim { width: 100%; height: 100%; background-color: #0a0f18e6; display: flex; align-items: center; justify-content: center; }
#panel { width: 640dp; padding: 18dp 20dp; background-color: #172133; border-radius: 14dp; border: 2dp #263347; }
#title { font-size: 24dp; color: #a9b6c6; margin-bottom: 8dp; }
#field { height: 46dp; line-height: 46dp; padding: 0 14dp; margin-bottom: 12dp; background-color: #0e1420; border-radius: 8dp; font-size: 24dp; white-space: pre; overflow: hidden; }
.caret { color: #4fc3b0; }
.row { display: flex; margin-bottom: 6dp; }
.key { width: 54dp; height: 44dp; line-height: 44dp; margin-right: 6dp; text-align: center; background-color: #263347; border-radius: 8dp; }
.act { width: 114dp; height: 44dp; line-height: 44dp; margin-right: 6dp; text-align: center; background-color: #1f2c42; border-radius: 8dp; color: #a9b6c6; }
.sel { background-color: #4fc3b0; color: #0e1420; }
#hint { margin-top: 8dp; font-size: 20dp; white-space: nowrap; color: #6f7d8f; }
</style></head><body><div id="scrim"><div id="panel">
<div id="title"></div><div id="field"></div><div id="keys"></div>
<div id="hint">A type   B delete   X space   Y keys   LB RB cursor   START done   BACK cancel</div>
</div></div></body></rml>)";

std::string escape(const std::string& text)
{
	std::string out;
	for (char c : text) {
		switch (c) {
		case '&': out += "&amp;"; break;
		case '<': out += "&lt;"; break;
		case '>': out += "&gt;"; break;
		default: out += c;
		}
	}
	return out;
}

} // namespace

Osk::Osk() = default;
Osk::~Osk() = default;

bool Osk::Init(int width, int height)
{
	context = Rml::CreateContext("osk", Rml::Vector2i(width, height));
	if (!context)
		return false;
	context->SetDensityIndependentPixelRatio(height >= 640 ? 1.0f : (float)height / 640.0f);
	document = context->LoadDocumentFromMemory(PAGE);
	if (!document) {
		lm_log("osk: its page didn't load");
		return false;
	}
	document->Show();
	return true;
}

void Osk::Begin(const char* ask_title, const char* initial, size_t max_bytes, uint32_t buttons_held)
{
	model = std::make_unique<OskModel>(initial ? initial : "", max_bytes);
	title = ask_title ? ask_title : "";
	accepted = false;
	previous = buttons_held; // the A that opened it is still down
	repeat_at = 0;
	Refresh();
}

void Osk::Refresh()
{
	if (!document || !model)
		return;
	document->GetElementById("title")->SetInnerRML(escape(title));
	// The line, with the caret at the cursor.
	const std::string& text = model->Text();
	size_t cursor = model->Cursor(), from = 0;
	if (cursor > SHOWN_BYTES) {
		from = cursor - SHOWN_BYTES;
		while (from < text.size() && (static_cast<unsigned char>(text[from]) & 0xC0) == 0x80)
			from++;
	}
	document->GetElementById("field")->SetInnerRML(
		escape(text.substr(from, cursor - from)) + "<span class=\"caret\">|</span>" + escape(text.substr(cursor)));
	std::string keys;
	for (int row = 0; row < OskModel::ROWS; row++) {
		keys += "<div class=\"row\">";
		for (int col = 0; col < OskModel::COLS; col++) {
			const char c[2] = { OskModel::Key(model->CurrentPage(), row, col), 0 };
			keys += (model->Row() == row && model->Col() == col) ? "<div class=\"key sel\">" : "<div class=\"key\">";
			keys += escape(c) + "</div>";
		}
		keys += "</div>";
	}
	keys += "<div class=\"row\">";
	for (int action = 0; action < OskModel::ACTIONS; action++) {
		keys += (model->Row() == OskModel::ROWS && model->Col() == action) ? "<div class=\"act sel\">" : "<div class=\"act\">";
		keys += std::string(OskModel::ActionLabel(model->CurrentPage(), action)) + "</div>";
	}
	keys += "</div>";
	document->GetElementById("keys")->SetInnerRML(keys);
}

bool Osk::Update(uint32_t buttons, uint64_t now_ms)
{
	if (!model)
		return false;
	const uint32_t pressed = buttons & ~previous;
	previous = buttons;
	const uint32_t moves = LM_IN_UP | LM_IN_DOWN | LM_IN_LEFT | LM_IN_RIGHT;
	// A move is made when pressed, then again while held, after a pause.
	uint32_t step = pressed & moves;
	if (step)
		repeat_at = now_ms + REPEAT_FIRST_MS;
	else if ((buttons & moves) && now_ms >= repeat_at) {
		step = buttons & moves;
		repeat_at = now_ms + REPEAT_MS;
	}
	if (step & LM_IN_UP) model->Move(0, -1);
	if (step & LM_IN_DOWN) model->Move(0, 1);
	if (step & LM_IN_LEFT) model->Move(-1, 0);
	if (step & LM_IN_RIGHT) model->Move(1, 0);
	if (pressed & LM_IN_A) model->Press();
	if (pressed & LM_IN_B) model->Backspace();
	if (pressed & LM_IN_X) model->Insert(' ');
	if (pressed & LM_IN_Y) model->NextPage();
	if (pressed & LM_IN_LB) model->CursorLeft();
	if (pressed & LM_IN_RB) model->CursorRight();
	if (pressed & LM_IN_START) model->Finish();
	if (pressed & LM_IN_BACK) model->Cancel();
	if (model->Current() != OskModel::State::Typing) {
		accepted = model->Current() == OskModel::State::Done;
		result = model->Text();
		model.reset();
		return true;
	}
	if (step || pressed)
		Refresh();
	return false;
}

void Osk::Render()
{
	if (!context || !model)
		return;
	context->Update();
	context->Render();
}

} // namespace lumen
