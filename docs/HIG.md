# Lumen's interface guidelines

How Lumen's pages look, behave and speak, so that knowing one is knowing them all. They're for Lumen's own pages and
for plugins'. docs/UI.md says how the UI is built and what each page has, docs/THEMES.md how it can look.

A change that breaks a rule here either has a reason worth writing down, under "Exceptions", or changes the rule.

## What it's for

Someone on a sofa, three metres from a television, with a controller. So:

1. **What A does is never a surprise.** It does the likeliest thing to what's selected, and what can't be undone asks first.
2. **B always gets you out**, one step at a time, and never loses anything.
3. **Every button that does something is in the footer.** Nobody should have to try them to find out.
4. **Nothing waits without saying so**, and what takes long doesn't hold the rest up.
5. **Words over symbols.** An icon or a colour helps; it's never the only sign of anything.

## Buttons

| Button | Always | |
| --- | --- | --- |
| A | the likeliest thing | opens, starts, chooses, or moves a setting on to its next value |
| B | back | up a folder, out of a page, out of a dialog without an answer |
| X | a quick switch on what's selected | favorite on the games, mark in Files and the folder browser; in the text editor, save |
| Y | more, for what's selected | a menu of actions, or the item's own page |
| Start | the menu of where you are | the Menu on the games, the folder's menu in Files and the folder browser |
| Back | music, on the games | nothing elsewhere |
| D-pad, left stick | move | up and down go round at a list's ends; left and right go eight rows |
| LB, RB | the next one along | the kind of game, the track, the picture; in a list, eight rows |
| LT, RT | scroll | faster the further down |

- Now Playing and the photo viewer have no list, so X and Y there are what's wanted most: shuffle and stop, the
  interval and the slideshow.
- On the original Xbox, LB and RB are White and Black. Name them so in anything that's read there.
- Don't ask for two buttons at once, a long press or a double press.

### The footer's hints

One to three words a button, small letters, a verb where there is one: "open", "mark", "actions". In the order A, B, X,
Y, Start, except on the games, where B does nothing. They must fit one line at 640x480. They change with what's
selected only when what A does changes with it: on a row that only says something, A isn't there.

## Pages, dialogs and notifications

Choose by what the player is doing:

| | Use | Example |
| --- | --- | --- |
| Going somewhere, to look around or stay a while | a **page** | Files, an album, a game's page |
| Choosing what to do to something | a **menu** (a dialog of options) | Y in Files |
| Answering a question before going on | a **dialog** | "Delete Halo 3?" |
| Watching something that has to finish | a **dialog with a bar** | copying |
| Being told something that needs no answer | a **notification** | "Copied 12 files" |
| Changing a setting | A on its row, at once | Clock: 24-hour |

A question is never a page: a page made of "Delete" and "Keep it" rows looks like somewhere you've gone.

There's one dialog at a time. One answered may open the next (Delete in a menu opens the question), but no more than two
in a row.

### Lists

- Folders come before files; then by name, ignoring case, unless the player has sorted otherwise.
- A row is a label and, at its right, one short detail: a size, a count, a value. Parts of a detail are joined with
  " · ".
- The title is the words of the row that opened it, or the name of the thing it's about.
- What's in effect among choices says "in use", in lower case like any fact (folder, marked, installed). A value A moves
  on has a capital: On, Off, Yes, No, Covers.
- Going back selects what you came from. A page that refreshes keeps the selection, by name rather than by place.
- An empty page says so, and what to do about it: "Nothing here. Start has New folder, B goes up."
- What's done to the page as a whole goes in Start's menu, not in rows among its items. A page of settings, or one
  whose main purpose is adding to it ("Add folders..."), can have such a row, first.
- The footer's right side has the page's status, when it has one: how many are marked, the free space.

### Menus

- The title is the thing it's about, not "Actions".
- The first option is what A would do, or the likeliest; then the others; Delete near the end.
- Only what can be done now is offered. Nothing is greyed out.
- At most 12 options. An option that opens another menu is worded as one: "Sort by".

### Questions

- **The title is the whole question**, naming the thing: "Delete Halo 3?", "Save the changes to notes.txt?". It has
  to make sense to someone who reads nothing else.
- **The words under it say what will happen**, not the question again: "The folder and everything in it are deleted.
  This can't be undone."
- **Buttons are verbs** that answer the title: "Delete", "Save", "Stop". Never "Yes", "No" or, for a question, "OK".
- **Backing out is on the left, the main action on the right**: "Cancel, Delete"; "Keep editing, Don't save, Save";
  "Close, Remove, Start". Use "Close" when there's nothing to cancel.
- **What's selected first** is the main action, unless it deletes, replaces, or lets in something that isn't trusted.
  Then it's the choice that loses nothing.
- **B is the leftmost button's answer, or a safer one.** It never does the thing asked about.

### When to ask

Ask before what can't be undone or takes long to do again: deleting, replacing, stopping a big download, closing with
changes unsaved. Don't ask before what's easily put back: marking, a setting, taking a game out of the queue, leaving
Lumen, a folder no longer looked in. A question people always answer the same way teaches them not to read.

### Things that take time

| It takes | Show |
| --- | --- |
| under half a second | nothing but the result |
| longer, and the player waits for it | a dialog with a bar: what's done of how much, and once it's known, the speed and the time left |
| longer, and nobody need wait | a notification when it's done; a download also has its bar in the header |

- Nothing slow runs on the main thread: the page keeps moving at every moment.
- Anything over a few seconds can be cancelled, and cancelling leaves what was there before as it was.
- Work that can go on by itself has "Hide", which is B and is selected; "Cancel" is on the left. Its page has a way back
  to it.
- What would break it off, such as starting a game, is refused with why.

### Notifications

One sentence, no full stop, four seconds: what happened, in the past tense ("Moved 3 files"), or why it can't. If it
needs more than a sentence, or the player must have seen it, it's a dialog: a copy that stops half way, say. An open dialog is drawn over notifications, so nothing hides its buttons.

## Words

- **Plain and short.** What a friend would say. "There's one of that name already", not "Error: file exists".
- **Sentence case** everywhere: "New folder", "Game Share" (a name keeps its capitals).
- **Say what it is, not what it's called inside**: no "null", "I/O error" or function names. A system's own message can
  follow a colon, as it helps in a bug report: "Copying Halo 3 stopped: can't write ...: No space left".
- **An error says what, why, and what to do** if there's something: "Not enough room: it takes 7.0 GB, and 3.1 GB is free".
- **The same word for the same thing:**

| Say | Not |
| --- | --- |
| game | title, app, content |
| folder | directory |
| drive | device, volume |
| start (a game) | launch, run |
| scan (for games) | rescan, refresh |
| in use (of several choices) | chosen, current, now |
| looking for / checking (a download) | contacting, searching / verifying |
| delete (it's gone) / remove (it leaves a list, the files stay) | the other way round |
| mark | select, tick (the selection is the row you're on) |
| choose | click, press OK |
| Cancel (nothing happens) / Close (nothing to cancel) | Dismiss, Exit |

- **Numbers:** "1 file", "2 files". Sizes with `lm_size_text` ("7.0 GB"), or in bytes and KB for small files. Dates as
  2026-12-30, times by the player's Clock setting. " · " between facts, "..." on a label that asks for more ("Add folders...") or on what's
  under way ("Fetching...").
- **American spelling** on screen: color, favorite, visualizer.

## Looks

- **Colours come from the palette** (docs/THEMES.md), never written in: the player's color scheme has to reach
  everything. The accent is for the selection, and for what's on or marked. Amber is only for the disc.
- **Colour or an icon never stands alone.** A marked row has a tick and says "marked"; a missing folder says "not there".
- **Text** is 18dp or larger at 720p, and 15 pixels or larger at 480p (only a cover's download percent is smaller). Two sizes on a page, besides its title.
- **Long names are cut with "..."** at the end; a path is cut in the middle, as its end is what tells it from others.
- **Everything has to work at 1280x720 and 640x480**, and in each theme that comes with Lumen. Look at all of them:
  `lumen_host --size 640x480 ... shot:<file>` (docs/BUILDING.md).
- **Room:** keep to the page's own margins, which are a television's safe area.
- **Movement** says where something went, in 0.1 to 0.3 s. Nothing moves by itself but what's playing, or under way.

### Icons

White on nothing, 32x32, in `ui/images/icons/`, drawn by `tools/make_icons.py`, coloured by the stylesheet
(`image-color`). One shape, filled, that reads at 20 pixels. They say what kind of thing a row is where a list mixes
kinds: Files. A list of one kind of thing has none.

## For plugins

A plugin's page is one of Lumen's, so all of this holds. In particular:

- Ask with `lumen.dialog`, its buttons `{ "Cancel", "Delete" }` in that order. The first is selected unless you say
  otherwise with `selected`: say so when the main action is harmless.
- Put the plugin's entry where it belongs, with `lumen.menu`'s `area`, not only under Plugins.
- Do anything slow in a task, with a bar when the player waits for it and "Cancel" on it.
- An empty page is words, not a row: `empty` in `lumen.page`, and `page:set_empty`.
- Lua has no menus of options yet: use a page of rows.

## In the code

| For | Use |
| --- | --- |
| A page | `lm_app_push_page`, `lm_page_add`; its `status`, `empty` and an item's `icon` |
| A question | `lm_dialog_ask`; set `app->dialog.back` when B isn't "cancel" |
| A menu | `lm_dialog_menu` |
| A notification | `lm_app_notify` |
| A line of text | `lm_app_ask_text` |
| The hints | `ShowHints` in `src/ui/shell.cpp`: a page whose buttons do something of their own has its line there |

## Checking a change

- [ ] The footer names every button that does something, and fits at 640x480.
- [ ] A does the likeliest thing. B goes back and loses nothing.
- [ ] What can't be undone asks first, in a dialog, with the safe button selected.
- [ ] Buttons are verbs, backing out on the left.
- [ ] The empty page, the failure and the long name have each been looked at.
- [ ] It's been looked at at both sizes and in each theme.
- [ ] It has a test in `tests/run_host.sh`.

## Exceptions

What doesn't follow the rules yet, to be put right when next worked on:

- **A game's page** (Y on a game) is a page and not a menu, as it also shows what the game is, and plugins add to it.
- **Photos and Music** list their files without icons, being lists of one kind of thing; an album's row has none for a CD.
- **Installing homebrew** can be cancelled but not hidden: its dialog stays until it's done.
