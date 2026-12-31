// lumen_host: Lumen's core on a PC without a window, for tests and for writing plugins. It runs a script of button
// presses and waits against a simulated clock:
//   lumen_host --base <folder> [--lua <code>] [--size <width>x<height>] [--soft-edges] <step>...
// The UI is 1280x720 unless --size says otherwise (640x480 is the original Xbox's usual picture).
// Steps: up, down, left, right, a, b, x, y, lb, rb, start, back (a press, then a frame); wait:<ms> (frames of 16 ms
// until that much time has passed); real:<ms> (frames for that long by the PC's clock, a frame each 16 ms of it, for
// what waits on the network); type:<text> and type-cancel (answer the question Lumen is asking for text, as the
// console's keyboard would); lt:<n> and rt:<n> (a trigger held n of 255 down until the next such step; 0 lets go);
// pick:<label> and select:<label> (the top page's item with that label, else the first whose
// label starts with it, or an open dialog's button or option, selected, and with pick: chosen, as A does; no such one ends
// the script); guide-open and
// guide-close (as if the Guide opened or closed); screen (prints the top page as text: the open pages' titles, its rows
// with '>' at the selected one, and the notifications showing); shot:<file.png> (the UI drawn in software, saved); and
// pixel:<x>,<y> (what the UI drew there, as AARRGGBB). The UI starts only for a script with shot: or pixel: steps.
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <memory>
#include <string>
#include <thread>

#include "render_soft.h"
#include "shell.h"
#include "ui_model.h"

extern "C" {
#include "lm_app.h"
#include "lm_lua.h"
#include "platform_host.h"
}

namespace {

int screen_width = 1280;
int screen_height = 720;
constexpr uint64_t FRAME_MS = 16;
constexpr uint32_t BACKGROUND = 0xFF0E1420;

lm_app app;

// The UI, when the script wants to see it.
struct Ui {
	lumen::RenderSoft render{ screen_width, screen_height };
	lumen::Shell shell;
	bool drawn = false;

	void Draw()
	{
		if (drawn)
			return;
		render.Clear(BACKGROUND);
		shell.Render();
		drawn = true;
	}
};
std::unique_ptr<Ui> ui;

// How far down the triggers are held, 0 to 255, by the steps lt:<n> and rt:<n>, until they say otherwise.
int held_triggers[2];

void frame(uint32_t buttons)
{
	host_now_ms += FRAME_MS;
	lm_app_set_triggers(&app, held_triggers[0], held_triggers[1]);
	lm_app_frame(&app, host_now_ms, buttons);
	if (ui) {
		ui->shell.Update(host_now_ms);
		ui->drawn = false;
	}
}

// The top page as text, with the notifications showing: what the "screen" step prints.
std::string screen_text()
{
	const lm_page* page = lm_app_top(&app);
	std::string text = "+----\n|";
	for (size_t i = 0; i < app.depth; i++)
		text += std::string(i ? " > " : "") + app.stack[i]->title;
	if (page->kind == LM_PAGE_GAMES && app.covers)
		text += " [covers]";
	text += "\n";
	char line[1024];
	for (size_t i = 0; i < page->count; i++) {
		snprintf(line, sizeof line, "|%s %-40s %s\n", i == page->selected ? ">" : " ", page->items[i].label,
			page->items[i].detail);
		text += line;
	}
	if (page->count == 0)
		text += std::string("|  ") + page->empty + "\n";
	for (const lm_toast& toast : app.toasts)
		if (toast.until_ms > app.now_ms)
			text += std::string("|* ") + toast.text + "\n";
	if (app.dialog.id) {
		const lm_dialog& dialog = app.dialog;
		text += std::string("|[ ") + dialog.title + "\n|[ " + dialog.text + "\n";
		if (dialog.progress >= 0)
			text += "|[ " + std::to_string(dialog.progress / 10) + "% " + dialog.status + "\n";
		text += "|[";
		for (int i = 0; i < dialog.button_count; i++)
			text += std::string(i == dialog.selected ? " >" : " ") + dialog.buttons[i];
		text += "\n";
	}
	if (page->status[0])
		text += std::string("|_ ") + page->status + "\n";
	return text + "+\n";
}

void print_screen()
{
	fputs(screen_text().c_str(), stdout);
}

uint32_t button_of(const char* name)
{
	static const struct {
		const char* name;
		uint32_t bit;
	} buttons[] = {
		{ "up", LM_IN_UP }, { "down", LM_IN_DOWN }, { "left", LM_IN_LEFT }, { "right", LM_IN_RIGHT },
		{ "a", LM_IN_A }, { "b", LM_IN_B }, { "x", LM_IN_X }, { "y", LM_IN_Y }, { "lb", LM_IN_LB },
		{ "rb", LM_IN_RB }, { "start", LM_IN_START }, { "back", LM_IN_BACK },
	};
	for (const auto& entry : buttons)
		if (strcmp(name, entry.name) == 0)
			return entry.bit;
	return 0;
}

} // namespace

int main(int argc, char** argv)
{
	std::string base = ".";
	int first_step = 1;
	const char* code = nullptr;
	for (; first_step < argc; first_step++) {
		if (strcmp(argv[first_step], "--base") == 0 && first_step + 1 < argc)
			base = argv[++first_step];
		else if (strcmp(argv[first_step], "--lua") == 0 && first_step + 1 < argc)
			code = argv[++first_step];
		else if (strcmp(argv[first_step], "--size") == 0 && first_step + 1 < argc) {
			if (sscanf(argv[++first_step], "%dx%d", &screen_width, &screen_height) != 2 || screen_width < 64 || screen_height < 64 ||
				screen_width > 4096 || screen_height > 4096) {
				fprintf(stderr, "lumen_host: bad --size %s\n", argv[first_step]);
				return 2;
			}
		} else if (strcmp(argv[first_step], "--soft-edges") == 0)
			lumen::ui_model_soften_edges(true); // which its own renderer doesn't need, to try them
		else
			break;
	}
	// Absolute, as the console's game:\ is, so the UI can tell game folders from its own files.
	base = std::filesystem::absolute(base).lexically_normal().string();
	if (lm_app_init(&app, base.c_str()) != 0) {
		fprintf(stderr, "lumen_host: the app didn't start\n");
		return 1;
	}
	int status = 0;
	if (code && (app.lua == nullptr || lm_lua_run(app.lua, code, "=--lua") != 0))
		status = 1;
	for (int i = first_step; i < argc; i++) {
		if (strncmp(argv[i], "shot:", 5) == 0 || strncmp(argv[i], "pixel:", 6) == 0) {
			ui = std::make_unique<Ui>();
			if (!ui->shell.Init(ui->render, screen_width, screen_height, app)) {
				fprintf(stderr, "lumen_host: the UI didn't start\n");
				ui->shell.Shutdown();
				ui.reset();
				status = 1;
			}
			break;
		}
	}
	frame(0);
	for (int i = first_step; i < argc && !host_exited && !host_launched[0]; i++) {
		const char* step = argv[i];
		if (strcmp(step, "screen") == 0) {
			print_screen();
		} else if (strncmp(step, "wait:", 5) == 0) {
			const uint64_t until = host_now_ms + strtoull(step + 5, nullptr, 10);
			while (host_now_ms < until)
				frame(0);
		} else if (strncmp(step, "type:", 5) == 0 || strcmp(step, "type-cancel") == 0) {
			if (!host_text_pending)
				fprintf(stderr, "lumen_host: %s, but nothing asks for text\n", step);
			if (step[4] == ':')
				host_text_reply(step + 5);
			else
				host_text_cancel();
			frame(0);
		} else if (strcmp(step, "guide-open") == 0 || strcmp(step, "guide-close") == 0) {
			host_system_ui = step[6] == 'o';
			frame(0);
		} else if (strncmp(step, "real:", 5) == 0) {
			const auto start = std::chrono::steady_clock::now();
			const auto length = std::chrono::milliseconds(strtoull(step + 5, nullptr, 10));
			while (std::chrono::steady_clock::now() - start < length && !host_exited && !host_launched[0]) {
				std::this_thread::sleep_for(std::chrono::milliseconds(FRAME_MS));
				frame(0);
			}
		} else if (strncmp(step, "until:", 6) == 0 || strncmp(step, "until-not:", 10) == 0) {
			// Real time passing until the screen has this text, or until it hasn't (up to 30 s), for what the network
			// does in its own time: a test waits for the thing rather than guessing how long it takes.
			const bool gone = step[5] == '-';
			const char* text = strchr(step, ':') + 1;
			const auto start = std::chrono::steady_clock::now();
			const auto limit = std::chrono::seconds(30);
			auto done = [&] { return (screen_text().find(text) == std::string::npos) == gone; };
			bool finished = done();
			while (!finished && std::chrono::steady_clock::now() - start < limit && !host_exited && !host_launched[0]) {
				std::this_thread::sleep_for(std::chrono::milliseconds(FRAME_MS));
				frame(0);
				finished = done();
			}
			if (!finished)
				printf("%s: \"%s\" not %s in 30 s\n", gone ? "until-not" : "until", text, gone ? "gone" : "seen");
		} else if (strncmp(step, "shot:", 5) == 0) {
			if (!ui)
				continue;
			ui->Draw();
			if (ui->render.SavePng(step + 5)) {
				printf("shot: %s\n", step + 5);
			} else {
				fprintf(stderr, "lumen_host: couldn't write %s\n", step + 5);
				status = 1;
			}
		} else if (strncmp(step, "pixel:", 6) == 0) {
			int x = -1, y = -1;
			if (sscanf(step + 6, "%d,%d", &x, &y) != 2 || x < 0 || y < 0 || x >= screen_width || y >= screen_height) {
				fprintf(stderr, "lumen_host: bad step %s\n", step);
				status = 2;
				break;
			}
			if (!ui)
				continue;
			ui->Draw();
			printf("pixel %d,%d = %08X\n", x, y, ui->render.Pixel(x, y));
		} else if (strncmp(step, "lt:", 3) == 0 || strncmp(step, "rt:", 3) == 0) {
			// The trigger held that far down (0 to 255; 0 lets go) for the frames after.
			held_triggers[step[0] == 'r'] = atoi(step + 3);
			frame(0);
		} else if (strncmp(step, "pick:", 5) == 0 || strncmp(step, "select:", 7) == 0) {
			// The top page's item labelled so (else the first whose label starts so) selected, and with pick: chosen,
			// so the tests name what they go to rather than count rows to it.
			const char* label = strchr(step, ':') + 1;
			if (app.dialog.id) {
				// An open dialog's button or option instead, as it has the controller.
				lm_dialog& dialog = app.dialog;
				int button = -1;
				for (int pass = 0; pass < 2 && button < 0; pass++)
					for (int j = 0; j < dialog.button_count && button < 0; j++)
						if (pass == 0 ? strcmp(dialog.buttons[j], label) == 0
									  : strncmp(dialog.buttons[j], label, strlen(label)) == 0)
							button = j;
				if (button < 0) {
					fprintf(stderr, "lumen_host: %s: no such button on %s\n", step, dialog.title);
					status = 2;
					break;
				}
				dialog.selected = button;
				dialog.version++;
				frame(0);
				if (step[0] == 'p') {
					frame(LM_IN_A);
					frame(0);
				}
				continue;
			}
			lm_page* page = lm_app_top(&app);
			size_t found = SIZE_MAX;
			for (size_t pass = 0; page && pass < 2 && found == SIZE_MAX; pass++)
				for (size_t j = 0; j < page->count && found == SIZE_MAX; j++)
					if (pass == 0 ? strcmp(page->items[j].label, label) == 0
								  : strncmp(page->items[j].label, label, strlen(label)) == 0)
						found = j;
			if (found == SIZE_MAX) {
				fprintf(stderr, "lumen_host: %s: no such item on %s\n", step, page ? page->title : "no page");
				status = 2;
				break;
			}
			page->selected = found;
			frame(0);
			if (step[0] == 'p') {
				frame(LM_IN_A);
				frame(0);
			}
		} else if (button_of(step)) {
			frame(button_of(step));
			frame(0);
		} else {
			fprintf(stderr, "lumen_host: unknown step %s\n", step);
			status = 2;
			break;
		}
	}
	if (ui) {
		ui->shell.Shutdown();
		printf("left over: %zu geometries, %zu textures\n", ui->render.Geometries(), ui->render.Textures());
		ui.reset();
	}
	lm_app_free(&app);
	return status;
}
