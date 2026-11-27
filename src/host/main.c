/* lumen_host: Lumen's core on a PC, without a screen, for tests and for writing plugins. It runs a script of button
 * presses and waits against a simulated clock, and prints the screen as text when asked:
 *   lumen_host --base <folder> [--lua <code>] <step>...
 * Steps: up, down, left, right, a, b, x, y, lb, rb, start, back (a press, then a frame); wait:<ms> (frames of 16 ms
 * until that much time has passed); screen (prints the screen). The screen is a grid of 64x36 cells, each 20x20
 * pixels, the size of a character at the list's scale, 2: text lands in the cell of its top-left corner. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "lm_app.h"
#include "lm_lua.h"
#include "platform_host.h"

enum {
	CELL = 2 * LM_CELL_W,
	COLUMNS = LM_SCREEN_W / CELL,
	ROWS = LM_SCREEN_H / LM_CELL_H,
	FRAME_MS = 16,
};

typedef struct grid {
	char cells[ROWS][COLUMNS];
} grid;

static void grid_fill(void *context, int32_t x, int32_t y, int32_t w, int32_t h, uint32_t argb)
{
	(void)context, (void)x, (void)y, (void)w, (void)h, (void)argb;
}

static void grid_text(void *context, int32_t x, int32_t y, uint32_t scale, uint32_t argb, const char *utf8)
{
	(void)argb;
	grid *g = context;
	int32_t column = (x + CELL / 2) / CELL;
	const int32_t row = (y + LM_CELL_H / 2) / LM_CELL_H;
	if (row < 0 || row >= ROWS)
		return;
	for (const unsigned char *p = (const unsigned char *)utf8; *p; p++) {
		if ((*p & 0xC0) == 0x80)
			continue;
		char c = *p < 0x80 ? (char)*p : '*';
		/* The marker beside the selected row, and the scroll arrows. */
		if (p[0] == 0xE2 && p[1] == 0x80 && p[2] == 0xBA)
			c = '>';
		else if (p[0] == 0xE2 && p[1] == 0x96 && p[2] == 0xB2)
			c = '^';
		else if (p[0] == 0xE2 && p[1] == 0x96 && p[2] == 0xBC)
			c = 'v';
		if (column >= 0 && column < COLUMNS)
			g->cells[row][column] = c;
		column += scale > 2 ? (int32_t)scale / 2 : 1;
	}
}

static void print_screen(lm_app *app)
{
	grid g;
	memset(g.cells, ' ', sizeof g.cells);
	const lm_canvas canvas = { &g, grid_fill, grid_text };
	lm_app_draw(app, &canvas);
	printf("+%.*s+\n", COLUMNS, "----------------------------------------------------------------");
	for (int row = 0; row < ROWS; row++) {
		int end = COLUMNS;
		while (end > 0 && g.cells[row][end - 1] == ' ')
			end--;
		if (end == 0)
			continue;
		printf("|%.*s\n", end, g.cells[row]);
	}
	printf("+\n");
}

static void frame(lm_app *app, uint32_t buttons)
{
	host_now_ms += FRAME_MS;
	lm_app_frame(app, host_now_ms, buttons);
}

static uint32_t button_of(const char *name)
{
	static const struct {
		const char *name;
		uint32_t bit;
	} buttons[] = {
		{ "up", LM_IN_UP }, { "down", LM_IN_DOWN }, { "left", LM_IN_LEFT }, { "right", LM_IN_RIGHT },
		{ "a", LM_IN_A }, { "b", LM_IN_B }, { "x", LM_IN_X }, { "y", LM_IN_Y }, { "lb", LM_IN_LB },
		{ "rb", LM_IN_RB }, { "start", LM_IN_START }, { "back", LM_IN_BACK },
	};
	for (size_t i = 0; i < sizeof buttons / sizeof buttons[0]; i++)
		if (strcmp(name, buttons[i].name) == 0)
			return buttons[i].bit;
	return 0;
}

int main(int argc, char **argv)
{
	const char *base = ".";
	int first_step = 1;
	const char *code = NULL;
	for (; first_step < argc; first_step++) {
		if (strcmp(argv[first_step], "--base") == 0 && first_step + 1 < argc)
			base = argv[++first_step];
		else if (strcmp(argv[first_step], "--lua") == 0 && first_step + 1 < argc)
			code = argv[++first_step];
		else
			break;
	}
	static lm_app app;
	if (lm_app_init(&app, base) != 0) {
		fprintf(stderr, "lumen_host: the app didn't start\n");
		return 1;
	}
	int status = 0;
	if (code && (app.lua == NULL || lm_lua_run(app.lua, code, "=--lua") != 0))
		status = 1;
	frame(&app, 0);
	for (int i = first_step; i < argc && !host_exited && !host_launched[0]; i++) {
		const char *step = argv[i];
		if (strcmp(step, "screen") == 0) {
			print_screen(&app);
		} else if (strncmp(step, "wait:", 5) == 0) {
			const uint64_t until = host_now_ms + strtoull(step + 5, NULL, 10);
			while (host_now_ms < until)
				frame(&app, 0);
		} else if (button_of(step)) {
			frame(&app, button_of(step));
			frame(&app, 0);
		} else {
			fprintf(stderr, "lumen_host: unknown step %s\n", step);
			status = 2;
			break;
		}
	}
	lm_app_free(&app);
	return status;
}
