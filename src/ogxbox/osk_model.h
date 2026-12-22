// The on-screen keyboard's state, with no drawing, so a PC can test it (tests/osk/test_osk.cpp): the keys, where the
// highlight is, and the line being typed. src/ogxbox/osk.cpp draws it and feeds it the controller.
#pragma once

#include <cstddef>
#include <string>

namespace lumen {

class OskModel {
public:
	enum class State { Typing, Done, Cancelled };
	enum Page { LOWER = 0, UPPER = 1, SYMBOLS = 2, PAGES = 3 };
	enum Action { SHIFT, SPACE, BACKSPACE, DONE, CANCEL, ACTIONS };
	static constexpr int ROWS = 4, COLS = 10; // the character rows; a fifth, of ACTIONS buttons, is under them

	OskModel(const std::string& initial, size_t max_bytes) : text_(initial.substr(0, max_bytes)), max_(max_bytes)
	{
		cursor_ = text_.size();
	}

	// The key at a row of the page: a character, or 0 for none.
	static char Key(int page, int row, int col)
	{
		static const char* const rows[PAGES][ROWS] = {
			{ "1234567890", "qwertyuiop", "asdfghjkl-", "zxcvbnm,._" },
			{ "1234567890", "QWERTYUIOP", "ASDFGHJKL-", "ZXCVBNM,._" },
			{ "!@#$%^&*()", "-_=+[]{};:", "~`'\",.?/\\|", "<>@#/:;?!_" },
		};
		return rows[page][row][col];
	}
	static const char* ActionLabel(int page, int action)
	{
		static const char* const shift[PAGES] = { "ABC", "123", "abc" };
		switch (action) {
		case SHIFT: return shift[page];
		case SPACE: return "Space";
		case BACKSPACE: return "Delete";
		case DONE: return "Done";
		default: return "Cancel";
		}
	}

	const std::string& Text() const { return text_; }
	size_t Cursor() const { return cursor_; }
	int CurrentPage() const { return page_; }
	int Row() const { return row_; }
	int Col() const { return col_; }
	State Current() const { return state_; }

	// The highlight one key over, wrapping along a row; between the characters and the buttons under them, the key
	// above or below the button's middle.
	void Move(int dx, int dy)
	{
		if (dy != 0) {
			const int to = (row_ + dy + ROWS + 1) % (ROWS + 1);
			if (row_ == ROWS && to < ROWS)
				col_ = col_ * COLS / ACTIONS + COLS / ACTIONS / 2;
			else if (row_ < ROWS && to == ROWS)
				col_ = col_ * ACTIONS / COLS;
			row_ = to;
		}
		if (dx != 0) {
			const int width = row_ == ROWS ? ACTIONS : COLS;
			col_ = (col_ + dx + width) % width;
		}
	}

	// A on the highlighted key.
	void Press()
	{
		if (row_ < ROWS) {
			Insert(Key(page_, row_, col_));
			return;
		}
		switch (col_) {
		case SHIFT: NextPage(); break;
		case SPACE: Insert(' '); break;
		case BACKSPACE: Backspace(); break;
		case DONE: state_ = State::Done; break;
		default: state_ = State::Cancelled; break;
		}
	}
	void Insert(char c)
	{
		if (c == 0 || text_.size() + 1 > max_)
			return;
		text_.insert(cursor_, 1, c);
		cursor_++;
	}
	// One whole UTF-8 character before the cursor.
	void Backspace()
	{
		if (cursor_ == 0)
			return;
		size_t from = cursor_ - 1;
		while (from > 0 && (static_cast<unsigned char>(text_[from]) & 0xC0) == 0x80)
			from--;
		text_.erase(from, cursor_ - from);
		cursor_ = from;
	}
	void CursorLeft()
	{
		if (cursor_ == 0)
			return;
		cursor_--;
		while (cursor_ > 0 && (static_cast<unsigned char>(text_[cursor_]) & 0xC0) == 0x80)
			cursor_--;
	}
	void CursorRight()
	{
		if (cursor_ >= text_.size())
			return;
		cursor_++;
		while (cursor_ < text_.size() && (static_cast<unsigned char>(text_[cursor_]) & 0xC0) == 0x80)
			cursor_++;
	}
	void NextPage() { page_ = (page_ + 1) % PAGES; }
	void Finish() { state_ = State::Done; }
	void Cancel() { state_ = State::Cancelled; }

private:
	std::string text_;
	size_t max_;
	size_t cursor_ = 0;
	int page_ = LOWER, row_ = 1, col_ = 0;
	State state_ = State::Typing;
};

} // namespace lumen
