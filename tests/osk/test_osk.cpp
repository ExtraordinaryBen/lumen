// The on-screen keyboard's model (src/ogxbox/osk_model.h): typing, the pages, the cursor, the limit and the highlight.
#include <cstdio>
#include <string>

#include "osk_model.h"

using lumen::OskModel;

static int failures;
#define CHECK(cond) do { if (!(cond)) { printf("FAIL line %d: %s\n", __LINE__, #cond); failures++; } } while (0)

// Moves the highlight to a key by walking, as the controller does.
static void go(OskModel& m, int row, int col)
{
	for (int i = 0; i < 20 && m.Row() != row; i++) m.Move(0, 1);
	for (int i = 0; i < 20 && m.Col() != col; i++) m.Move(1, 0);
}

int main()
{
	{
		OskModel m("ab", 20);
		CHECK(m.Text() == "ab" && m.Cursor() == 2);
		go(m, 1, 0); m.Press(); // q
		go(m, 0, 9); m.Press(); // 0
		CHECK(m.Text() == "ab" "q0");
		m.Backspace();
		CHECK(m.Text() == "abq");
	}
	{
		OskModel m("", 20);
		go(m, 4, OskModel::SHIFT); m.Press(); // to capitals
		CHECK(m.CurrentPage() == OskModel::UPPER);
		go(m, 1, 0); m.Press();
		CHECK(m.Text() == "Q");
		go(m, 4, OskModel::SHIFT); m.Press(); // symbols
		CHECK(m.CurrentPage() == OskModel::SYMBOLS);
		go(m, 2, 0); m.Press();
		CHECK(m.Text() == "Q~");
		go(m, 4, OskModel::SHIFT); m.Press(); // back to lower case
		CHECK(m.CurrentPage() == OskModel::LOWER);
	}
	{
		OskModel m("", 3);
		for (int i = 0; i < 5; i++) m.Insert('x');
		CHECK(m.Text() == "xxx"); // the limit, in bytes
		OskModel n("toolong", 3);
		CHECK(n.Text() == "too");
	}
	{
		OskModel m("a\xC3\xA9" "b", 20); // a, e-acute (two bytes), b
		m.CursorLeft();
		CHECK(m.Cursor() == 3);
		m.CursorLeft();
		CHECK(m.Cursor() == 1); // over the whole character
		m.CursorRight(); m.CursorRight(); m.CursorRight(); // stops at the end
		CHECK(m.Cursor() == 4);
		m.CursorLeft(); m.Backspace();
		CHECK(m.Text() == "ab"); // took the whole character
		m.Insert('-');
		CHECK(m.Text() == "a-b");
	}
	{
		OskModel m("", 20);
		m.Move(0, 1); // the highlight starts on the second row; down from there
		CHECK(m.Row() == 2);
		go(m, 3, 4);
		m.Move(0, 1);
		CHECK(m.Row() == OskModel::ROWS && m.Col() == 2); // the key above the middle of Space, Delete
		m.Move(0, 1);
		CHECK(m.Row() == 0); // wraps to the top
		go(m, 4, 0); m.Move(-1, 0);
		CHECK(m.Col() == OskModel::ACTIONS - 1); // wraps along the buttons
		m.Move(0, -1);
		CHECK(m.Row() < OskModel::ROWS && m.Col() == 9);
	}
	{
		OskModel m("x", 20);
		go(m, 4, OskModel::DONE); m.Press();
		CHECK(m.Current() == OskModel::State::Done);
		OskModel c("x", 20);
		go(c, 4, OskModel::CANCEL); c.Press();
		CHECK(c.Current() == OskModel::State::Cancelled);
		OskModel s("", 20);
		go(s, 4, OskModel::SPACE); s.Press();
		CHECK(s.Text() == " ");
	}
	for (int page = 0; page < OskModel::PAGES; page++)
		for (int r = 0; r < OskModel::ROWS; r++)
			for (int c = 0; c < OskModel::COLS; c++)
				CHECK(OskModel::Key(page, r, c) != 0); // every key has a character
	printf(failures ? "osk: %d failed\n" : "osk: all passed\n", failures);
	return failures != 0;
}
