#!/usr/bin/env bash
# Lumen on a PC (lumen_host): navigation, launching, the library, the plugin API (including a plugin that fails, one
# stuck in a loop, and one that won't parse), and the UI drawn in software. Run by ctest, or:
#   tests/run_host.sh <lumen_host> <dist/Lumen> [<native plugins built for the tests> [<lgsd>]]
set -uo pipefail
HOST=${1:?lumen_host}
DIST=${2:?dist/Lumen}
NATIVE=${3:-}
LGSD=${4:-}
LGS_PIDS=""
WORK=$(mktemp -d)
SERVER_PID=""
trap '[ -n "$SERVER_PID" ] && kill "$SERVER_PID" 2>/dev/null; [ -n "$LGS_PIDS" ] && kill $LGS_PIDS 2>/dev/null; rm -rf "$WORK"' EXIT
failures=0

check() { # name, then a command that must succeed
	local name=$1
	shift
	if "$@"; then
		echo "PASS: $name"
	else
		echo "FAIL: $name"
		failures=$((failures + 1))
	fi
}
has() { grep -qF -- "$1" "$WORK/out"; }
lacks() { ! grep -qF -- "$1" "$WORK/out"; }
# The last screen printed, from its top border on.
last_screen_has() { awk '/^\+-/{buf=""} {buf=buf $0 "\n"} END{printf "%s", buf}' "$WORK/out" | grep -qF -- "$1"; }
run() {
	"$HOST" --base "$WORK/base" "$@" >"$WORK/out" 2>&1
	# A sanitizer build fails on what the sanitizers find.
	if grep -qE "runtime error:|AddressSanitizer|LeakSanitizer" "$WORK/out"; then
		echo "FAIL: sanitizer report for: $*"
		grep -E -A5 "runtime error:|Sanitizer" "$WORK/out" | head -20
		failures=$((failures + 1))
	fi
}

# Parts, each a ctest test of its own so they run side by side (CMakeLists.txt): those that wait on real time,
# Files, the pages after it, and the rest, main. LUMEN_HOST_PART names the one to run; without it, all of them run, in this order.
part() { [ -z "${LUMEN_HOST_PART:-}" ] || [ "$LUMEN_HOST_PART" = "$1" ]; }
MAKE_XEX="python3 $(dirname "$0")/make_xex.py"
MAKE_STFS="python3 $(dirname "$0")/make_stfs.py"
runlib_base() {
	"$HOST" --base "$HOST_BASE" "$@" >"$WORK/out" 2>&1
	if grep -qE "runtime error:|AddressSanitizer|LeakSanitizer" "$WORK/out"; then
		echo "FAIL: sanitizer report for: $*"
		grep -E -A5 "runtime error:|Sanitizer" "$WORK/out" | head -20
		failures=$((failures + 1))
	fi
}
# The packages' base, for the main part's package tests and the network part's.
PKG="$WORK/pkg"
runpkg() { HOST_BASE="$PKG" runlib_base "$@"; }
make_pkg() {
	G="$PKG/games"
	mkdir -p "$G/58410001/00007000/ABCDEF01.data" "$G/Arcade Thing/584111F0/000D0000" "$G/4C410099/00005000" \
		"$G/4D5309F0/00007000" "$G/4D5309F1/00007000" "$G/4D5309F2/00007000" "$G/plainxex"
	cp -r "$DIST/lib" "$DIST/ui" "$PKG/"
	$MAKE_STFS "$G/58410001/00007000/ABCDEF01" 58410001 "Alpha Demand" --icon
	echo "data, not a package" >"$G/58410001/00007000/ABCDEF01.data/Data0000"
	$MAKE_STFS "$G/Arcade Thing/584111F0/000D0000/0000ABCD" 584111F0 "Café Arcade" --type arcade --magic PIRS
	$MAKE_STFS "$G/4C410099/00005000/4C410099" 4C410099 "Original Box" --type xbox --magic CON
	$MAKE_STFS "$G/4D5309F0/00007000/DISC0001" 4D5309F0 "Two Discs" --disc 1/2
	$MAKE_STFS "$G/4D5309F0/00007000/DISC0002" 4D5309F0 "Two Discs" --disc 2/2
	$MAKE_STFS "$G/4D5309F1/00007000/SAVE0001" 4D5309F1 "A Save" --type save
	echo "not a package" >"$G/4D5309F2/00007000/JUNK0001"
	$MAKE_XEX "$G/plainxex/default.xex" 4D5309F3 "Plain Xex"
}

# A base folder like the console's: lib/ from dist, games, and test plugins.
mkdir -p "$WORK/base/games/Zeta" "$WORK/base/games/alpha" "$WORK/base/games/Not a game" "$WORK/base/plugins"
cp -r "$DIST/lib" "$DIST/ui" "$WORK/base/"
touch "$WORK/base/games/Zeta/default.xex" "$WORK/base/games/alpha/default.xex"
# A cover for alpha (tests/cover.png, the old logo); Zeta gets a card with its name.
cp "$(dirname "$0")/cover.png" "$WORK/base/games/alpha/cover.png"
mkdir -p "$WORK/base/plugins/a_pages" "$WORK/base/plugins/b_broken" "$WORK/base/plugins/c_loop" \
	"$WORK/base/plugins/d_syntax"
cat >"$WORK/base/plugins/a_pages/main.lua" <<'EOF'
local opened = 0
lumen.menu("Test page", function()
	opened = opened + 1
	local page
	page = lumen.page({
		title = "Test " .. opened,
		items = {
			{ label = "First", detail = "one", action = function(item) lumen.notify("chose " .. item.label) end },
			"Plain",
			{ label = "Close me", action = function() page:close() end },
			{ label = "Rename", action = function() page:set_title("Renamed") end },
			{ label = "Later", action = function() lumen.after(500, function() lumen.notify("later fired") end) end },
		},
		on_back = function() lumen.notify("back pressed") return false end,
	})
end)
lumen.menu("Sticky", function()
	lumen.page({ title = "Sticky", items = { "x" }, on_back = function() lumen.notify("staying") return true end })
end)
lumen.spawn(function()
	lumen.sleep(100)
	lumen.log("task woke")
	lumen.sleep(10)
	lumen.log("task done")
end)
local ok, err = pcall(lumen.sleep, 10)
lumen.log("sleep outside a task: " .. tostring(ok) .. " " .. tostring(tostring(err):match("works only inside")))
lumen.log("join " .. lumen.join("a", "b", "c"))
GLOBAL_FROM_A = true
lumen.log("env " .. tostring(rawget(_G, "GLOBAL_FROM_A")))
lumen.game_action("Say its name", function(game) lumen.notify("action on " .. game.name .. " " .. tostring(game.favorite)) end)
lumen.game_action("Only Zeta", function() end, function(game) return game.name == "Zeta" and "just Zeta" end)
EOF
cat >"$WORK/base/plugins/b_broken/main.lua" <<'EOF'
lumen.menu("Broken", function() error("boom from the menu") end)
EOF
# Only its menu entry: a task stuck in a loop has a base of its own (below), as running out its instruction budget
# takes seconds in a sanitizer build, and every run here would.
cat >"$WORK/base/plugins/c_loop/main.lua" <<'EOF'
lumen.menu("Loop", function() while true do end end)
EOF
cat >"$WORK/base/plugins/d_syntax/main.lua" <<'EOF'
this is not lua
EOF

if part main; then

# The main screen is the games: every one, as there are no favorites yet, as a list. Start opens the Menu: Games,
# Music, Game Share, Files, Plugins (the plugins' entries: Test page, Sticky, Broken, Loop; then Manage plugins),
# Settings, System, Exit. The runs go to things by their labels (pick:), not by counting rows.

run screen
check "games found, a folder without default.xex left out" has "library: $WORK/base/games: 2 games"
check "with no favorites, the main screen shows every game" bash -c "grep -qx '|All games' '$WORK/out' && grep -qE '^\|> alpha' '$WORK/out' && grep -qE '^\|  Zeta' '$WORK/out'"
check "a plugin's syntax error is reported, not fatal" has "plugin d_syntax: error:"
check "lumen.sleep outside a task fails clearly" has "sleep outside a task: false works only inside"
check "lumen.join uses the platform separator" has "join a/b/c"
check "a plugin's globals stay in its own environment" has "env nil"
# The rows, not the log above them, which names the folders in the disk's order.
check "games are sorted ignoring case" bash -c "[ \$(grep -nE '^\|. alpha' '$WORK/out' | head -1 | cut -d: -f1) -lt \$(grep -nE '^\|. Zeta' '$WORK/out' | head -1 | cut -d: -f1) ]"
run start screen pick:Games screen b pick:Plugins screen
check "Start opens the Menu, an area a row, then Exit" bash -c "grep -qx '|All games > Menu' '$WORK/out' && grep -qE '^\|> Games +2 games' '$WORK/out' && grep -qE '^\|  Music' '$WORK/out' && grep -qE '^\|  Game Share +Off' '$WORK/out' && grep -qE '^\|  Files' '$WORK/out' && grep -qE '^\|  Plugins +4' '$WORK/out' && grep -qE '^\|  Settings' '$WORK/out' && grep -qE '^\|  System' '$WORK/out' && grep -qF 'Exit to the Xbox dashboard' '$WORK/out'"
check "Games has scanning, the folders and the games' settings" bash -c "grep -qx '|All games > Menu > Games' '$WORK/out' && grep -qE '^\|> Scan for games +2 games' '$WORK/out' && grep -qE 'Game folders +1 folder' '$WORK/out' && grep -qE 'Main screen shows +Favorites' '$WORK/out'"
check "Plugins has the plugins' entries, then Manage plugins" bash -c "grep -qx '|All games > Menu > Plugins' '$WORK/out' && grep -qE '^\|> Test page' '$WORK/out' && grep -q 'Sticky' '$WORK/out' && grep -q 'Broken' '$WORK/out' && grep -qE 'Manage plugins +4 plugins' '$WORK/out'"
run down a
check "A on a game launches its default.xex" has "launched: $WORK/base/games/Zeta/default.xex"
run screen
check "the next start selects the game launched last" bash -c "grep -qE '^\|> Zeta' '$WORK/out'"
run up a screen
check "launching another selects that one next time" bash -c "grep -qF 'launched: $WORK/base/games/alpha/default.xex' '$WORK/out'"
run screen
check "a game launched again is selected at the next start" bash -c "grep -qE '^\|> alpha' '$WORK/out'"

# Favorites: X makes one, LB shows them (the category before every game), the next start opens on them, and X again
# unmakes it.
run x screen lb screen
check "X makes a game a favorite" bash -c "grep -qF 'notify: alpha is a favorite' '$WORK/out' && grep -qE '^\|> alpha +favorite' '$WORK/out'"
check "LB shows only the favorites" bash -c "grep -qx '|Favorites' '$WORK/out' && ! awk '/^\+-/{buf=\"\"} {buf=buf \$0 \"\n\"} END{printf \"%s\", buf}' '$WORK/out' | grep -q Zeta"
check "favorites are kept in lumen.db" bash -c "python3 -c \"import sqlite3,sys; c=sqlite3.connect(sys.argv[1]); sys.exit(not c.execute('select 1 from favorites where path like ?', ('%alpha/default.xex',)).fetchone())\" '$WORK/base/lumen.db'"
run screen
check "with favorites, the next start opens on them" bash -c "grep -qx '|Favorites' '$WORK/out' && grep -qE '^\|> alpha' '$WORK/out'"
run x screen
check "X on a favorite unmakes it" bash -c "grep -qF 'notify: alpha is no longer a favorite' '$WORK/out' && grep -qF 'No favorites yet' '$WORK/out'"
run screen
check "and with none left, the next start shows every game again" bash -c "grep -qx '|All games' '$WORK/out'"

# A game's page, which Y opens: Start, Favorite, its folder, the plugins' actions for it, and what it is.
run y screen
check "Y on a game opens its page" bash -c "grep -qx '|All games > alpha' '$WORK/out' && grep -qE '^\|> Start' '$WORK/out' && grep -qE '^\|  Favorite +No' '$WORK/out' && grep -qE '^\|  Open its folder +$WORK/base/games/alpha' '$WORK/out' && grep -qE '^\|  Kind +Folder game' '$WORK/out' && grep -qE '^\|  File +$WORK/base/games/alpha/default.xex' '$WORK/out'"
check "with the plugins' actions that apply to it" bash -c "grep -qE '^\|  Say its name' '$WORK/out' && ! grep -qF 'Only Zeta' '$WORK/out'"
run down y screen
check "an action can apply to some games, with text beside it" bash -c "grep -qE '^\|  Only Zeta +just Zeta' '$WORK/out'"
run y down a screen down down a
check "Favorite makes it one, from its page" bash -c "grep -qF 'notify: alpha is a favorite' '$WORK/out' && grep -qE '^\|> Favorite +Yes' '$WORK/out'"
check "a plugin's action runs with the game" has "notify: action on alpha true"
run y down a down a screen
check "Open its folder opens Files there" bash -c "grep -qF 'notify: alpha is no longer a favorite' '$WORK/out' && grep -qF '> alpha > $WORK/base/games/alpha' '$WORK/out'"
check "showing the game's files" last_screen_has default.xex
run y a
check "Start starts it" has "launched: $WORK/base/games/alpha/default.xex"

run start pick:Plugins pick:"Test page" screen a wait:10 screen
check "a plugin page opens with its items" bash -c "grep -q 'Test 1' '$WORK/out' && grep -q 'First' '$WORK/out' && grep -q 'one' '$WORK/out'"
check "an item's action runs" has "chose First"
run start pick:Plugins pick:"Test page" pick:Rename screen
check "set_title renames the open page" last_screen_has "Renamed"
run start pick:Plugins pick:"Test page" pick:"Close me" screen
check "page:close() takes the page off" bash -c "awk '/^\+-/{buf=\"\"} {buf=buf \$0 \"\n\"} END{printf \"%s\", buf}' '$WORK/out' | grep -qx '|All games > Menu > Plugins'"
run start pick:Plugins pick:"Test page" b screen
check "on_back runs" has "back pressed"
check "B closes the page" bash -c "awk '/^\+-/{buf=\"\"} {buf=buf \$0 \"\n\"} END{printf \"%s\", buf}' '$WORK/out' | grep -qx '|All games > Menu > Plugins'"
run start pick:Plugins pick:Sticky b screen
check "on_back returning true keeps the page" bash -c "grep -q 'staying' '$WORK/out'"
check "the kept page is still on top" last_screen_has "Sticky"
run start pick:Plugins pick:"Test page" pick:Later wait:400
check "lumen.after waits" lacks "later fired"
run start pick:Plugins pick:"Test page" pick:Later wait:600
check "lumen.after fires" has "later fired"
run wait:200
check "a task sleeps, wakes, and finishes" bash -c "grep -q 'task woke' '$WORK/out' && grep -q 'task done' '$WORK/out'"

run start pick:Plugins pick:Broken screen
check "an error in a menu action is reported with the plugin's name" has "plugin b_broken: error:"
check "the error shows on screen" last_screen_has "boom from the menu"
run start pick:Plugins pick:Loop screen
check "a menu action stuck in a loop is stopped" has "plugin c_loop: error:"
check "the dashboard keeps running after the loop is stopped" last_screen_has "Manage plugins"
mkdir -p "$WORK/loop/plugins/e_task"
cp -r "$DIST/lib" "$WORK/loop/"
cat >"$WORK/loop/plugins/e_task/main.lua" <<'EOF'
lumen.spawn(function() lumen.sleep(50) local n = 0 while true do n = n + 1 end end)
EOF
"$HOST" --base "$WORK/loop" wait:500 >"$WORK/out" 2>&1
check "a task stuck in a loop is stopped" bash -c "grep -q 'ran too long' '$WORK/out'"

# Games show as Covers (Menu > Games): left and right move along the row, up and down don't; it's set back to List after.
run start pick:Games pick:"Games show as" b b screen right screen down screen start pick:Games pick:"Games show as"
check "Games show as Covers shows the main screen as covers" has "|All games [covers]"
check "right moves along the covers" bash -c "grep -E '^\|> Zeta' '$WORK/out' | head -1 | grep -q Zeta"
check "down doesn't move in the covers" bash -c "[ \$(grep -cE '^\|> Zeta' '$WORK/out') -eq 2 ]"
run start pick:Games pick:"Scan for games" b screen
check "Scan for games, in Menu > Games, scans them again" bash -c "grep -qF 'notify: 2 games found' '$WORK/out'"

# The UI, drawn in software: it starts, draws the selected row in the accent, shows covers, and leaves nothing.
run wait:300 pixel:600,140 pixel:5,5 pixel:70,64 shot:"$WORK/home.png"
check "the UI starts" has "ui: RmlUi 6.3, 1280x720"
check "the logo is drawn, a sphere in the accent" has "pixel 70,64 = FFA3E0D6"
check "the selected row is drawn in the accent" has "pixel 600,140 = FF4FC3B0"
check "the background is drawn" has "pixel 5,5 = FF0E1420"
check "a screenshot is written" test -s "$WORK/home.png"
check "no RmlUi errors" lacks "rml: error"
check "no RmlUi warnings" lacks "rml: warning"
check "the UI leaves nothing behind" has "left over: 0 geometries, 0 textures"
# At 640x480, the original Xbox's screen: ui/480p.rcss's layout, with its footer on one line at the bottom, a page longer
# than the screen included (System is): the A button's green, the last hint's button, and nothing on a line below.
run --size 640x480 wait:300 pixel:44,446 pixel:463,446 pixel:44,462 shot:"$WORK/480p.png"
check "the UI starts at 640x480" has "ui: RmlUi 6.3, 640x480"
check "480p: the footer is at the bottom" has "pixel 44,446 = FF5CC25C"
check "480p: its last button is on the same line" has "pixel 463,446 = FFC3CEDB"
check "480p: and nothing wraps below" has "pixel 44,462 = FF0E1420"
check "480p: its stylesheet loads, without RmlUi errors or warnings" bash -c "! grep -qE '480p.rcss|rml: (error|warning)' '$WORK/out'"
run --size 640x480 start wait:300 pixel:44,446 pick:System wait:300 pixel:44,446
check "480p: a long list leaves the footer where it is, with A in it only on a row that does something" bash -c "[ \"\$(grep '^pixel' '$WORK/out' | tr '\n' ,)\" = 'pixel 44,446 = FF5CC25C,pixel 44,446 = FFDF5555,' ]"
# With 20 games the triggers scroll too, which there isn't room to say: the footer ends after its last whole hint.
MANY="$WORK/many"
for n in $(seq 1 20); do mkdir -p "$MANY/games/Game$n"; touch "$MANY/games/Game$n/default.xex"; done
cp -r "$DIST/lib" "$DIST/ui" "$MANY/"
HOST_BASE="$MANY" runlib_base --size 640x480 wait:300 pixel:463,446 pixel:555,446
check "480p: with many games, no hint is cut off" bash -c "grep -qx 'pixel 463,446 = FFC3CEDB' '$WORK/out' && grep -qx 'pixel 555,446 = FF0E1420' '$WORK/out'"
# Covers, set in lumen.ini for these runs.
printf 'games_view = covers\n' >"$WORK/base/lumen.ini"
run real:800 pixel:640,326 start wait:300 shot:"$WORK/back.png"
check "the first time, a cover is made in the background" has "ui: alpha: making "
check "it's logged with how long each part took" bash -c "grep -E 'ui: cover .*alpha/cover.png: made from 80x80 in' '$WORK/out' | grep -q 'decode'"
check "then the cover is drawn in the middle of the row" bash -c "grep -qE '^pixel 640,326 = FF[CDEF]' '$WORK/out'"
check "covers are released once another page is on top" has "left over: 0 geometries, 0 textures"
run --size 640x480 real:800 pixel:243,235 pixel:250,235 pixel:390,235 pixel:399,235
check "480p: the first cover is in the middle of the screen too, its edges as far from each side" bash -c "grep -qx 'pixel 243,235 = FF0E1420' '$WORK/out' && grep -qx 'pixel 399,235 = FF0E1420' '$WORK/out' && ! grep -qE '^pixel (250|390),235 = FF0E1420' '$WORK/out' && [ \$(grep -c '^pixel' '$WORK/out') -eq 4 ]"
check "the covers are kept in cache/covers" bash -c "ls '$WORK/base/cache/covers/'*.lmc >/dev/null"
run wait:100 pixel:640,326
check "the next start draws them from cache/covers at once" bash -c "grep -qF 'ui: alpha: lumen:cover/' '$WORK/out' && grep -qE '^pixel 640,326 = FF[CDEF]' '$WORK/out'"
touch -d "2020-01-01" "$WORK/base/games/alpha/cover.png"
run real:600 pixel:1,1
check "a changed cover file is made again" bash -c "grep -q 'ui: alpha: making ' '$WORK/out' && grep -q 'alpha/cover.png: made from' '$WORK/out'"
echo "not an image" >"$WORK/base/games/Zeta/cover.png"
run right real:600 pixel:1,1
check "a cover that isn't an image is logged, and the card stands in" bash -c "grep -q 'ui: cover .*Zeta/cover.png: ' '$WORK/out' && ! grep -q 'rml: warning' '$WORK/out'"
rm "$WORK/base/games/Zeta/cover.png"
for cached in "$WORK/base/cache/covers/"*.lmc; do
	echo "this is not a cover, just some text that is long enough to look like a header....." >"$cached"
done
echo "an older Lumen's cover cache" >"$WORK/base/covers.db"
run real:600 pixel:640,326
check "a damaged cached cover is made again" bash -c "grep -q 'alpha/cover.png: made from' '$WORK/out' && grep -qE '^pixel 640,326 = FF[CDEF]' '$WORK/out'"
check "an older Lumen's covers.db is removed" bash -c "grep -q \"covers.db, an older Lumen's cover cache, removed\" '$WORK/out' && test ! -e '$WORK/base/covers.db'"
check "with every cover's image there, none is removed from the cache" lacks "whose image is gone removed"
mv "$WORK/base/games/alpha/cover.png" "$WORK/alpha-cover.png"
run real:600 pixel:1,1
check "a cover whose image is gone is removed from the cache" bash -c "grep -qE 'covers.: 1 cover whose image is gone removed' '$WORK/out'"
mv "$WORK/alpha-cover.png" "$WORK/base/games/alpha/cover.png"
rm "$WORK/base/lumen.ini"
run start pick:Plugins pick:"Test page" a wait:300 shot:"$WORK/plugin.png"
check "a plugin page with a notification draws without errors" bash -c "test -s '$WORK/plugin.png' && ! grep -qE 'rml: (error|warning)' '$WORK/out'"

run start pick:Plugins pick:"Manage plugins" screen
check "the plugins page shows each plugin's state" bash -c "grep -q 'd_syntax' '$WORK/out' && grep -q 'loaded' '$WORK/out'"


# The library from .xex headers, and lumen.db: a base of its own with games made by tests/make_xex.py.
LIB="$WORK/lib"
mkdir -p "$LIB/games/plain" "$LIB/games/basic" "$LIB/games/locked" "$LIB/games/broken"
cp -r "$DIST/lib" "$DIST/ui" "$LIB/"
$MAKE_XEX "$LIB/games/plain/default.xex" 4D5307E6 "Plain Game" --version 1.2.3.4 --disc 2/3
$MAKE_XEX "$LIB/games/basic/default.xex" 584108A9 "Basic Game" --basic
$MAKE_XEX "$LIB/games/locked/default.xex" 415607E1 "Secret" --encrypted
echo "not a xex" >"$LIB/games/broken/default.xex"
runlib() {
	"$HOST" --base "$LIB" "$@" >"$WORK/out" 2>&1
	if grep -qE "runtime error:|AddressSanitizer|LeakSanitizer" "$WORK/out"; then
		echo "FAIL: sanitizer report for: $*"
		grep -E -A5 "runtime error:|Sanitizer" "$WORK/out" | head -20
		failures=$((failures + 1))
	fi
}
GAMES_LUA='for _, g in ipairs(lumen.games()) do lumen.log("game", g.name, g.folder, g.title_id, g.version, g.disc, g.discs) end'

runlib --lua "$GAMES_LUA" screen
check "a .xex's name, disc and title ID are read" bash -c "grep -qE '^\|.*Plain Game +disc 2 of 3 · 4D5307E6' '$WORK/out'"
check "a name is read through basic compression" bash -c "grep -qE '^\|.*Basic Game +584108A9' '$WORK/out'"
check "an encrypted .xex gives its title ID, and the folder names it" bash -c "grep -qE '^\|.*locked +415607E1' '$WORK/out'"
check "and the log says why there's no name" has "locked: title 415607E1, encrypted, so no name from it"
check "a file that isn't a .xex is still a game, named by its folder" bash -c "grep -qE '^\|.*broken *$' '$WORK/out'"
check "games are sorted by the names read" bash -c "[ \$(grep -n 'Basic Game' '$WORK/out' | tail -1 | cut -d: -f1) -lt \$(grep -n 'Plain Game' '$WORK/out' | tail -1 | cut -d: -f1) ]"
check "lumen.games() has the title ID, version and discs" has "game Plain Game plain 4D5307E6 1.2.3.4 2 3"
check "the scan is saved to lumen.db" test -s "$LIB/lumen.db"
check "titles and their icons are saved" bash -c "python3 -c \"import sqlite3,sys; c=sqlite3.connect(sys.argv[1]); r=dict((t,(n,i)) for t,n,i in c.execute('select title_id,name,icon from titles')); sys.exit(not (r[0x4D5307E6][0]=='Plain Game' and r[0x4D5307E6][1][:4]==b'\x89PNG' and 0x415607E1 not in r))\" '$LIB/lumen.db'"

mkdir -p "$LIB/games/added"
$MAKE_XEX "$LIB/games/added/default.xex" 4D530001 "Added Later"
runlib screen
check "the next start reads lumen.db rather than scanning" has "library: 4 games from lumen.db"
check "so a game added since isn't listed yet" lacks "Added Later"
runlib start pick:Games pick:"Scan for games" b b screen
check "Scan for games finds it" last_screen_has "Added Later"
check "the System page counts the titles known" bash -c "'$HOST' --base '$LIB' start pick:System screen 2>/dev/null | grep -qE 'Database +lumen.db · 3 games known'"
"$HOST" --base "$LIB" start pick:System screen >"$WORK/out" 2>&1
check "System shows the kernel" bash -c "grep -qE '^\|  Kernel +Linux ' '$WORK/out'"
check "and memory free of the machine's" bash -c "grep -qE '^\|  Memory +[0-9.]+ [MG]B free of [0-9.]+ [MG]B' '$WORK/out'"
check "and says when temperatures can't be read" bash -c "grep -qE '^\|  Temperatures +not available' '$WORK/out'"
check "and each drive's free space" bash -c "grep -qE '^\|  Drive / +[0-9.]+ [MG]B free of [0-9.]+ [MG]B' '$WORK/out'"

# A changed .xex is read again on the next scan; one unchanged isn't.
sleep 1
$MAKE_XEX "$LIB/games/plain/default.xex" 4D5307E6 "Plain Game Deluxe"
runlib start pick:Games pick:"Scan for games" b b screen
check "a changed .xex is read again" last_screen_has "Plain Game Deluxe"

# Plugins name titles; a name from a .xex doesn't replace a plugin's, and names stay after a restart.
runlib --lua 'lumen.log("set", lumen.set_title("415607E1", "Locked Game")) lumen.log("got", lumen.title(0x415607E1))
lumen.log("bad", pcall(lumen.set_title, "nope", "x"))' screen
check "lumen.set_title names a title" last_screen_has "Locked Game"
check "lumen.title reads it back" has "got Locked Game"
check "a malformed title ID is refused" has "bad false"
runlib --lua 'lumen.set_title("4D5307E6", "Plain (plugin)")' screen
sleep 1
$MAKE_XEX "$LIB/games/plain/default.xex" 4D5307E6 "Plain Game Again"
runlib start pick:Games pick:"Scan for games" b b screen
check "a .xex's name doesn't replace a plugin's" bash -c "grep -q 'Plain (plugin)' '$WORK/out' && ! grep -q 'Plain Game Again' '$WORK/out'"
check "names stay after a restart" last_screen_has "Locked Game"

# A damaged lumen.db is set aside and made again.
echo "this is not a database, just some text that is long enough to look like a header....." >"$LIB/lumen.db"
runlib screen
check "a damaged lumen.db is set aside" test -s "$LIB/lumen.db.bad"
check "and Lumen scans and goes on" bash -c "grep -q 'set aside as' '$WORK/out' && grep -qE '^\|.*Basic Game' '$WORK/out'"

# Covers by title ID, then by folder (not by the name read, which can change); else the title's icon from lumen.db.
mkdir -p "$LIB/covers"
cp "$(dirname "$0")/cover.png" "$LIB/covers/584108A9.png"
cp "$(dirname "$0")/cover.png" "$LIB/covers/plain.png"
printf 'games_view = covers\n' >"$LIB/lumen.ini"
runlib wait:400 pixel:640,274 screen
check "a cover is found by title ID" has "ui: basic: making ../covers/584108A9.png"
check "and by folder, when the game is named otherwise" has "ui: plain: making ../covers/plain.png"
check "without one, the title's icon from lumen.db" has "ui: added: lumen:icon/4D530001.png"
check "and the icon is drawn on the card" has "pixel 640,274 = FFFF00FF"
check "a title without an icon gets a plain card" has "ui: locked: no cover"
check "covers and icons load without RmlUi errors" bash -c "! grep -qE 'rml: (error|warning)' '$WORK/out' && grep -q 'left over: 0 geometries, 0 textures' '$WORK/out'"
# The covers that come with Lumen for homebrew, after any of the user's own.
HB="$WORK/homebrew"
mkdir -p "$HB/games/GOD Unlocker" "$HB/games/GamePad 36ster" "$HB/covers"
touch "$HB/games/GOD Unlocker/default.xex" "$HB/games/GamePad 36ster/default.xex"
cp -r "$DIST/lib" "$DIST/ui" "$HB/"
cp "$(dirname "$0")/cover.png" "$HB/covers/GamePad 36ster.png"
printf 'games_view = covers\n' >"$HB/lumen.ini"
HOST_BASE="$HB" runlib_base real:800 pixel:640,326
check "homebrew has the cover that comes with Lumen" has "ui: GOD Unlocker: making covers/god-unlocker.png"
check "unless there's one of the user's own" has "ui: GamePad 36ster: making ../covers/GamePad 36ster.png"

# Games on Demand, arcade and original Xbox packages, by tests/make_stfs.py: <title ID>\<type>\<file> in a root, or
# in a folder in it, beside a .xex game; packages that aren't games are left out.
make_pkg
KINDS_LUA='for _, g in ipairs(lumen.games()) do lumen.log("game", g.kind, g.name, g.folder, g.title_id, g.disc, g.discs, g.xex ~= nil, g.path) end'

runpkg --lua "$KINDS_LUA" screen
check "a Games on Demand package is listed by its name" bash -c "grep -qE '^\|.*Alpha Demand +Games on Demand · 58410001' '$WORK/out'"
check "an arcade package in a game's folder, with a name that isn't ASCII" bash -c "grep -qE '^\|.*Café Arcade +Arcade · 584111F0' '$WORK/out'"
check "an original Xbox package" bash -c "grep -qE '^\|.*Original Box +Xbox · 4C410099' '$WORK/out'"
check "each disc of a two-disc game" bash -c "grep -qE 'Two Discs +Games on Demand · disc 1 of 2 · 4D5309F0' '$WORK/out' && grep -qE 'Two Discs +Games on Demand · disc 2 of 2 · 4D5309F0' '$WORK/out'"
check "beside a .xex game" bash -c "grep -qE '^\|.*Plain Xex +4D5309F3' '$WORK/out'"
check "six games, leaving out the save, the junk and the .data folder" has "library: $G: 6 games"
check "a package that isn't a game is logged" has "content type 00000001, not a game"
check "a file that isn't a package is logged" has "JUNK0001: not a content package"
check "a package's .data folder isn't taken for one" lacks "ABCDEF01.data"
check "lumen.games() has the kind, folder and path" has "game god Alpha Demand 58410001 58410001 1 1 false $G/58410001/00007000/ABCDEF01"
check "the folder of a package in a game's folder is that folder" has "game arcade Café Arcade Arcade Thing 584111F0"
check "xex is only given for .xex games" has "game xex Plain Xex plainxex 4D5309F3 1 1 true $G/plainxex/default.xex"
check "packages' names are saved as titles" bash -c "python3 -c \"import sqlite3,sys; c=sqlite3.connect(sys.argv[1]); r=dict(c.execute('select title_id,source from titles')); sys.exit(not (r[0x58410001]=='file' and r[0x4C410099]=='file'))\" '$PKG/lumen.db'"

runpkg a
check "A starts the package's default.xex, from inside it" has "launched: $G/58410001/00007000/ABCDEF01, its default.xex"
runpkg down down a
check "and an original Xbox package's default.xbe" has "launched: $G/4C410099/00005000/4C410099, its default.xbe"
runpkg up up a
check "a package launched last is selected at the next start" bash -c "grep -qF 'launched: $G/58410001/00007000/ABCDEF01, its default.xex' '$WORK/out'"
printf 'games_view = covers\n' >"$PKG/lumen.ini"
runpkg wait:400 pixel:640,274
check "a package's thumbnail is the title's icon on its card" has "pixel 640,274 = FF00FFFF"
check "found through lumen.db" has "ui: 58410001: lumen:icon/58410001.png"

runpkg --lua "$KINDS_LUA" screen
check "packages come back from lumen.db on the next start" has "library: 6 games from lumen.db"
check "with their kinds" bash -c "grep -q 'game xbox Original Box' '$WORK/out' && grep -qE 'Café Arcade +Arcade · 584111F0' '$WORK/out'"
# An original Xbox game as a folder with a default.xbe: named by its certificate, in the Xbox category with the packages,
# and started as the file it is.
mkdir -p "$G/ogfolder"
python3 "$(dirname "$0")/xbe/make_xbe.py" "$G/ogfolder/default.xbe" "Folder Original" 4D530017 dxt1
rm -f "$PKG/lumen.db"
runpkg --lua "$KINDS_LUA" rb rb rb screen pick:"Folder Original"
check "a folder with a default.xbe is an original Xbox game" has "game xbe Folder Original ogfolder 4D530017"
check "in the Xbox category, with the packages" bash -c "awk '/^\|Xbox/,/^\+\$/' '$WORK/out' | grep -q 'Folder Original' && awk '/^\|Xbox/,/^\+\$/' '$WORK/out' | grep -q 'Original Box'"
check "and starts by its default.xbe" has "launched: $G/ogfolder/default.xbe"
rm -r "$G/ogfolder" "$PKG/lumen.db"
runpkg screen
# Categories: LB and RB go through every kind, then each kind there is (Games on Demand, Arcade, Xbox, folder games).
runpkg rb screen rb screen lb lb screen lb screen
check "RB shows one kind of game" bash -c "grep -qx '|Games on Demand \[covers\]' '$WORK/out' && grep -qE '^\|.*Two Discs' '$WORK/out'"
check "only that kind" bash -c "awk '/^\|Games on Demand/,/^\+\$/' '$WORK/out' | grep -q 'Café' && exit 1 || true"
check "and the next kind after it" has "|Arcade [covers]"
check "LB goes back, to every kind" bash -c "grep -qx '|All games \[covers\]' '$WORK/out'"
check "and before every game come the favorites" has "|Favorites [covers]"
runpkg x lb screen x
check "the favorites are a category" bash -c "grep -qx '|Favorites \[covers\]' '$WORK/out' && grep -qE '^\|> Alpha Demand' '$WORK/out'"

# A lumen.db from before packages (schema 1): its games cache is remade, its titles kept, a plugin's name still first.
UP="$WORK/upgrade"
mkdir -p "$UP/games/58410001/00007000"
cp -r "$DIST/lib" "$DIST/ui" "$UP/"
cp "$G/58410001/00007000/ABCDEF01" "$UP/games/58410001/00007000/"
python3 - "$UP/lumen.db" "$UP/games" <<'EOF'
import sqlite3, sys
c = sqlite3.connect(sys.argv[1])
c.executescript("""
CREATE TABLE meta(key TEXT PRIMARY KEY, value TEXT);
CREATE TABLE titles(title_id INTEGER PRIMARY KEY, name TEXT, source TEXT NOT NULL, icon BLOB, updated INTEGER NOT NULL);
CREATE TABLE games(xex TEXT PRIMARY KEY, dir TEXT NOT NULL, folder TEXT NOT NULL, title_id INTEGER NOT NULL,
  media_id INTEGER NOT NULL, version INTEGER NOT NULL, disc_number INTEGER NOT NULL, disc_count INTEGER NOT NULL,
  xex_size INTEGER NOT NULL, xex_mtime INTEGER NOT NULL);
""")
c.execute("INSERT INTO meta VALUES('schema', '1')")
c.execute("INSERT INTO meta VALUES('roots', ?)", (sys.argv[2] + "\n",))
c.execute("INSERT INTO titles VALUES(?, 'Named by a Plugin', 'plugin', NULL, 0)", (0x58410001,))
c.execute("INSERT INTO titles VALUES(?, 'From a Xex', 'xex', NULL, 0)", (0x4D530777,))
c.commit()
EOF
printf 'scan = %s\n' "$UP/games" >"$UP/lumen.ini"
HOST_BASE="$UP" runlib_base screen
check "a schema 1 lumen.db is scanned again" has "library: 1 games scanned"
check "and keeps a plugin's name over the package's" last_screen_has "Named by a Plugin"
check "and its titles from .xex files, as from a file" bash -c "python3 -c \"import sqlite3,sys; c=sqlite3.connect(sys.argv[1]); r=dict(c.execute('select title_id,source from titles')); sys.exit(not (r[0x4D530777]=='file' and r[0x58410001]=='plugin'))\" '$UP/lumen.db'"

# Menu > Games > Game folders: the scan folders on screen, a browser that adds several at once, and lumen.ini rewritten.
FOLD="$WORK/folders"
mkdir -p "$FOLD/games/alpha" "$FOLD/more/one/g1" "$FOLD/more/two/g2"
cp -r "$DIST/lib" "$FOLD/"
touch "$FOLD/games/alpha/default.xex" "$FOLD/more/one/g1/default.xex" "$FOLD/more/two/g2/default.xex"
printf '# my settings\nscan = %s/games\n# scan = usb0:\\Games\n' "$FOLD" >"$FOLD/lumen.ini"
runfold() { HOST_BASE="$FOLD" runlib_base "$@"; }
runfold start pick:Games screen pick:"Game folders" screen
check "Games shows how many game folders there are" has "Game folders                             1 folder"
check "Game folders lists each, with its games" bash -c "grep -qF 'Add folders...' '$WORK/out' && grep -qE '$FOLD/games +1 game' '$WORK/out'"
# The browser: the drives (/ and Lumen's folder on a PC), then Lumen's folder, then more/, where X marks one and two.
runfold start pick:Games pick:"Game folders" a screen pick:"$FOLD" screen pick:more x down x screen start screen a screen b screen
check "the browser starts at the drives" bash -c "grep -qE '^\|> /\$' '$WORK/out' || grep -qE '^\|> / +\$' '$WORK/out'"
check "a folder lists its folders, its path as the title" bash -c "grep -qE '^\|All games.* > $FOLD\$' '$WORK/out' && grep -qE '^\|> games' '$WORK/out'"
check "X marks folders, and Start has a menu to add them" bash -c "grep -qE '^\|  one +marked' '$WORK/out' && grep -qE '^\|> two +marked' '$WORK/out' && grep -qF '|_ 2 marked' '$WORK/out' && grep -qF '|[ >Add 2 marked folders Add this folder Unmark all' '$WORK/out'"
check "they're added and the games scanned" bash -c "grep -qF 'notify: Added 2 folders' '$WORK/out' && grep -qF 'library: 3 games scanned' '$WORK/out'"
check "Game folders shows them" bash -c "grep -qE '$FOLD/more/one +1 game' '$WORK/out' && grep -qE '$FOLD/more/two +1 game' '$WORK/out'"
check "and Games' count follows" has "Game folders                             3 folders"
check "lumen.ini gets the scan lines, the rest as it was" bash -c "[ \"\$(grep -c '^scan = ' '$FOLD/lumen.ini')\" = 3 ] && grep -qF '# my settings' '$FOLD/lumen.ini' && grep -qF '# scan = usb0:' '$FOLD/lumen.ini' && grep -qF 'scan = $FOLD/more/two' '$FOLD/lumen.ini'"
runfold screen
check "the next start has the folders' games" has "library: 3 games from lumen.db"
# B goes up a folder, selecting the one it came from, then to the drives, then closes the browser.
runfold start pick:Games pick:"Game folders" a pick:"$FOLD" pick:more b screen b screen b screen
check "B goes up, the folder it came from selected" bash -c "grep -qE '^\|> more' '$WORK/out'"
check "then to the drives, Lumen's folder selected" bash -c "grep -qE '^\|> $FOLD +\$' '$WORK/out' || grep -qE '^\|> $FOLD\$' '$WORK/out'"
check "and at the drives B closes the browser" bash -c "awk '/^\+-/{buf=\"\"} {buf=buf \$0 \"\n\"} END{printf \"%s\", buf}' '$WORK/out' | grep -q 'Games > Game folders\$'"
runfold start pick:Games pick:"Game folders" a pick:"$FOLD" pick:games start screen a
check "a folder scanned already isn't added again" has "notify: Lumen looks there already"
# A listed folder's menu: opened in Files, or no longer looked in; one that's gone has only that.
runfold start pick:Games pick:"Game folders" down down down a screen a screen
check "A on a folder has a menu, opening it in Files first" bash -c "grep -qF '|[ >Open it in Files Stop looking in it' '$WORK/out' && grep -qE '^\|> g2 +folder' '$WORK/out' && grep -qF 'scan = $FOLD/more/two' '$FOLD/lumen.ini'"
mv "$FOLD/more/two" "$FOLD/more/away"
runfold start pick:Games pick:"Game folders" down down down screen a screen b screen
check "one that isn't there says so, and can only be left out" bash -c "grep -qE '$FOLD/more/two +not there' '$WORK/out' && grep -qF '|[ >Stop looking in it' '$WORK/out' && grep -qF 'scan = $FOLD/more/two' '$FOLD/lumen.ini'"
mv "$FOLD/more/away" "$FOLD/more/two"
runfold start pick:Games pick:"Game folders" down down down a pick:"Stop looking" screen
check "and removes it, saved" bash -c "grep -qF 'notify: No longer looking in $FOLD/more/two' '$WORK/out' && ! grep -qF 'scan = $FOLD/more/two' '$FOLD/lumen.ini'"
runfold start pick:Games pick:"Game folders" down a pick:"Stop looking" a pick:"Stop looking" screen
check "with every folder removed, lumen.ini says so" bash -c "grep -qxF 'scan =' '$FOLD/lumen.ini' && ! grep -q '^scan = ' '$FOLD/lumen.ini'"
runfold start pick:Games screen
check "and the defaults don't come back at the next start" bash -c "grep -qF 'Game folders                             0 folders' '$WORK/out' && ! grep -qF 'library: $FOLD/games:' '$WORK/out'"

# Settings: each a choice A moves on, saved to lumen.ini at once, and in effect then or at the next start. The games'
# are on Menu > Games, the clock's on Menu > Settings.
SET="$WORK/settings"
mkdir -p "$SET/games/alpha"
cp -r "$DIST/lib" "$SET/"
touch "$SET/games/alpha/default.xex"
printf '# mine\nscan = %s/games\n' "$SET" >"$SET/lumen.ini"
runset() { HOST_BASE="$SET" runlib_base "$@"; }
runset start pick:Games screen b pick:Settings screen
check "the Menu's pages list each setting with its value" bash -c "grep -qE 'Games show as +List' '$WORK/out' && grep -qE 'Clock +24-hour' '$WORK/out' && grep -qE 'Scan for games at start +No' '$WORK/out' && grep -qE 'Game folders +1 folder' '$WORK/out'"
runset start pick:Games pick:"Games show as" pick:"Scan for games at start" screen b pick:Settings pick:Clock screen
check "A moves a setting on" bash -c "grep -qE 'Games show as +Covers' '$WORK/out' && grep -qE 'Clock +12-hour' '$WORK/out' && grep -qE 'Scan for games at start +Yes' '$WORK/out'"
check "and saves it to lumen.ini, the rest as it was" bash -c "grep -qx 'games_view = covers' '$SET/lumen.ini' && grep -qx 'clock = 12h' '$SET/lumen.ini' && grep -qx 'scan_at_start = yes' '$SET/lumen.ini' && grep -qx '# mine' '$SET/lumen.ini' && grep -q '^scan = ' '$SET/lumen.ini'"
touch "$SET/games/beta/default.xex" 2>/dev/null || { mkdir -p "$SET/games/beta"; touch "$SET/games/beta/default.xex"; }
runset screen real:1000 screen
check "the next start opens the games as covers" has "|All games [covers]"
check "and shows them from lumen.db at once, scanning them again in the background, as set" bash -c "grep -qF 'library: 1 games from lumen.db, scanned again in the background' '$WORK/out' && grep -qF 'library: 2 games scanned in' '$WORK/out' && grep -qF 'in the background' '$WORK/out'"
check "which finds a game added since" last_screen_has "beta"
# Main screen shows: the main screen starts on what it says, and goes there when it's changed.
printf 'main_screen = folder\n' >>"$SET/lumen.ini"
runset screen
check "Main screen shows starts the games on the kind set" has "|Folder games [covers]"
sed -i 's/^main_screen = .*/main_screen = arcade/' "$SET/lumen.ini"
runset screen
check "a kind the library hasn't shows every game" has "|All games [covers]"
sed -i 's/^main_screen = .*/main_screen = network/' "$SET/lumen.ini"
runset screen
check "On the network isn't one of its values: the favorites are used" bash -c "grep -qF 'config: main_screen = network isn'\''t one of its values; using favorites' '$WORK/out' && grep -qF '|All games [covers]' '$WORK/out'"
sed -i 's/^main_screen = .*/main_screen = all/' "$SET/lumen.ini"
runset start pick:Games select:"Main screen shows" screen a b b screen
check "Games shows Main screen shows with its value" bash -c "grep -qE 'Main screen shows +All games' '$WORK/out'"
check "A moves it on, saved" bash -c "grep -qx 'main_screen = god' '$SET/lumen.ini'"
sed -i '/^main_screen = /d' "$SET/lumen.ini"
rm -rf "$SET/games/beta"
runset start pick:Games pick:"Games show as" screen
check "a setting changed back is written in place" bash -c "grep -qx 'games_view = list' '$SET/lumen.ini' && [ \"\$(grep -c '^games_view' '$SET/lumen.ini')\" = 1 ]"
runset start wait:100 pixel:1,1
check "the 12-hour clock draws without errors" lacks "rml: warning"
check "a background scan that finds the same games saves and shows nothing again" bash -c "grep -qF 'library: 1 games scanned in' '$WORK/out' && grep -qF 'in the background; none changed' '$WORK/out' && ! grep -qF 'games found' '$WORK/out'"
runset start pick:Games pick:"Game folders" screen
check "Game folders opens from Menu > Games" last_screen_has "Games > Game folders"
printf 'clock = sundial\n' >>"$SET/lumen.ini"
runset start pick:Settings screen
check "a value it doesn't know is logged, and the default used" bash -c "grep -qF 'config: clock = sundial' '$WORK/out' && grep -qE 'Clock +24-hour' '$WORK/out'"

# The development server (src/core/lm_dev.h): on with dev.txt, every request carrying its token; files written only in
# Lumen's folder, lumen.xex as lumen-update.xex; a restart starts that.
DEV="$WORK/dev"
mkdir -p "$DEV"
cp -r "$DIST/lib" "$DIST/ui" "$DEV/"
printf 'old' >"$DEV/lumen.xex"
printf 'tok3n 49930\n' >"$DEV/dev.txt"
HOST_BASE="$DEV" runlib_base real:4000 >/dev/null &
DEV_PID=$!
sleep 2
python3 "$(dirname "$0")/dev_client.py" 49930 wrong "GET /" >"$WORK/dev_wrong"
python3 "$(dirname "$0")/dev_client.py" 49930 tok3n "GET /" "PUT /../escape.txt x" "PUT //etc/x x" "PUT /a/../b x" \
	"PUT /odd*name x" "PUT /plugins/new/main.lua hello" 'PUT /plugins/added/main.lua lumen.log("here after a reload")' \
	"POST /reload" >"$WORK/dev_ok"
sleep 1
python3 "$(dirname "$0")/dev_client.py" 49930 tok3n "PUT /lumen.xex NEWBUILD" "POST /restart" >>"$WORK/dev_ok"
wait "$DEV_PID"
check "the development server refuses a request without dev.txt's token" grep -qx 'GET / 403' "$WORK/dev_wrong"
check "and answers one with it" grep -qx 'GET / 200' "$WORK/dev_ok"
check "it writes nothing outside Lumen's folder" bash -c "grep -qx 'PUT /../escape.txt 400' '$WORK/dev_ok' && grep -qx 'PUT //etc/x 400' '$WORK/dev_ok' && grep -qx 'PUT /a/../b 400' '$WORK/dev_ok' && grep -qx 'PUT /odd\*name 400' '$WORK/dev_ok' && [ ! -e '$WORK/escape.txt' ] && [ ! -e '$DEV/b' ]"
check "it writes a file in its folder, its folders made" bash -c "grep -qx 'PUT /plugins/new/main.lua 200' '$WORK/dev_ok' && [ \"\$(cat '$DEV/plugins/new/main.lua')\" = hello ]"
check "a new lumen.xex goes in beside the running one" bash -c "[ \"\$(cat '$DEV/lumen-update.xex')\" = NEWBUILD ] && [ \"\$(cat '$DEV/lumen.xex')\" = old ]"
check "a reload loads the plugins again, one sent since included, without a restart" bash -c "grep -qx 'POST /reload 200' '$WORK/dev_ok' && grep -qF '[added] here after a reload' '$WORK/out' && [ \$(grep -n 'here after a reload' '$WORK/out' | cut -d: -f1) -lt \$(grep -n '^launched:' '$WORK/out' | cut -d: -f1) ]"
check "and a restart starts it" bash -c "grep -qx 'POST /restart 200' '$WORK/dev_ok' && grep -qF 'launched: $DEV/lumen-update.xex' '$WORK/out'"

# The color scheme: Menu > Settings > Color scheme. Its own folder, with the
# UI, so what's set can be seen drawn.
TH="$WORK/theme"
mkdir -p "$TH/games/alpha"
cp -r "$DIST/lib" "$DIST/ui" "$DIST/themes" "$TH/"
touch "$TH/games/alpha/default.xex"
printf '# mine\nscan = %s/games\n' "$TH" >"$TH/lumen.ini"
runth() { HOST_BASE="$TH" runlib_base "$@"; }
printf 'color = accent #ff7a45ff\n' >>"$TH/lumen.ini"
runth wait:300 pixel:70,64
check "the logo follows the theme's accent" has "pixel 70,64 = FFFFBA9E"
sed -i '/^color = accent #ff7a45ff$/d' "$TH/lumen.ini"
runth start pick:Settings screen pick:Color screen
check "Menu > Settings has the theme and the color scheme, each beside its name" bash -c "grep -qE '^\|> Theme +Lumen' '$WORK/out' && grep -qE '^\|  Color scheme +Lumen' '$WORK/out'"
check "Color scheme lists the presets and each colour, from the stylesheet" bash -c "grep -qF 'Settings > Color scheme' '$WORK/out' && grep -qE 'Presets +Lumen' '$WORK/out' && grep -qE 'Background, bottom +#0e1420' '$WORK/out' && grep -qE 'Accent +#4fc3b0' '$WORK/out' && grep -qE 'Notifications +#1b2638f0' '$WORK/out'"
# A gradient background: Background, bottom set apart from Background, the page fades from one to the other.
printf 'color = background-end #3a1a4aff\n' >>"$TH/lumen.ini"
runth wait:300 pixel:5,5 pixel:5,360 pixel:5,714
check "Background, bottom fades the background into it" bash -c "grep -qF 'pixel 5,5 = FF0E1420' '$WORK/out' && grep -qF 'pixel 5,360 = FF241735' '$WORK/out' && grep -qF 'pixel 5,714 = FF3A1A4A' '$WORK/out'"
sed -i '/^color = background-end /d' "$TH/lumen.ini"
runth start pick:Settings pick:Color down down down down down down down a right right screen b screen
check "the picker's hue moves with left and right" bash -c "grep -qF 'Settings > Color scheme > Accent' '$WORK/out' && grep -qF '‹ 180° ›' '$WORK/out' && grep -qE 'Type a color code +#50c3c3' '$WORK/out'"
check "B saves the colour, the scrollbar following the accent" bash -c "grep -qx 'color = accent #50c3c3ff' '$TH/lumen.ini' && grep -qx 'color = accent-soft #50c3c3a0' '$TH/lumen.ini' && grep -qx '# mine' '$TH/lumen.ini'"
check "and Color scheme shows it, as no preset's" bash -c "grep -qE '^\|> Accent +#50c3c3' '$WORK/out' && grep -qE 'Presets +Custom' '$WORK/out'"
runth start pick:Settings pick:Color down down down down down down down a down down down a type:nope a type:#c2562c b screen
check "a code that isn't a colour is said so" has "notify: Not a color code: nope"
check "a typed code sets the colour" bash -c "grep -qE '^\|> Accent +#c2562c' '$WORK/out' && grep -qx 'color = accent #c2562cff' '$TH/lumen.ini'"
runth start pick:Settings pick:Color down down down down down down down a down down down down a b screen
check "the picker's default puts a colour back" bash -c "grep -qE '^\|> Accent +#4fc3b0' '$WORK/out' && ! grep -q '^color = accent ' '$TH/lumen.ini'"
runth start pick:Settings pick:Color a down down down down down down down a screen
check "a preset sets the whole palette" bash -c "grep -qE '^\|> Daylight +in use' '$WORK/out' && grep -qx 'color = background #eef1f5ff' '$TH/lumen.ini' && grep -qF 'notify: Color scheme: Daylight'  '$WORK/out'"
runth start wait:100 pixel:600,140 pixel:5,5 pick:Settings screen
check "the next start draws it" bash -c "grep -qF 'pixel 600,140 = FF2A7DE1' '$WORK/out' && grep -qF 'pixel 5,5 = FFEEF1F5' '$WORK/out' && grep -qE '^\|  Color scheme +Daylight' '$WORK/out'"
check "a theme draws without RmlUi's warnings" bash -c "! grep -qF 'rml: warning' '$WORK/out' && ! grep -qF 'rml: error' '$WORK/out'"
runth start pick:Settings pick:Color a a
check "Lumen's preset clears the color lines" bash -c "grep -qx 'color =' '$TH/lumen.ini' && [ \"\$(grep -c '^color' '$TH/lumen.ini')\" = 1 ]"
runth start wait:100 pixel:600,140
check "and the look is the stylesheet's again" has "pixel 600,140 = FF4FC3B0"
printf 'color = nonsense #ffffff\ncolor = text purple\n' >>"$TH/lumen.ini"
runth start pick:Settings pick:Color screen
check "color lines it can't use are logged, and the look's colours kept" bash -c "grep -qF 'config: color = nonsense #ffffff isn'\''t a colour' '$WORK/out' && grep -qF 'config: color = text purple: not a colour' '$WORK/out' && grep -qE 'Text +#dfe6ee' '$WORK/out'"
# Colours from before there were themes to choose, as theme lines: read, and moved to color lines by the next change.
printf '# mine\nscan = %s/games\ntheme = accent #ff7a45ff\n' "$TH" >"$TH/lumen.ini"
runth wait:300 pixel:70,64 start pick:Settings pick:Color down down a down down down down a b
check "colours kept as theme lines are still read" has "pixel 70,64 = FFFFBA9E"
check "and a change moves them to color lines" bash -c "grep -qx 'color = accent #ff7a45ff' '$TH/lumen.ini' && ! grep -q '^theme = accent' '$TH/lumen.ini'"

# Themes: Menu > Settings > Theme, those in themes/ with a theme.rcss, over Lumen's own look.
printf '# mine\nscan = %s/games\n' "$TH" >"$TH/lumen.ini"
mkdir -p "$TH/themes/no-sheet" "$TH/themes/red-bar"
printf '.row.selected { background-color: #ff0000; decorator: none; }\nbody { --accent: #00ff00; }\n' >"$TH/themes/red-bar/theme.rcss"
runth start pick:Settings pick:Theme screen pick:Red wait:100 screen pixel:600,240 b pick:Color screen
check "Theme lists the themes there are, and Lumen's own look" bash -c "grep -qE '^\|> Lumen +in use' '$WORK/out' && grep -qE '^\|  Glass' '$WORK/out' && grep -qE '^\|  Showcase' '$WORK/out' && ! grep -qi 'no.sheet' '$WORK/out'"
check "one chosen is in use, drawn at once and saved" bash -c "grep -qE '^\|> Red bar +in use' '$WORK/out' && grep -qF 'pixel 600,240 = FFFF0000' '$WORK/out' && grep -qx 'theme = red-bar' '$TH/lumen.ini'"
check "its palette is the color scheme's defaults" grep -qE '^\|  Accent +#00ff00' "$WORK/out"
printf 'color = accent #ff7a45ff\n' >>"$TH/lumen.ini"
runth wait:300 pixel:600,140 pixel:70,64
check "the next start has it, the color scheme over it" bash -c "grep -qF 'pixel 600,140 = FFFF0000' '$WORK/out' && grep -qF 'pixel 70,64 = FFFFBA9E' '$WORK/out'"
runth start pick:Settings pick:Theme pick:Lumen wait:100 b b b wait:100 pixel:600,140
check "Lumen's own look comes back, the color scheme kept" bash -c "grep -qx 'theme =' '$TH/lumen.ini' && grep -qx 'color = accent #ff7a45ff' '$TH/lumen.ini' && grep -qF 'pixel 600,140 = FFFF7A45' '$WORK/out'"
for theme in glass showcase; do
	for size in 1280x720 640x480; do
		printf 'scan = %s/games\ntheme = %s\ngames_view = covers\n' "$TH" $theme >"$TH/lumen.ini"
		runth --size $size wait:300 pixel:5,5 start wait:60 pixel:5,5 pick:Settings wait:60 pixel:5,5
		check "$theme draws at $size without RmlUi's warnings" bash -c "grep -qF 'ui: theme $theme' '$WORK/out' && ! grep -qE 'rml: (warning|error)' '$WORK/out'"
	done
done
# 3D: Showcase's cases, the selected one turned so its spine shows left of its cover, and <model>, any .obj, in a page
# of its own: a cube whose near side hides the far ones, one turned away, and files that aren't models.
printf 'scan = %s/games\ntheme = showcase\ngames_view = covers\n' "$TH" >"$TH/lumen.ini"
runth wait:600 pixel:522,400 pixel:524,400
check "a case's spine is lit paper, and its rounded edge green plastic" bash -c "grep -qE 'pixel 522,400 = FF(8|9|A).(8|9|A)' '$WORK/out' && grep -qE 'pixel 524,400 = FF[3-6].[7-9A].[4-7]' '$WORK/out'"
# As the original Xbox has it: past the spine's outer edge, some of its colour rather than only the background.
runth wait:600 pixel:513,400
edge_without=$(grep '^pixel 513' "$WORK/out")
runth --soft-edges wait:600 pixel:513,400
check "--soft-edges fades a case's outline into the background" bash -c "[ '$edge_without' = 'pixel 513,400 = FF1E3E43' ] && grep -qE 'pixel 513,400 = FF4[0-9A-F]5[0-9A-F]5[0-9A-F]' '$WORK/out'"
printf 'scan = %s/games\ngames_view = covers\n' "$TH" >"$TH/lumen.ini"
runth wait:600 pixel:522,400
check "Lumen's own look has no cases" bash -c "! grep -qE 'pixel 522,400 = FF[4-9A-F]' '$WORK/out'"
printf 'v -1 -1 1\nv 1 -1 1\nv 1 1 1\nv -1 1 1\nv -1 -1 -1\nv 1 -1 -1\nv 1 1 -1\nv -1 1 -1\nf 1 2 3 4\nf 6 5 8 7\nf -4 -8 -5 -1\nf 2 6 7 3\nf 4 3 7 8\nf 5 6 2 1\n' >"$TH/ui/cube.obj"
printf 'v 0 0 0\nf 1 2 9\n' >"$TH/ui/bad.obj"
printf 'not a model\n' >"$TH/ui/empty.obj"
cp "$TH/ui/shell.rml" "$WORK/shell.rml"
style='position: absolute; top: 200px; width: 200px; height: 200px; color: #ff0000; z-index: 9;'
sed -i "s|<div id=\"footer\">|<model src=\"cube.obj\" style=\"$style left: 100px;\"/><model src=\"cube.obj\" style=\"$style left: 400px; transform: rotateY(180deg);\"/><model src=\"bad.obj\" style=\"$style left: 700px;\"/><model src=\"empty.obj\" style=\"$style left: 900px;\"/><div id=\"footer\">|" "$TH/ui/shell.rml"
runth wait:100 pixel:200,300 pixel:500,300 pixel:800,300
check "a model is drawn, its near side over the far ones, whichever way it's turned" bash -c "grep -qF 'pixel 200,300 = FFE00000' '$WORK/out' && grep -qF 'pixel 500,300 = FFE00000' '$WORK/out'"
check "a file that isn't a model is logged, and nothing drawn" bash -c "grep -qF 'bad.obj isn'\''t a model' '$WORK/out' && grep -qF 'empty.obj isn'\''t a model' '$WORK/out' && ! grep -qF 'pixel 800,300 = FFE' '$WORK/out'"
cp "$WORK/shell.rml" "$TH/ui/shell.rml"
for theme in gone ../ui; do
	printf 'scan = %s/games\ntheme = %s\n' "$TH" $theme >"$TH/lumen.ini"
	runth wait:300 pixel:600,140
	check "without the theme named ($theme), it's Lumen's own look" bash -c "grep -qF 'pixel 600,140 = FF4FC3B0' '$WORK/out' && grep -qE \"no themes/gone/theme.rcss|isn't a theme's name\" '$WORK/out'"
done

fi
if part files; then
# Files: the file manager and the text editor. Each group starts from a fresh folder. $AT opens it there: Menu > Files,
# then Lumen's folder. Its menus' options are picked by name, and text is typed with type: steps.
FM="$WORK/files"
AT="start pick:Files pick:$FM"
mkfm() {
	rm -rf "$FM"
	mkdir -p "$FM/games" "$FM/stuff/sub" "$FM/tool"
	printf 'first line\r\n\tindented\r\nthird\r\n' >"$FM/notes.txt"
	printf 'one\ntwo' >"$FM/plain.txt"
	head -c 100 /dev/zero >"$FM/data.bin"
	yes "a line of text to make this file too big to edit" | head -c 300000 >"$FM/big.txt"
	: >"$FM/empty.txt"
	echo hi >"$FM/stuff/sub/a.txt"
	echo bee >"$FM/stuff/b.txt"
	touch "$FM/tool/default.xex"
	touch -d 2020-01-02T03:04:05Z "$FM/plain.txt"
}
runfm() { HOST_BASE="$FM" runlib_base "$@"; }
mkfm
runfm start pick:Files screen pick:"$FM" screen
check "Files starts at the drives, with their free space" bash -c "grep -qE '^\|> / +[0-9.]+ [MG]B free of [0-9.]+ [MG]B' '$WORK/out'"
check "a folder lists its folders, then its files with their sizes" bash -c "grep -qE '^\|> games +folder' '$WORK/out' && grep -qE '^\|  notes.txt +30 bytes' '$WORK/out' && grep -qE '^\|  big.txt +293 KB' '$WORK/out'"
check "its status counts them, with the free space" bash -c "grep -qE '^\|_ [0-9]+ items · [0-9.]+ [MG]B free' '$WORK/out'"
runfm $AT pick:data.bin screen b pick:big.txt screen
check "A on a file nothing opens has its menu, without Edit as text, nor on one too big to" bash -c "[ \"\$(grep -c '^|\[ >Copy Move Rename Delete Details' '$WORK/out')\" = 2 ] && ! grep -qF 'Edit as text' '$WORK/out'"
# The editor: plain.txt's first line edited and saved, then its second deleted and saved.
runfm $AT pick:plain.txt screen a type:uno x down y pick:Delete x screen
check "a text file opens as its lines" bash -c "grep -qE '^\|> one +1' '$WORK/out' && grep -qE '^\|  two +2' '$WORK/out'"
check "A edits a line through the keyboard" has "asked: Line 1 [one]"
check "X saves, keeping the file's endings" bash -c "[ \"\$(cat '$FM/plain.txt')\" = uno ] && ! grep -q \$'\r' '$FM/plain.txt'"
check "Y deletes a line" bash -c "[ \"\$(wc -l <'$FM/plain.txt')\" = 0 ]"
runfm $AT select:notes.txt y pick:"Edit as text" a type:changed x
printf 'changed\r\n\tindented\r\nthird\r\n' >"$WORK/expected"
check "a CRLF file stays CRLF, its last newline kept" cmp -s "$FM/notes.txt" "$WORK/expected"
mkfm
runfm $AT pick:notes.txt a type:changed b screen b screen b pick:"Don't save" screen
check "B with changes asks first, B again going on editing" bash -c "grep -qF 'Save the changes to notes.txt?' '$WORK/out' && grep -qF \"|[ Keep editing Don't save >Save\" '$WORK/out' && [ \"\$(grep -c 'notes.txt \*\$' '$WORK/out')\" = 2 ]"
check "closing without saving leaves the file" bash -c "head -1 '$FM/notes.txt' | grep -q '^first line'"
runfm $AT pick:notes.txt a type:changed b a screen
check "and Save saves and closes" bash -c "head -1 '$FM/notes.txt' | grep -q '^changed' && grep -qE '^\|> notes.txt' '$WORK/out'"
runfm $AT pick:empty.txt y a type:hello x
check "Y adds a line to an empty file" bash -c "[ \"\$(cat '$FM/empty.txt')\" = hello ]"
# Rename, cancelled then done; a new folder.
runfm $AT select:notes.txt y pick:Rename type-cancel y pick:Rename type:renamed.txt screen
check "a cancelled rename changes nothing, a done one renames" bash -c "grep -qE '^\|> renamed.txt' '$WORK/out' && test -f '$FM/renamed.txt' && ! test -e '$FM/notes.txt'"
runfm $AT select:plain.txt y pick:Rename type:renamed.txt
check "a name that's taken isn't given" bash -c "grep -qF \"notify: There's one of that name already\" '$WORK/out' && test -f '$FM/plain.txt'"
runfm $AT start pick:"New folder" type:made screen
check "Start, New folder makes one and selects it" bash -c "grep -qE '^\|> made +folder' '$WORK/out' && test -d '$FM/made'"
# Copied into its own folder it gets " (2)", with nothing asked; that moved into games; then tool deleted.
mkfm
runfm $AT select:stuff x screen y pick:Copy screen start screen a real:600 screen
check "X marks, and the status says so" bash -c "grep -qE '^\|> stuff +folder · marked' '$WORK/out' && grep -qF '|_ 1 marked' '$WORK/out' && grep -qF '|_ 1 to copy' '$WORK/out'"
check "Copy, then Start's first option, copies it" bash -c "grep -qF '|[ >Copy stuff here' '$WORK/out' && grep -qF 'notify: Copied 2 files' '$WORK/out' && cmp -s '$FM/stuff/b.txt' '$FM/stuff (2)/b.txt' && test -f '$FM/stuff (2)/sub/a.txt'"
check "beside itself, a copy gets (2)" bash -c "grep -qE '^\|. stuff \(2\) +folder' '$WORK/out'"
runfm $AT select:"stuff (2)" y pick:Move start a pick:games start a real:600
check "Move puts it in another folder, and does nothing in its own" bash -c "grep -qF \"notify: They're in this folder already\" '$WORK/out' && grep -qF 'notify: Moved 2 files' '$WORK/out' && test -f '$FM/games/stuff (2)/b.txt' && ! test -e '$FM/stuff (2)'"
runfm $AT select:tool y pick:Delete screen a wait:100 y pick:Delete right a real:600
check "deleting asks first, Cancel selected" bash -c "grep -qF 'Delete tool?' '$WORK/out' && grep -qF \"This can't be undone\" '$WORK/out' && grep -qF '|[ >Cancel Delete' '$WORK/out'"
check "and then deletes" bash -c "[ \"\$(grep -cF 'notify: Deleted 1 file' '$WORK/out')\" = 1 ] && ! test -e '$FM/tool'"
# A name that's taken: games/stuff has a b.txt of its own, one file stuff hasn't, and a folder where it has a file.
clash() {
	mkfm
	mkdir -p "$FM/games/stuff"
	echo old >"$FM/games/stuff/b.txt"
	echo mine >"$FM/games/stuff/mine.txt"
	echo old >"$FM/games/plain.txt"
}
clash
runfm $AT select:stuff x select:plain.txt x select:notes.txt x y pick:Copy pick:games start a screen a real:600
check "a name that's taken is asked about, Keep both selected" bash -c "grep -qF '|[ 2 items are here already' '$WORK/out' && grep -qF '|[ Cancel Skip >Keep both Replace' '$WORK/out'"
check "Keep both numbers the new ones" bash -c "[ \"\$(cat '$FM/games/plain.txt')\" = old ] && cmp -s '$FM/plain.txt' '$FM/games/plain (2).txt' && test -f '$FM/games/stuff (2)/b.txt' && test -f '$FM/games/notes.txt'"
clash
runfm $AT select:stuff x select:plain.txt x select:notes.txt x y pick:Copy pick:games start a pick:Skip real:600
check "Skip leaves those out, and copies the rest" bash -c "grep -qF 'notify: Copied 1 file, 2 items skipped' '$WORK/out' && [ \"\$(cat '$FM/games/stuff/b.txt')\" = old ] && test -f '$FM/games/notes.txt' && [ \$(ls '$FM/games' | wc -l) = 3 ]"
for how in Copy Move; do
	clash
	runfm $AT select:stuff x select:plain.txt x y pick:$how pick:games start a pick:Replace real:600
	check "$how: Replace replaces files, and merges folders" bash -c "[ \"\$(cat '$FM/games/plain.txt')\" = \$'one\ntwo' ] && [ \"\$(cat '$FM/games/stuff/b.txt')\" = bee ] && [ \"\$(cat '$FM/games/stuff/mine.txt')\" = mine ] && test -f '$FM/games/stuff/sub/a.txt' && [ -z \"\$(find '$FM' -name '*.part')\" ]"
done
check "Move leaves nothing behind" bash -c "! test -e '$FM/stuff' && ! test -e '$FM/plain.txt'"
clash
rm "$FM/games/stuff/b.txt"
mkdir "$FM/games/stuff/b.txt"
runfm $AT select:stuff y pick:Move pick:games start a pick:Replace real:600 screen
check "a file never replaces a folder: it stops, says so, and loses nothing" bash -c "grep -qF 'Moving stuff stopped' '$WORK/out' && grep -qF 'is a folder, not a file' '$WORK/out' && test -f '$FM/stuff/b.txt' && test -d '$FM/games/stuff/b.txt'"
# Replacing the folder it's in with a folder inside it would take both: it's kept beside it.
mkfm
mkdir -p "$FM/stuff/stuff"
echo deep >"$FM/stuff/stuff/deep.txt"
runfm $AT pick:stuff select:stuff y pick:Move b start a pick:Replace real:600
check "a folder doesn't replace the one it's in" bash -c "[ \"\$(cat '$FM/stuff (2)/deep.txt')\" = deep ] && test -f '$FM/stuff/b.txt'"
mkfm
runfm $AT select:stuff y pick:Copy pick:stuff start a real:600 screen
check "a folder can't be copied into itself" bash -c "grep -qF 'Copying stuff stopped' '$WORK/out' && grep -qF \"can't put $FM/stuff inside itself\" '$WORK/out'"
runfm $AT pick:tool a screen a
check "a .xex can be started from its menu" bash -c "grep -qF '|[ >Start it Copy' '$WORK/out' && grep -qF 'launched: $FM/tool/default.xex' '$WORK/out'"
# A pipe is a file that takes as long as whoever writes it: the copy's dialog, hidden, then its end; and one cancelled.
slow_file() {
	mkfifo "$FM/slow.bin"
	timeout 20 bash -c 'exec 3>"$1"; sleep "$2"; echo data >&3' _ "$FM/slow.bin" "$1" &
}
slow_file 3
runfm $AT select:slow.bin y pick:Copy pick:games start a real:900 screen a screen b b b pick:Exit screen pick:Files until:"Copied 1 file"
check "a longer copy has a dialog with how far it is, Hide selected" bash -c "grep -qF '|[ Copying slow.bin' '$WORK/out' && grep -qF 'To $FM/games' '$WORK/out' && grep -qF '|[ Cancel >Hide' '$WORK/out'"
check "hidden, it carries on, Files closed too, and finishes" bash -c "grep -qF 'notify: Copied 1 file' '$WORK/out' && [ \"\$(cat '$FM/games/slow.bin')\" = data ]"
check "Lumen doesn't end during it" has "notify: Files are being copied, moved or deleted"
wait
rm -f "$FM/slow.bin" "$FM/games/slow.bin"
echo old >"$FM/games/slow.bin"
slow_file 2
runfm $AT select:slow.bin y pick:Copy pick:games start a pick:Replace real:900 pick:Cancel until:"Cancelled after"
check "cancelled, what it was to replace is as it was" bash -c "[ \"\$(cat '$FM/games/slow.bin')\" = old ] && [ -z \"\$(find '$FM' -name '*.part')\" ]"
wait
rm -f "$FM/slow.bin"
# Details, sorting, and marking all.
runfm $AT select:stuff y pick:Details real:300 screen b select:plain.txt y pick:Details real:300 screen
check "Details adds up a folder" bash -c "grep -qF 'Folder in $FM' '$WORK/out' && grep -qF 'Size: 7 bytes' '$WORK/out' && grep -qF 'Holds: 2 files, 1 folder' '$WORK/out'"
check "and says when a file changed" bash -c "grep -qE 'Changed: 2020-01-0[123] ' '$WORK/out'"
runfm $AT start pick:"Sort by" pick:Size screen start pick:"Sort by" pick:Date screen
check "sorted by size, the biggest file is first" bash -c "awk '/^\+-/{n++} n==1' '$WORK/out' | grep -A1 -E 'ui +folder|tool +folder' | grep -qE 'big.txt|lumen.db'"
check "sorted by date, the dates show, the oldest last" bash -c "awk '/^\+-/{n++} n==2' '$WORK/out' | grep -E '^\|[ >] ' | tail -1 | grep -qE 'plain.txt +2020-01-0'"
runfm $AT start pick:"Mark all" screen start pick:"Unmark all" screen
check "Mark all marks every entry, and Unmark all none" bash -c "grep -qE '^\|_ 9 marked' '$WORK/out' && ! awk '/^\+-/{n++} n==2' '$WORK/out' | grep -q marked"
# On a PC, deleting a link to a folder deletes the link, never what it points to.
ln -s "$FM/stuff" "$FM/linkdir"
runfm $AT select:linkdir y pick:Delete pick:Delete real:600
check "deleting a link to a folder leaves the folder" bash -c "! test -e '$FM/linkdir' && test -f '$FM/stuff/b.txt'"
rm -f "$FM/linkdir"
runfm $AT pick:stuff b screen b screen b screen
check "B goes up, the folder it came from selected, then to the drives, then closes" bash -c "grep -qE '^\|> stuff +folder' '$WORK/out' && last_screen() { awk '/^\+-/{buf=\"\"} {buf=buf \$0 \"\n\"} END{printf \"%s\", buf}' '$WORK/out'; }; last_screen | grep -qx '|All games > Menu' "
# Two notifications reach as high as a dialog's buttons at 480p: the dialog is over them, so Hide is still seen.
rm -f "$FM/slow.bin" "$FM/games/slow.bin"
cp -r "$DIST/ui" "$FM/"
slow_file 2
runfm --size 640x480 $AT select:plain.txt y pick:Copy select:slow.bin y pick:Copy pick:games start a real:900 pixel:560,314 b until:"Copied 1 file"
check "480p: notifications don't hide a dialog's buttons" has "pixel 560,314 = FF4FC3B0"
wait
rm -f "$FM/slow.bin"
# Drawn: a menu over the page, at 480p too, and put away.
cp -r "$DIST/ui" "$FM/"
for size in 1280x720 640x480; do
	at=$([ $size = 1280x720 ] && echo 500,300 || echo 330,235)
	runfm --size $size $AT wait:200 pixel:$at y wait:200 pixel:$at b wait:200 pixel:$at
	check "a menu is drawn over the page at $size, and put away" bash -c "p=(\$(sed -n 's/^pixel.*= //p' '$WORK/out')); [ \"\${p[0]}\" != \"\${p[1]}\" ] && [ \"\${p[0]}\" = \"\${p[2]}\" ] && ! grep -E 'rml: (error|warning)' '$WORK/out'"
done

fi
if part main; then
# The Guide: ending Lumen under it hangs the console, so a launch or an exit waits for it to close. guide-open and
# guide-close stand in for it; a plugin's lumen.launch, from a timer, is held the same way.
GUIDE="$WORK/guide"
mkdir -p "$GUIDE/games/alpha"
cp -r "$DIST/lib" "$GUIDE/"
touch "$GUIDE/games/alpha/default.xex"
HOST_BASE="$GUIDE" runlib_base guide-open a wait:100 screen guide-close
check "a launch under the Guide waits for it to close" bash -c "grep -qF 'launch: $GUIDE/games/alpha/default.xex, once the Guide closes' '$WORK/out' && [ \$(grep -n '^+-' '$WORK/out' | head -1 | cut -d: -f1) -lt \$(grep -n '^launched:' '$WORK/out' | cut -d: -f1) ]"
HOST_BASE="$GUIDE" runlib_base --lua "lumen.after(50, function() lumen.launch('$GUIDE/games/alpha/default.xex') end)" guide-open wait:200 screen guide-close
check "so does a plugin's" bash -c "grep -qF 'once the Guide closes' '$WORK/out' && [ \$(grep -n '^+-' '$WORK/out' | head -1 | cut -d: -f1) -lt \$(grep -n '^launched:' '$WORK/out' | cut -d: -f1) ]"
HOST_BASE="$GUIDE" runlib_base start guide-open up a wait:100 screen guide-close
check "and Exit" bash -c "grep -qF 'exit: once the Guide closes' '$WORK/out' && grep -qF 'exit: to the Xbox dashboard' '$WORK/out'"

fi

if part discs; then

# Discs: $LUMEN_DISC stands in for the drive on a PC, watched every 2 s, so these run in real time.
DISCB="$WORK/discbase"
DISC="$WORK/disc"
mkdir -p "$DISCB/games/alpha" "$DISC"
cp -r "$DIST/lib" "$DIST/ui" "$DISCB/"
touch "$DISCB/games/alpha/default.xex"
$MAKE_XEX "$DISC/default.xex" 4D53DD01 "Disc Game"
rundisc() { LUMEN_DISC="$DISC" HOST_BASE="$DISCB" runlib_base "$@"; }
rundisc real:2500 screen x lb screen
check "a game disc is listed first" bash -c "grep -qF 'notify: Disc: Disc Game' '$WORK/out' && grep -qE '^\|> Disc Game +Disc · 4D53DD01' '$WORK/out'"
check "it can't be a favorite" has "notify: A disc can't be a favorite"
check "and shows with the favorites too" bash -c "awk '/^\|Favorites/,/^\+\$/' '$WORK/out' | grep -q 'Disc Game'"
rundisc real:2500 a
check "A starts the disc's game" has "launched: $DISC/default.xex"
rundisc real:2500 start pick:System screen
check "System says what's in the drive" bash -c "grep -qE 'Disc drive +an Xbox 360 game · 4D53DD01' '$WORK/out'"
check "the disc isn't kept in the cache" bash -c "python3 -c \"import sqlite3,sys; c=sqlite3.connect(sys.argv[1]); sys.exit(c.execute('select count(*) from games where kind = ?', ('disc',)).fetchone()[0] != 0)\" '$DISCB/lumen.db'"
rundisc real:2500 wait:100 pixel:600,140
check "it's highlighted in amber, not teal" has "pixel 600,140 = FFE8A33C"
rundisc --lua "lumen.after(2500, function() os.remove('$DISC/default.xex') end)" real:5500 screen
check "taking it out takes it off" bash -c "grep -qF 'notify: The disc in the drive isn' '$WORK/out' && ! awk '/^\+-/{buf=\"\"} {buf=buf \$0 \"\n\"} END{printf \"%s\", buf}' '$WORK/out' | grep -q 'Disc Game'"
rmdir "$DISC"
mkdir -p "$DISC"
rundisc --lua "lumen.after(2500, function() os.rename('$DISC', '$DISC.out') end)" real:5500
check "with the drive empty, the disc is out" has "notify: The disc is out"
mv "$DISC.out" "$DISC"
# An original Xbox disc: default.xbe, whose certificate gives the title ID and name.
python3 -c '
import struct, sys
xbe = bytearray(0x400)
xbe[0:4] = b"XBEH"
struct.pack_into("<I", xbe, 0x104, 0x10000)
struct.pack_into("<I", xbe, 0x118, 0x10200)
struct.pack_into("<I", xbe, 0x208, 0x4D530064)
name = "Halo Test".encode("utf-16-le")
xbe[0x20C:0x20C + len(name)] = name
open(sys.argv[1], "wb").write(xbe)
' "$DISC/default.xbe"
rundisc real:2500 screen start pick:System screen
check "an original Xbox disc gives its name" bash -c "grep -qF 'notify: Disc: Halo Test' '$WORK/out' && grep -qE '^\|> Halo Test +Disc · 4D530064' '$WORK/out'"
check "and System says so" bash -c "grep -qE 'Disc drive +an original Xbox game · 4D530064' '$WORK/out'"

fi

if part main; then

# Native plugins: tests/native/example.c as a shared library, called through lumen.native.
if [ -n "$NATIVE" ] && [ -f "$NATIVE/example.so" ]; then
	NAT="$WORK/native"
	mkdir -p "$NAT/plugins/nat" "$NAT/games"
	cp -r "$DIST/lib" "$NAT/"
	cp "$NATIVE/example.so" "$NATIVE/old.so" "$NAT/plugins/nat/"
	cat >"$NAT/plugins/nat/main.lua" <<'LUA'
local ex, err = lumen.native("example")
lumen.log("load", ex ~= nil, err, ex and ex.name, ex and ex.version)
lumen.log("add", ex.add(2, 40))
lumen.log("reverse", ex.reverse("Lumen"))
lumen.log("types", ex.types(true, 1, 2.5, "s", {}, nil))
lumen.log("count", ex.count(), ex.count())
lumen.log("fail", pcall(ex.fail))
lumen.log("bad add", pcall(ex.add, "x", 1))
lumen.log("again", lumen.native("example").count())
lumen.log("old", lumen.native("old"))
lumen.log("missing", lumen.native("nothing"))
LUA
	HOST_BASE="$NAT" runlib_base
	check "lumen.native loads a native plugin, its load run" bash -c "grep -qF 'native example: loaded' '$WORK/out' && grep -qF 'lua: [nat] load true nil example 1.0' '$WORK/out'"
	check "its functions take and give integers" has "lua: [nat] add 42"
	check "and strings, through Lumen's memory" has "lua: [nat] reverse nemuL"
	check "arguments' types are told apart, fractions as other" has "lua: [nat] types bioson 6 true nil"
	check "a plugin keeps its state between calls" has "lua: [nat] count 101 102"
	check "an error is Lua's, with the plugin's and function's names" has "lua: [nat] fail false example.fail: failed on purpose"
	check "a function's own checks fail the call" has "lua: [nat] bad add false example.add: add needs two whole numbers"
	check "loaded once: a second lumen.native is the same plugin" has "lua: [nat] again 103"
	check "a plugin built for another version isn't loaded" has "old.so: it was built for another version of lumen_native.h"
	check "a missing file is nil and why" bash -c "grep -qF 'lua: [nat] missing nil can' '$WORK/out' && grep -qF 'nothing.so' '$WORK/out'"
	check "its unload runs as Lumen ends" has "native example: unloaded"
else
	echo "SKIP: native plugins' tests need the plugins tests/native builds"
fi

# lumen.resolve: name lookups on threads of Lumen's own, waited for inside a task.
RES="$WORK/resolve"
mkdir -p "$RES"
cp -r "$DIST/lib" "$RES/"
HOST_BASE="$RES" runlib_base --lua 'lumen.spawn(function()
	lumen.log("localhost", lumen.resolve("localhost"))
	local ip, err = lumen.resolve("no-such-host.invalid")
	lumen.log("invalid", ip, err ~= nil)
	local gone = lumen.spawn(function() lumen.resolve("localhost") lumen.log("not cancelled") end)
	gone:cancel()
	lumen.sleep(50)
	lumen.log("resolve done")
end)
lumen.log("outside", pcall(lumen.resolve, "localhost"))' real:1500
check "lumen.resolve looks a name up" has "lua: localhost 127.0.0.1"
check "a name that isn't there is nil and why" has "lua: invalid nil true"
check "a cancelled task's lookup is dropped" bash -c "grep -qF 'lua: resolve done' '$WORK/out' && ! grep -qF 'not cancelled' '$WORK/out'"
check "lumen.resolve needs a task" bash -c "grep -F 'lua: outside false' '$WORK/out' | grep -q 'only inside lumen.spawn'"

fi

# The network: HTTP (and the covers plugin, into the packages' base), then Game Share.
if part network; then
# On its own, the packages' base as the main part leaves it: made, and showing the games as covers.
if [ ! -d "$PKG" ]; then
	make_pkg
	printf 'games_view = covers\n' >"$PKG/lumen.ini"
fi

# lumen.http against tests/http_server.py: HTTP, and HTTPS under a test CA made here, which the base trusts as its
# cacert.pem. real: steps run frames by the PC's clock, as the requests take real time.
if command -v openssl >/dev/null; then
	NET="$WORK/net"
	mkdir -p "$NET/certs"
	cp -r "$DIST/lib" "$NET/"
	C="$NET/certs"
	openssl req -x509 -newkey ec -pkeyopt ec_paramgen_curve:prime256v1 -nodes -keyout "$C/ca.key" -out "$C/ca.pem" \
		-days 2 -subj "/CN=Lumen test CA" 2>/dev/null
	openssl req -newkey ec -pkeyopt ec_paramgen_curve:prime256v1 -nodes -keyout "$C/server.key" -out "$C/server.csr" \
		-subj "/CN=localhost" 2>/dev/null
	printf 'subjectAltName=DNS:localhost\n' >"$C/ext"
	openssl x509 -req -in "$C/server.csr" -CA "$C/ca.pem" -CAkey "$C/ca.key" -CAcreateserial -out "$C/server.pem" \
		-days 2 -extfile "$C/ext" 2>/dev/null
	cp "$C/ca.pem" "$NET/cacert.pem"
	python3 "$(dirname "$0")/http_server.py" "$WORK/ports" "$C/server.pem" "$C/server.key" &
	SERVER_PID=$!
	for _ in $(seq 50); do [ -s "$WORK/ports" ] && break; sleep 0.1; done
	read -r HTTP_PORT HTTPS_PORT <"$WORK/ports"
	H="http://localhost:$HTTP_PORT"
	S="https://localhost:$HTTPS_PORT"
	DOWNLOAD="$NET/download.bin"
	HTTP_LUA="local H, S, D = '$H', '$S', '$DOWNLOAD'"'
local function show(name, r, err)
	if not r then lumen.log(name, "error", err) return end
	local headers = r.headers["x-test"] or "-"
	lumen.log(name, r.status, r.body and ("[" .. r.body .. "]") or "nobody", headers, r.url)
end
lumen.spawn(function()
	show("get", lumen.http(H .. "/hello"))
	show("post", lumen.http(H .. "/echo", { method = "POST", body = "the body", headers = { ["X-Thing"] = "thing" } }))
	show("missing", lumen.http(H .. "/missing"))
	show("redirect", lumen.http(H .. "/redirect"))
	show("nofollow", lumen.http(H .. "/redirect", { follow = false }))
	show("head", lumen.http(H .. "/hello", { method = "HEAD" }))
	show("big", lumen.http(H .. "/big", { max_bytes = 1000 }))
	local r = lumen.http(H .. "/big")
	lumen.log("bigok", r and #r.body)
	show("file", lumen.http(H .. "/file", { to = D }))
	local f = io.open(D, "rb")
	lumen.log("written", f and #f:read("a"), io.open(D .. ".part") == nil)
	if f then f:close() end
	show("file404", lumen.http(H .. "/missing", { to = D .. ".404" }))
	lumen.log("file404 written", io.open(D .. ".404") ~= nil)
	show("slow", lumen.http(H .. "/slow", { timeout_ms = 300 }))
	show("refused", lumen.http("http://localhost:1/"))
	show("ftp", lumen.http("ftp://localhost/"))
	show("https", lumen.http(S .. "/hello"))
	show("wronghost", lumen.http("https://127.0.0.1:'"$HTTPS_PORT"'/hello"))
	lumen.log("http done")
end)
lumen.log("outside", pcall(lumen.http, H .. "/hello"))'
	HOST_BASE="$NET" runlib_base --lua "$HTTP_LUA" real:5000
	check "lumen.http gets a page, with its headers" has "lua: get 200 [hello] yes $H/hello"
	check "a POST sends its body and headers" has "lua: post 200 [POST thing the body]"
	check "a 404 is a response, not an error" has "lua: missing 404 [nope]"
	check "redirects are followed" has "lua: redirect 200 [hello] yes $H/hello"
	check "or not, when follow is false" has "lua: nofollow 302 []"
	check "HEAD gets the headers without a body" has "lua: head 200 [] yes"
	check "a body over max_bytes is an error" has "lua: big error the body is over 1000 bytes"
	check "a 64 KB body comes back whole" has "lua: bigok 65536"
	check "to= writes the body to a file, through a .part file" bash -c "grep -qF 'lua: file 200 nobody' '$WORK/out' && grep -qF 'lua: written 1024 true' '$WORK/out'"
	check "but not for a status other than 2xx" bash -c "grep -qF 'lua: file404 404 nobody' '$WORK/out' && grep -qF 'lua: file404 written false' '$WORK/out'"
	check "timeout_ms ends a slow request" bash -c "grep -E 'lua: slow error' '$WORK/out' | grep -qi 'timeout\|timed out'"
	check "a refused connection is an error" has "lua: refused error"
	check "only HTTP and HTTPS are allowed" has "lua: ftp error"
	check "HTTPS works under a CA in cacert.pem" has "lua: https 200 [hello] yes $S/hello"
	check "a certificate for another name is refused" has "lua: wronghost error"
	check "lumen.http needs a task" bash -c "grep -F 'lua: outside false' '$WORK/out' | grep -q 'only inside lumen.spawn'"
	check "and every request finishes" has "lua: http done"

	cp "$DIST/cacert.pem" "$NET/cacert.pem"
	HOST_BASE="$NET" runlib_base --lua "local S = '$S'"'
lumen.spawn(function()
	local r, err = lumen.http(S .. "/hello")
	lumen.log("mozilla", r and r.status, err)
	local slow = lumen.spawn(function() lumen.http("'"$H"'/slow") lumen.log("not cancelled") end)
	lumen.sleep(100)
	slow:cancel()
	lumen.sleep(100)
	lumen.log("cancelled")
end)' real:1500
	check "under Mozilla's roots alone, the test CA isn't trusted" bash -c "grep -F 'lua: mozilla nil' '$WORK/out' | grep -qi 'certificate'"
	check "a cancelled task's request is dropped" bash -c "grep -qF 'lua: cancelled' '$WORK/out' && ! grep -qF 'not cancelled' '$WORK/out'"
	rm -f "$NET/cacert.pem"
	HOST_BASE="$NET" runlib_base a
	check "without cacert.pem, the log says HTTPS will fail" has "http: no $NET/cacert.pem"

	# plugins/covers on $PKG's games, from the test server's copy of the dump's layout. 4D5309F3 has a cover already.
	mkdir -p "$PKG/plugins/covers" "$PKG/covers"
	cp "$DIST/plugins/covers/main.lua" "$PKG/plugins/covers/"
	echo "$H/dump/" >"$PKG/plugins/covers/source.txt"
	cp "$(dirname "$0")/cover.png" "$PKG/covers/4D5309F3.png"
	runpkg start pick:Games pick:"Fetch covers" real:3000 screen
	check "Fetch covers takes the official cover" bash -c "grep -qF '[covers] 58410001 Alpha Demand fetched cover 76' '$WORK/out' && test -s '$PKG/covers/58410001.png'"
	check "and names the file after what the image is" bash -c "head -c 4 '$PKG/covers/58410001.png' | grep -q PNG"
	check "a title with no covers is said so" has "[covers] 4C410099 Original Box not fetched no covers"
	check "a title the copy hasn't is said so" has "[covers] 4D5309F0 Two Discs not fetched no covers"
	check "something that isn't an image is left out" bash -c "grep -qF '[covers] 584111F0 Café Arcade not fetched not an image' '$WORK/out' && ! ls '$PKG/covers/' | grep -q 584111F0"
	check "a title with a cover already isn't fetched again" lacks "4D5309F3 Plain Xex"
	check "the page and log sum it up" bash -c "grep -qF 'Done: 1 fetched, 3 without one' '$WORK/out' && grep -qF 'notify: Covers: 1 fetched, 3 without one' '$WORK/out'"
	runpkg real:800 pixel:640,326
	# (200, 30, 30) as DXT1 keeps it, in 5, 6 and 5 bits.
	check "and the cover shows on the games' covers" bash -c "grep -qE '^pixel 640,326 = FFC[0-9A-F]1[0-9A-F][12][0-9A-F]' '$WORK/out'"

	# With a pack named too: what the copy hasn't comes from the pack, what it has still comes from it.
	rm -f "$PKG/covers/58410001.png"
	printf '%s\n' "$H/dump/" "$H/pack/" >"$PKG/plugins/covers/source.txt"
	runpkg start pick:Games pick:"Fetch covers" real:3000 screen
	check "a cover both have is the copy's" has "[covers] 58410001 Alpha Demand fetched cover 76"
	check "an original Xbox game the copy has none for gets the pack's" bash -c "grep -qF '[covers] 4C410099 Original Box fetched from the pack' '$WORK/out' && test -s '$PKG/covers/4C410099.png'"
	check "a 360 game whose cover in the copy isn't an image gets the pack's" bash -c "grep -qF '[covers] 584111F0 Café Arcade fetched from the pack' '$WORK/out' && test -s '$PKG/covers/584111F0.png'"
	check "a title neither has is said so" bash -c "grep -qF '[covers] 4D5309F0 Two Discs not fetched no covers' '$WORK/out' && grep -qF 'Done: 3 fetched, 1 without one' '$WORK/out'"
	# A copy that doesn't answer (nothing listens on port 1).
	rm -f "$PKG/covers/58410001.png"
	printf '%s\n' "http://127.0.0.1:1/dump" "$H/pack" >"$PKG/plugins/covers/source.txt"
	runpkg real:8000
	check "by itself, a copy that doesn't answer is waited for" bash -c "grep -qF '[covers] 58410001 Alpha Demand not fetched' '$WORK/out' && ! test -e '$PKG/covers/58410001.png'"
	runpkg start pick:Games pick:"Fetch covers" real:3000 screen
	check "asked for, the pack's is taken" has "[covers] 58410001 Alpha Demand fetched from the pack"

	# Fetched by themselves (the "Covers and names online" setting, Yes unless lumen.ini says no): plugins/covers names a
	# title nothing else names, an encrypted .xex's, and fetches its cover; a title the copy has nothing for is left a
	# while before it's asked about again.
	AUTO="$WORK/auto"
	mkdir -p "$AUTO/plugins/covers" "$AUTO/games/locked" "$AUTO/games/empty"
	cp -r "$DIST/lib" "$DIST/ui" "$AUTO/"
	cp "$DIST/plugins/covers/main.lua" "$AUTO/plugins/covers/"
	echo "$H/dump/" >"$AUTO/plugins/covers/source.txt"
	$MAKE_XEX "$AUTO/games/locked/default.xex" 415607E1 "Secret" --encrypted
	$MAKE_XEX "$AUTO/games/empty/default.xex" 4C410099 "Empty Listing" --encrypted
	runauto() { HOST_BASE="$AUTO" runlib_base "$@"; }
	runauto screen real:7000 screen
	check "covers names a game nothing else names, by itself, from its listing" bash -c "grep -qF '[covers] 415607E1 named Locked Away' '$WORK/out' && grep -qE '^\|  Locked Away' '$WORK/out'"
	check "and fetches its cover" bash -c "grep -qF '[covers] 415607E1 locked fetched cover 3' '$WORK/out' && test -s '$AUTO/covers/415607E1.png'"
	check "telling what came" has "notify: Covers: 1 fetched, 1 game named"
	check "a title the copy has nothing for is noted" bash -c "grep -qE '^4C410099 [0-9]+$' '$AUTO/covers/misses.txt'"
	runauto real:7000
	check "and isn't asked about again on the next start" lacks "4C410099"
	check "nor is a title it's named and found a cover for" lacks "415607E1"
	printf '%s\n' "$H/dump/" "$H/pack/" >"$AUTO/plugins/covers/source.txt"
	runauto real:7000
	check "until there's another source to ask" has "[covers] 4C410099 empty fetched from the pack"
	rm -rf "$AUTO/covers" "$AUTO/lumen.db"
	echo "$H/dump/" >"$AUTO/plugins/covers/source.txt"
	printf 'online = no\n' >"$AUTO/lumen.ini"
	runauto real:7000 screen
	check "with the setting No, nothing's fetched" bash -c "! grep -qF '[covers]' '$WORK/out' && ! test -e '$AUTO/covers/415607E1.png' && grep -qE '^\|  locked' '$WORK/out'"

	# plugins/cdinfo: a music CD looked up on MusicBrainz (the test server's) by its disc ID, its cover from its release
	# group's on the Cover Art Archive, through a redirect.
	CDI="$WORK/cdinfo"
	mkdir -p "$CDI/plugins/cdinfo" "$CDI/cd" "$CDI/drive"
	cp -r "$DIST/lib" "$DIST/ui" "$CDI/"
	cp "$DIST/plugins/cdinfo/main.lua" "$CDI/plugins/cdinfo/"
	printf 'musicbrainz = http://127.0.0.1:%s/mb/ws/2\ncoverart = http://127.0.0.1:%s/caa\n' "$HTTP_PORT" "$HTTP_PORT" \
		>"$CDI/plugins/cdinfo/sources.txt"
	printf '1 audio 0 15000\n2 audio 15000 7500\n' >"$CDI/cd/toc.txt"
	: >"$CDI/cd/image.bin"
	runcdi() { LUMEN_DISC="$CDI/drive" LUMEN_CD="$CDI/cd" HOST_BASE="$CDI" runlib_base "$@"; }
	runcdi real:4500 screen a screen
	CDI_ID=$(grep -oE 'music CD [A-Za-z0-9._-]{28}' "$WORK/out" | head -1 | cut -d' ' -f3)
	check "a music CD is looked up by its disc ID as it goes in" bash -c "test -n '$CDI_ID' && grep -qF '[cdinfo] $CDI_ID is Test Album by Test Band & Friends' '$WORK/out'"
	check "and named in the games, with its artist" bash -c "grep -qE '^\|> Test Album +Test Band & Friends · Music CD · 2 tracks' '$WORK/out'"
	check "its tracks named on its page" bash -c "grep -qE '^\|  First Song +3:20' '$WORK/out' && grep -qE '^\|  Second Song +1:40' '$WORK/out'"
	check "its release group's cover fetched, through a redirect" bash -c "grep -qF '[cdinfo] $CDI_ID cover fetched' '$WORK/out' && head -c 4 '$CDI/covers/cd-$CDI_ID.png' | grep -q PNG"
	check "asking MusicBrainz as Lumen" bash -c "curl -s http://127.0.0.1:$HTTP_PORT/mb/agent | grep -qF 'Lumen/'"
	runcdi real:4500 screen
	check "the next time, it's known from lumen.db, without asking" bash -c "grep -qF 'disc: $CDI_ID is Test Album by Test Band & Friends' '$WORK/out' && ! grep -qF '[cdinfo]' '$WORK/out' && grep -qE '^\|> Test Album' '$WORK/out'"
	rm -rf "$CDI/covers" "$CDI/lumen.db"
	printf 'online = no\n' >"$CDI/lumen.ini"
	runcdi real:4500 screen
	check "with the setting No, a CD isn't looked up" bash -c "! grep -qF '[cdinfo]' '$WORK/out' && grep -qE '^\|> Music CD' '$WORK/out'"
else
	echo "SKIP: lumen.http's tests need openssl"
fi

# Game Share: Lumen's own node, and the bundled gameshare plugin as its UI, with lgsd on loopback as the other console,
# sharing two games.
if [ -n "$LGSD" ] && [ -x "$LGSD" ]; then
	GS="$WORK/gameshare"
	mkdir -p "$GS/seed/Small Game/media" "$GS/seed/Big Game" "$GS/share" "$GS/elsewhere" "$GS/plugins/gameshare"
	cp -r "$DIST/lib" "$GS/"
	cp "$DIST/plugins/gameshare/main.lua" "$GS/plugins/gameshare/"
	head -c 3000000 /dev/urandom >"$GS/seed/Small Game/default.xex"
	head -c 12345 /dev/urandom >"$GS/seed/Small Game/media/title.png"
	head -c 24000000 /dev/urandom >"$GS/seed/Big Game/default.xex"
	BIG=$("$LGSD" --scan --share "$GS/seed" | awk '$3 == "Big" {print $1}')
	rungs() { HOST_BASE="$GS" runlib_base "$@"; }
	# Lumen's node on ports 49895-49897, announcing to the seed and broadcasting only on loopback.
	gs_ini() {
		printf 'scan = %s\ngameshare_name = beside\ngameshare_folder = %s\ngameshare_port = 49895\n' "$1" "$GS/share"
		printf 'gameshare_peer = 127.0.0.1:49890\ngameshare_broadcast = 127.0.0.1\ngameshare_netdisc_port = 49898\n'
		[ -n "${2:-}" ] && printf 'gameshare = %s\n' "$2"
	}

	gs_ini "$GS/elsewhere" >"$GS/lumen.ini"
	rungs start pick:"Game Share" real:800 screen
	check "Game Share is off until it's turned on, its page saying what it is" bash -c "grep -qE '^\\|> Game Share +Off' '$WORK/out' && grep -qF 'Shares games with the other consoles on your network' '$WORK/out' && ! grep -qF 'Games on the network' '$WORK/out'"
	check "and no node runs" lacks "gameshare: sharing"
	rungs start pick:"Game Share" pick:"Game Share" real:800 screen
	check "the Game Share setting turns it on, saved to lumen.ini" bash -c "grep -qF 'config: gameshare = on' '$WORK/out' && grep -qx 'gameshare = on' '$GS/lumen.ini'"
	check "which starts the node, sharing the game folders, downloading to the folder lumen.ini names" has "gameshare: sharing 1 game folder(s) as beside; downloads to $GS/share"
	check "it's shown as on" bash -c "grep -qE 'Game Share +On' '$WORK/out'"
	check "and the node stops as Lumen ends" has "gameshare: stopped"
	# A stop while the node is scanning (both ends of every file of every game, seconds on a console) ends the scan
	# rather than waiting for it: Lumen ending at once, with 30 games of 300 files each to scan.
	GSS="$WORK/gs_stop"
	python3 -c "
import os, sys
for n in range(1, 31):
    data = os.path.join(sys.argv[1], 'games', 'game%d' % n, 'data')
    os.makedirs(data)
    open(os.path.join(data, '..', 'default.xex'), 'w').close()
    for f in range(1, 301):
        with open(os.path.join(data, 'f%d' % f), 'w') as out:
            out.write('%d %d' % (n, f))
" "$GSS"
	cp -r "$DIST/lib" "$GSS/"
	printf 'scan = %s
gameshare = on
gameshare_port = 49905
gameshare_broadcast = 127.0.0.1
gameshare_netdisc = no
' \
		"$GSS/games" >"$GSS/lumen.ini"
	HOST_BASE="$GSS" runlib_base
	check "a stop while the node scans ends the scan" bash -c "grep -qF 'scan stopped, as the node is stopping' '$WORK/out' && grep -qE 'gameshare: stopped in [0-9]+ ms' '$WORK/out'"
	# Left to finish, the scan works out each game's id, keeping them in lumen.db. The next start keeps them, but works
	# out again the id of a game whose files changed. (A scan taking over a second says so in a toast: too quick here.)
	HOST_BASE="$GSS" runlib_base real:8000
	check "Game Share works out each game's id the first time" has "gameshare: sharing 30 game(s) from 1 folder(s); 30 id(s) worked out, 0 kept from before"
	check "and the ids are kept in lumen.db" bash -c "[ \$(python3 -c \"import sqlite3,sys; print(sqlite3.connect(sys.argv[1]).execute('select count(*) from shared').fetchone()[0])\" '$GSS/lumen.db') -eq 30 ]"
	touch -d "2020-01-01" "$GSS/games/game7/data/f3"
	HOST_BASE="$GSS" runlib_base real:8000
	check "the next start keeps them, working out only a changed game's" has "gameshare: sharing 30 game(s) from 1 folder(s); 1 id(s) worked out, 29 kept from before"
	rungs real:300 rb until:"No other console can be seen" screen
	check "On the network is a category while Game Share runs, saying when no other console can be seen" bash -c "grep -qF '|On the network' '$WORK/out' && grep -qF 'No other console can be seen' '$WORK/out'"
check "and says all of it, not cut short" has "a firewall may be blocking it (docs/GAMESHARE.md)."

	# The seed serves each chunk 120 ms late, so a download of Big Game lasts about 11 s, long enough to stop it however
	# slow or fast the machine.
	"$LGSD" --name seed --share "$GS/seed" --udp-port 49890 --tcp-port 49891 --http-port 0 --netdisc-port 0 \
		--peer 127.0.0.1:49895 --broadcast 127.0.0.1 --throttle-ms 120 >"$GS/seed.log" 2>&1 &
	LGS_PIDS="$!"

	rungs start pick:"Game Share" until:"beside" screen pick:"Consoles on the network" until:"2 games" screen b pick:"Games on the network" until:"Big Game" screen
	check "Game Share's page has the plugin's pages and this console's name" bash -c "grep -qE '^\\|  Games on the network' '$WORK/out' && grep -qE '^\\|  My shared games' '$WORK/out' && grep -qE '^\\|  Name +beside' '$WORK/out'"
	check "Consoles on the network lists the other console" bash -c "grep -qE '^\\|> seed +PC · 127.0.0.1 · 2 games' '$WORK/out'"
	check "the network's games, by title, with their sizes and consoles" bash -c "grep -qE 'Big Game +22.9 MB · 1 console' '$WORK/out' && grep -qE 'Small Game +2.9 MB · 1 console' '$WORK/out'"
	check "the other console sees this one, and sees it go" bash -c "grep -qF 'peer beside' '$GS/seed.log' && grep -qF 'peer beside left' '$GS/seed.log'"

	rungs start pick:"Game Share" real:300 pick:"Games on the network" until:"Big Game" a a until:"Downloading: " real:1500 screen down down down down a until:"Stop downloading" pick:Stop until:"Download stopped" real:300 screen
	check "a download shows its progress" bash -c "grep -qE 'Downloading: [0-9]+% +[0-9.]+ [KM]B of 22.9 MB' '$WORK/out' && grep -qE 'Consoles sending +1$' '$WORK/out'"
	check "Stop download stops it" has "notify: Download stopped"
	check "and deletes what had come" bash -c "! ls -A '$GS/share' | grep -q ."

	# The download on the main screen: its row on the games, with its progress, which A opens as the Download page,
	# where Stop download stops it.
	rungs start pick:"Game Share" real:300 pick:"Games on the network" until:"Big Game" a a until:"Downloading:" b b b b until:"% · " screen a until:"All games > Download" real:300 screen down down down down down a until:"Stop downloading" pick:Stop until:"Download stopped" real:300 screen
	check "a download is on the games while it runs, with its progress" bash -c "grep -qE '^\|> Big Game +([0-9]+% · [0-9.]+ [KMG]?B of [0-9.]+ [MG]B|Looking for consoles)' '$WORK/out'"
	check "A on it opens the Download page" bash -c "grep -qF 'All games > Download' '$WORK/out' && grep -qE 'Consoles sending +[0-9]' '$WORK/out' && grep -qF 'Stop download' '$WORK/out'"
	check "where Stop download stops it, deleting what had come" bash -c "grep -qF 'notify: Download stopped' '$WORK/out' && grep -qF 'gameshare: download cancelled' '$WORK/out' && ! ls -A '$GS/share' | grep -q ."
	check "and takes its row off the games" bash -c "! awk '/^\+-/{buf=\"\"} {buf=buf \$0 \"\\n\"} END{printf \"%s\", buf}' '$WORK/out' | grep -q 'Big Game'"

	# The games on the network, a category of the games while Game Share runs (RB, after every kind): each with its
	# size, kind and consoles; A opens its page, where Download to this console starts it; stopped on the Download page.
	rungs real:300 rb until:"Big Game" screen a until:"Consoles sharing it" screen
	check "On the network lists the other consoles' games" bash -c "grep -qF '|On the network' '$WORK/out' && grep -qE '^\|> Big Game +23 MB · Folder game · 1 console' '$WORK/out' && grep -qE 'Small Game +3 MB · Folder game · 1 console' '$WORK/out'"
	check "A opens a game's page, which offers it with the space there is" bash -c "grep -qF 'On the network > Big Game' '$WORK/out' && grep -qE 'Consoles sharing it +1' '$WORK/out' && grep -qE '^\|> Download to this console +[0-9.]+ [MG]B free' '$WORK/out'"
	rungs real:300 rb until:"Big Game" a until:"Download to this console" a until:"Downloading Big Game" real:500 screen a until:"On the network > Download" real:300 down down down down down a until:"Stop downloading" pick:Stop until:"Download stopped" real:300
	check "Download to this console starts it, on the games first" bash -c "grep -qF 'notify: Downloading Big Game' '$WORK/out' && grep -qE '^\|> Big Game +([0-9]+% · |Looking)' '$WORK/out'"
	check "and the Download page stops it" bash -c "grep -qF 'notify: Download stopped' '$WORK/out' && ! ls -A '$GS/share' | grep -q ."
	# Asked for during a download, a game waits its turn: Download next on its page, listed on the Download page,
	# where A takes it out of the queue.
	gs_seed() {
		kill $LGS_PIDS 2>/dev/null
		wait $LGS_PIDS 2>/dev/null
		"$LGSD" --name seed --share "$GS/seed" --udp-port 49890 --tcp-port 49891 --http-port 0 --netdisc-port 0 \
			--peer 127.0.0.1:49895 --broadcast 127.0.0.1 --throttle-ms "$1" >>"$GS/seed.log" 2>&1 &
		LGS_PIDS="$!"
	}
	gs_seed 120
	rungs real:300 rb until:"Big Game" a until:"Download to this console" a until:"Downloading Big Game" down a until:"Download next" screen a until:"1 more waiting" until:"waiting to download" screen up a until:"Next: Small Game" screen down down down down down down a until:"taken out of the queue" until-not:"Next: Small Game" screen a until:"Stop downloading" pick:Stop until:"Download stopped" real:300
	check "a game asked for during a download is offered to download next" bash -c "grep -qE '^\|> Download next +after Big Game' '$WORK/out'"
	check "and waits its turn" bash -c "grep -qF 'notify: Small Game waits its turn: 1 ahead of it' '$WORK/out' && grep -qF 'gameshare: queued Small Game, 1 waiting' '$WORK/out'"
	check "On the network says so, and the download's row how many wait" bash -c "grep -qE 'Small Game +3 MB · waiting to download' '$WORK/out' && grep -qE 'Big Game +.*· 1 more waiting' '$WORK/out'"
	check "the Download page lists it next" bash -c "grep -qE '^\|  Stop download +deletes what.s come; the next starts' '$WORK/out' && grep -qE 'Next: Small Game +3 MB · A takes it out' '$WORK/out'"
	check "where A takes it out of the queue" bash -c "grep -qF 'notify: Small Game taken out of the queue' '$WORK/out' && grep -qF 'gameshare: Small Game taken out of the queue' '$WORK/out'"
	check "and Stop download stops the download" bash -c "grep -qF 'notify: Download stopped' '$WORK/out' && ! ls -A '$GS/share' | grep -q ."
	# The same through the gameshare plugin's pages: Download next, and the Download page listing it, where A takes it
	# out of the queue.
	rungs start pick:"Game Share" real:300 pick:"Games on the network" until:"Big Game" a a until:"Downloading" b until:"Small Game" down a until:"Download next" screen a until:"waits its turn" until:"waiting to download" screen up a until:"Next: Small Game" screen down down down down down a until:"taken out of the queue" until-not:"Next: Small Game" screen a until:"Stop downloading" pick:Stop until:"Download stopped" real:300
	check "the plugin offers a game to download next during a download" bash -c "grep -qE '^\|> Download next +after the download running' '$WORK/out' && grep -qF 'notify: Small Game waits its turn: 1 ahead of it' '$WORK/out'"
	check "its Games on the network says it's waiting" bash -c "grep -qE 'Small Game +2.9 MB · waiting to download' '$WORK/out'"
	check "and its Download page lists it next, where A takes it out" bash -c "grep -qE 'Next: Small Game +2.9 MB · A takes it out' '$WORK/out' && grep -qF 'notify: Small Game taken out of the queue' '$WORK/out'"
	check "and Stop download stops the download, nothing left to start" bash -c "grep -qF 'notify: Download stopped' '$WORK/out' && ! grep -qF 'found \"Small Game\"' '$WORK/out' && ! ls -A '$GS/share' | grep -q ."
	# A download Lumen's end stops (a game started, or Lumen restarted) carries on when Lumen starts again, from where
	# it got to: lumen.db keeps the downloads still to do, and a note beside the partial folder what had come.
	rungs real:300 rb until:"Big Game" a until:"Download to this console" a until:"Downloading Big Game" real:2500
	check "Lumen's end stops a download, noting where it got to" bash -c "grep -qE 'gameshare: download stopped at [1-9][0-9]* of 92 chunks' '$WORK/out' && [ -f '$GS/share/.$BIG.progress' ]"
	check "and lumen.db keeps it, to carry on with" bash -c "[ \$(python3 -c \"import sqlite3,sys; print(sqlite3.connect(sys.argv[1]).execute('select count(*) from downloads').fetchone()[0])\" '$GS/lumen.db') -eq 1 ]"
	rungs real:4000 screen a until:"All games > Download" real:300 down down down down down a until:"Stop downloading" pick:Stop until:"Download stopped" real:300
	check "the next start carries on with it" bash -c "grep -qF 'gameshare: carrying on with 1 download' '$WORK/out' && grep -qE 'gameshare: carrying on: [1-9][0-9]* of 92 chunks had come before' '$WORK/out'"
	check "on the games at once" bash -c "grep -qE '^\|> Big Game +([0-9]+% · |Looking for consoles)' '$WORK/out'"
	check "and stopped, it's gone from lumen.db and its folder with its note" bash -c "grep -qF 'notify: Download stopped' '$WORK/out' && ! ls -A '$GS/share' | grep -q . && [ \$(python3 -c \"import sqlite3,sys; print(sqlite3.connect(sys.argv[1]).execute('select count(*) from downloads').fetchone()[0])\" '$GS/lumen.db') -eq 0 ]"
	# Game Share's name and where its downloads go, set on its page while it's on.
	rungs start pick:"Game Share" real:300 screen pick:Name type:"Den 360" until:"Den 360" real:500 screen
	check "Game Share's page has its name and where it downloads to, while it's on" bash -c "grep -qE 'Name +beside' '$WORK/out' && grep -qE 'Downloads to +$GS/share' '$WORK/out'"
	check "a name typed is saved and shared at once" bash -c "grep -qx 'gameshare_name = Den 360' '$GS/lumen.ini' && grep -qF 'notify: Game Share'\''s name: Den 360' '$WORK/out' && grep -qF 'gameshare: sharing 1 game folder(s) as Den 360' '$WORK/out' && grep -qE '^\\|> Name +Den 360' '$WORK/out'"
	rungs start pick:"Game Share" pick:"Downloads to" real:300 screen a real:1500
	check "the download folder's page offers the game folders, saying which is chosen" bash -c "grep -qF 'Game Share > Downloads to' '$WORK/out' && grep -qE 'The first game folder' '$WORK/out' && grep -qF '$GS/elsewhere' '$WORK/out' && grep -qE '$GS/share +in use · not a game folder' '$WORK/out'"
	check "choosing one saves it and shares from it at once" bash -c "grep -qx 'gameshare_folder =' '$GS/lumen.ini' && grep -qF 'notify: Game Share downloads to the first game folder' '$WORK/out' && grep -qF 'gameshare: sharing 1 game folder(s) as Den 360; downloads to $GS/elsewhere' '$WORK/out'"
	gs_ini "$GS/elsewhere" on >"$GS/lumen.ini"
	gs_seed 30
	rungs --lua "lumen.after(4000, function() for _, g in ipairs(lumen.network()) do lumen.log('net', g.name, g.kind, g.size, g.consoles, tostring(g.gone)) end end)" real:4500
	check "lumen.network() lists them for plugins" bash -c "grep -qF 'net Big Game folder 24000000 1 false' '$WORK/out' && grep -qF 'net Small Game folder' '$WORK/out'"
	# A download started on On the network into a game folder: the games scanned again as it finishes, and it's on them.
	gs_ini "$GS/share" on >"$GS/lumen.ini"
	rungs real:300 rb until:"Big Game" down a real:300 a until:"Small Game downloaded" real:300 lb real:300 screen
	check "a finished download is scanned in at once, however it was started" bash -c "grep -qF 'library: rescanned after a download' '$WORK/out' && grep -qF 'notify: Small Game downloaded' '$WORK/out' && ! grep -qF 'Small Game downloaded: add' '$WORK/out'"
	check "and it's on the games" last_screen_has "Small Game"
	rm -rf "$GS/share/Small Game"
	gs_ini "$GS/elsewhere" on >"$GS/lumen.ini"

	rungs start pick:"Game Share" real:300 pick:"Games on the network" until:"Big Game" a a until:"Big Game downloaded" real:300
	check "a finished download is told, with where to add its folder when Lumen doesn't scan it" \
		has "notify: Big Game downloaded: add $GS/share in Menu > Games > Game folders to see it"
	check "and is the seed's game, byte for byte" cmp -s "$GS/seed/Big Game/default.xex" "$GS/share/Big Game/default.xex"

	gs_ini "$GS/share" on >"$GS/lumen.ini"
	rungs start pick:"Game Share" real:300 pick:"Games on the network" until:"Small Game" screen a a until:"Small Game downloaded" real:300 b b b b screen
	check "games this console has aren't offered" bash -c "! grep -qE 'Big Game +22.9 MB' '$WORK/out'"
	check "a download into a game folder is in the library at once" bash -c "grep -qF 'notify: Small Game downloaded' '$WORK/out' && grep -qF 'library: rescanned after a download' '$WORK/out'"
	check "and on the games" last_screen_has "Small Game"
	check "every file of it" bash -c "diff -r '$GS/seed/Small Game' '$GS/share/Small Game' >/dev/null"

	rungs start pick:"Game Share" real:300 pick:"My shared games" until:"Small Game" screen
	check "My shared games lists what this console shares" bash -c "grep -qE 'Small Game +2.9 MB · 2 files' '$WORK/out'"

	# An original Xbox game's package is shared as the files in it too: one game, in the list and in the scan's count.
	mkdir -p "$GS/share/4D530019/00005000" "$GS/disc"
	python3 "$(dirname "$0")/xbe/make_xbe.py" "$GS/disc/default.xbe" "Boxed Game" 4D530019 none >/dev/null
	python3 "$(dirname "$0")/make_svod.py" "$GS/share/4D530019/00005000/4D530019" 4D530019 "Boxed Game" "$GS/disc"
	rungs start pick:"Game Share" real:3000 pick:"My shared games" until:"Boxed Game" real:300 screen b pick:"Scan my shared games" until:"Sharing" real:300
	check "a package shared with original Xboxes too is listed once, saying so" bash -c "grep -qF 'sharing Boxed Game with original Xboxes too' '$WORK/out' && [ \$(grep -cE '^\|.*Boxed Game ' '$WORK/out') = 1 ] && grep -qE 'Boxed Game .* · 2 files · original Xbox too' '$WORK/out' && grep -qE 'Small Game +2.9 MB · 2 files *\|?\$' '$WORK/out'"
	# Beside Big Game and Small Game, downloaded above.
	check "and counted once" bash -c "[ -d '$GS/share/Big Game' ] && grep -qF 'notify: Sharing 3 games' '$WORK/out'"
	rm -rf "$GS/share/4D530019"

	# Every game folder is shared as the library finds it: the packages' folder too, each package by its header's name.
	gs_ini "$G" on >"$GS/lumen.ini"
	rungs start pick:"Game Share" real:300 pick:"My shared games" until:"Alpha Demand" screen
	check "every game folder is shared, each game by its name in the games list" bash -c "grep -qF 'gameshare: sharing 7 game(s) from 2 folder(s)' '$WORK/out' && grep -qE '^\|.*Alpha Demand ' '$WORK/out' && grep -qE '^\|.*Original Box ' '$WORK/out' && grep -qE '^\|.*Café Arcade ' '$WORK/out' && grep -qE '^\|.*Plain Xex ' '$WORK/out' && grep -qE '^\|.*Small Game ' '$WORK/out'"
	check "a two-disc game is one, both discs in its folder" bash -c "[ \$(grep -cE '^\|.*Two Discs ' '$WORK/out') = 1 ]"
	gs_ini "$GS/share" on >"$GS/lumen.ini"

	# Net Disc, while Lumen runs: the shared folder's ISOs to consoles' virtual disc drives, over NetISO's protocol.
	head -c 1048576 /dev/urandom >"$GS/share/Disc Game.iso"
	rungs --lua "lumen.after(3000, function() lumen.spawn(function()
	local socket = require('socket')
	local tcp = socket.tcp()
	tcp:settimeout(2)
	local ok = tcp:connect('127.0.0.1', 49898)
	local function ask(cmd, length) tcp:send('ISVR' .. string.pack('>I2I2I8I4', cmd, 0, 0, length)) end
	ask(0, 0)
	local pong = tcp:receive(8)
	ask(4, 64)
	local name = (tcp:receive(64) or ''):gsub('%z+$', '')
	lumen.log('netdisc', ok and 'connected', pong, name)
	tcp:close()
end) end)" real:6000
	check "Net Disc serves the shared folder's ISOs while Lumen runs" bash -c "grep -qF 'gameshare: net disc: serving 1 ISO(s) on tcp 49898' '$WORK/out' && grep -qF 'netdisc connected ISVRokOK Disc Game.iso' '$WORK/out'"
	rm -f "$GS/share/Disc Game.iso"

	# Covers between consoles: Lumen shares its covers folder, and another console (lgsd) without Alpha Demand's cover
	# asks Lumen for it while it's on the network.
	ls "$PKG/covers/58410001."* >/dev/null 2>&1 || { mkdir -p "$PKG/covers"; { printf '\xff\xd8\xff\xe0'; head -c 2000 /dev/urandom; } >"$PKG/covers/58410001.jpg"; }
	PKG_COVER=$(ls "$PKG/covers/58410001."* | head -1)
	mkdir -p "$WORK/taker/share" "$WORK/taker/covers"
	cp "$PKG/lumen.ini" "$WORK/pkg.ini"
	printf 'scan = %s\ngameshare = on\ngameshare_port = 49875\ngameshare_peer = 127.0.0.1:49870\ngameshare_broadcast = 127.0.0.1\ngameshare_netdisc = no\n' "$G" >"$PKG/lumen.ini"
	"$LGSD" --name taker --share "$WORK/taker/share" --covers "$WORK/taker/covers" --udp-port 49870 --tcp-port 49871 \
		--http-port 0 --netdisc-port 0 --peer 127.0.0.1:49875 --broadcast 127.0.0.1 >"$WORK/taker.log" 2>&1 &
	TAKER=$!
	LGS_PIDS="$LGS_PIDS $TAKER"
	runpkg real:8000
	kill "$TAKER" 2>/dev/null
	cp "$WORK/pkg.ini" "$PKG/lumen.ini"
	check "another console takes a cover from Lumen's covers folder" bash -c "cmp -s '$PKG_COVER' '$WORK/taker/covers/$(basename "$PKG_COVER")' && grep -qF 'cover 58410001 from another console' '$WORK/taker.log'"

	# A game started during a download: refused once, as it stops the download, then started, the node stopped first.
	rm -rf "$GS/share/Big Game"
	gs_seed 120
	rungs --lua "lumen.spawn(function()
	for _ = 1, 100 do
		local seen = false
		for _, g in ipairs(lumen.network()) do
			if g.name == 'Big Game' then seen = true end
		end
		if seen then break end
		lumen.sleep(200)
	end
	local node = lumen.gameshare()
	local response = lumen.http(node.api .. '/api/download/start', { method = 'POST', body = 'id=$BIG' })
	lumen.log('start', response and response.status)
	lumen.sleep(500)
	local game = '$GS/share/Small Game/default.xex'
	lumen.log('first', lumen.launch(game))
	lumen.log('second', lumen.launch(game))
end)" real:30000
	check "a game started during a download asks to be started again" has "first nil a download is running. Start it again to pause it until you're back in Lumen"
	check "and is, the node stopped first" bash -c "grep -qF 'second true' '$WORK/out' && grep -n 'gameshare: stopped\|launched:' '$WORK/out' | head -1 | grep -q 'gameshare: stopped'"

	kill $LGS_PIDS 2>/dev/null
	LGS_PIDS=""
else
	echo "SKIP: Game Share's tests need lgsd, which the build makes"
fi

fi

if part ftp; then

# The FTP server (docs/FTP.md): off until the setting turns it on; then a client (tests/ftp_client.py, with ftplib) does what
# FTP clients do against Lumen's folder, as a PC's root; a login shows as a notification; the server stops before a game
# starts, and asks first while a transfer runs; and Menu > Settings has its address and login.
FT="$WORK/ftp"
mkdir -p "$FT/games/Game"
cp -r "$DIST/lib" "$DIST/ui" "$FT/"
touch "$FT/games/Game/default.xex"
printf 'scan = %s/games\n' "$FT" >"$FT/lumen.ini"
runft() { HOST_BASE="$FT" runlib_base "$@"; }
runft real:800
check "the FTP server is off until it's turned on" lacks "ftp: listening"

printf 'ftp = on\nftp_port = 49940\nftp_user = lumen\nftp_password = secret\n' >>"$FT/lumen.ini"
"$HOST" --base "$FT" real:26000 >"$WORK/ftp_server.out" 2>&1 &
FTP_PID=$!
sleep 2
python3 "$(dirname "$0")/ftp_client.py" 49940 "$FT" lumen secret >"$WORK/ftp_client.out" 2>&1
FTP_STATUS=$?
kill $FTP_PID 2>/dev/null
wait $FTP_PID 2>/dev/null
cat "$WORK/ftp_client.out"
check "the FTP client's checks all pass" test "$FTP_STATUS" = 0
check "the server says where it listens" bash -c "grep -qE 'ftp: listening on ftp://[0-9.]+:49940' '$WORK/ftp_server.out'"
check "a login is told, and wrong ones logged" bash -c "grep -qF 'ftp: 127.0.0.1 logged in' '$WORK/ftp_server.out' && grep -qF 'ftp: 127.0.0.1 gave a wrong login' '$WORK/ftp_server.out' && grep -qF 'notify: FTP: 127.0.0.1 logged in' '$WORK/ftp_server.out'"
check "each transfer is logged with its size" bash -c "grep -qE 'ftp: 127.0.0.1 (sent|received) /up load/big file.bin \\(3145851 bytes' '$WORK/ftp_server.out'"
check "no sanitizer complaints" bash -c "! grep -qE 'runtime error:|AddressSanitizer|LeakSanitizer' '$WORK/ftp_server.out'"

# A game started: the server stops first, as Game Share does.
runft --lua "lumen.after(1500, function() lumen.log('launch', lumen.launch('$FT/games/Game/default.xex')) end)" real:3000
check "starting a game stops the FTP server first" bash -c "grep -qE 'ftp: stopped in [0-9]+ ms' '$WORK/out' && grep -n 'ftp: stopped\|launched:' '$WORK/out' | head -1 | grep -q 'ftp: stopped'"

# A game started during a transfer asks first, and then ends it.
(sleep 1.5; python3 "$(dirname "$0")/ftp_slow.py" 49940 lumen secret 6 >"$WORK/ftp_slow.out" 2>&1) &
SLOW_PID=$!
runft --lua "lumen.after(2500, function() lumen.log('first', lumen.launch('$FT/games/Game/default.xex')) end)
lumen.after(3000, function() lumen.log('second', lumen.launch('$FT/games/Game/default.xex')) end)" real:5000
wait $SLOW_PID 2>/dev/null
check "a game started during a transfer asks to be started again" has "first nil a file is being copied over FTP. Start it again to stop the copy"
check "and is, the server stopped first" bash -c "grep -qF 'second true' '$WORK/out' && grep -n 'ftp: stopped\|launched:' '$WORK/out' | head -1 | grep -q 'ftp: stopped'"
check "which cuts the transfer" bash -c "grep -qx cut '$WORK/ftp_slow.out'"

# Menu > Settings: the setting, its address and login, kept in lumen.ini. (Port 21 is only for the superuser on a PC.)
printf 'scan = %s/games\nftp_port = 49941\n' "$FT" >"$FT/lumen.ini"
runft start pick:Settings screen
check "Settings has the FTP server, off" bash -c "grep -qE 'FTP server +Off' '$WORK/out' && ! grep -qF 'FTP address' '$WORK/out'"
runft start pick:Settings pick:"FTP server" real:800 screen pick:"FTP user" type:newuser real:300 pick:"FTP password" type:newpass real:800 screen
check "turning it on saves it, and starts the server" bash -c "grep -qx 'ftp = on' '$FT/lumen.ini' && grep -qE 'ftp: listening on ftp://[0-9.]+:49941' '$WORK/out'"
check "its address and login show on Settings" bash -c "grep -qE 'FTP server +On' '$WORK/out' && grep -qE 'FTP address +ftp://[0-9.]+:49941' '$WORK/out' && grep -qE 'FTP user +xbox' '$WORK/out' && grep -qE 'FTP password +xbox' '$WORK/out'"
check "a user and password typed are saved and shown" bash -c "grep -qx 'ftp_user = newuser' '$FT/lumen.ini' && grep -qx 'ftp_password = newpass' '$FT/lumen.ini' && grep -qE 'FTP user +newuser' '$WORK/out' && grep -qE 'FTP password +newpass' '$WORK/out'"
check "and the server starts again for them" bash -c "[ \$(grep -c 'ftp: listening' '$WORK/out') -ge 3 ]"
runft real:1500
check "the next start has it on, with the login" bash -c "grep -qE 'ftp: listening' '$WORK/out'"
runft start pick:Settings pick:"FTP user" type:"has space" screen
check "a login with a space is refused" has "notify: A login is 1 to 32 characters, with no spaces"

fi

if part music; then

# Music: albums from the music folder, each format decoded and played through lumen_host's sound, which goes to the
# file $LUMEN_AUDIO_OUT names, as 48 kHz stereo floats, at the pace it would play.
if command -v ffmpeg >/dev/null && ffmpeg -hide_banner -encoders 2>/dev/null | grep -q libvorbis; then
	MU="$WORK/music"
	ALBUM="$MU/music/Test Artist/First Album"
	mkdir -p "$ALBUM" "$MU/music/Other Band - Second" "$MU/music/Empty" "$MU/games/Game" "$MU/plugins"
	cp -r "$DIST/lib" "$DIST/ui" "$MU/"
	touch "$MU/games/Game/default.xex"
	tone() { ffmpeg -loglevel error -f lavfi -i "sine=frequency=$1:duration=2" "${@:2}"; }
	tone 440 -ar 44100 "$ALBUM/01 - Sine Wave.wav"
	tone 660 -ar 44100 -ac 2 "$ALBUM/02. Second Song.mp3"
	tone 880 -ar 48000 "$ALBUM/03 Third.flac"
	echo "not music" >"$ALBUM/04 - Broken.mp3"
	echo "a cover, not a track" >"$ALBUM/cover.jpg"
	tone 330 -ar 22050 -c:a libvorbis "$MU/music/Other Band - Second/Only Track.ogg"
	runmu() { rm -f "$MU/out.raw"; LUMEN_AUDIO_OUT="$MU/out.raw" HOST_BASE="$MU" runlib_base "$@"; }
	# The sound written: its length in seconds, and each second's pitch, from its zero crossings.
	pitches() {
		python3 - "$MU/out.raw" <<'PY'
import struct, sys
d = open(sys.argv[1], "rb").read()
n = len(d) // 8
f = struct.unpack("<%df" % (n * 2), d)
pitch = []
for s in range(0, n - 24000, 48000):
    left = f[2 * s:2 * (s + 48000):2]
    crossings = sum(1 for i in range(1, len(left)) if (left[i - 1] < 0) != (left[i] < 0))
    pitch.append(str(round(crossings / 2 / (len(left) / 48000) / 10) * 10))
print("%.1f" % (n / 48000), " ".join(pitch))
PY
	}
	pitches_are() { pitches | grep -qE "$1"; }

	runmu --size 640x480 back a a wait:300 pixel:461,446 pixel:555,446
	check "480p: Now Playing's footer has room for its last button, B" bash -c "grep -qx 'pixel 461,446 = FFDF5555' '$WORK/out' && grep -qx 'pixel 555,446 = FF0E1420' '$WORK/out'"

	runmu back screen a screen
	check "Back on the games lists the albums, by artist, with their tracks counted" bash -c "grep -qE '^\|> Second +Other Band · 1 track' '$WORK/out' && grep -qE '^\|  First Album +Test Artist · 4 tracks' '$WORK/out'"
	check "an artist named by the folder above, or before ' - '" bash -c "grep -qE 'Test Artist · 4' '$WORK/out' && grep -qE 'Other Band · 1' '$WORK/out'"
	check "a folder without music isn't an album" lacks "Empty"
	runmu back down a screen
	check "an album's page plays it, or shuffles it" bash -c "grep -qE '^\|> Play +Test Artist' '$WORK/out' && grep -qE '^\|  Shuffle' '$WORK/out'"
	check "tracks are named by their files, without numbers or extensions" bash -c "grep -qE '^\|  Sine Wave +1$' '$WORK/out' && grep -qE '^\|  Second Song +2$' '$WORK/out' && grep -qE '^\|  Third +3$' '$WORK/out'"

	runmu back down a a real:1200 screen real:6500 screen
	check "Play opens Now Playing, with the track, its time and the album" bash -c "grep -qE '^\|> Sine Wave +0:01 / 0:02' '$WORK/out' && grep -qE '^\|  Test Artist +First Album' '$WORK/out' && grep -qE '^\|  Track 1 of 4 +Playing' '$WORK/out'"
	check "WAV, MP3 and FLAC play in turn, at their pitches, made 48 kHz" pitches_are '^6\.0 440 440 660 660 880 880$'
	check "a file that isn't music is skipped, and said so" bash -c "grep -qF '04 - Broken.mp3: can'\''t be read as music' '$WORK/out' && grep -qF 'A track couldn'\''t play: can'\''t be read as music' '$WORK/out'"
	check "and after the last track the player stops" bash -c "grep -qE '^\|  4 tracks +Stopped' '$WORK/out'"

	runmu back a a real:1000
	check "Ogg Vorbis at 22 kHz plays too" pitches_are '^1\.[0-9] 330'

	runmu back down a a real:500 rb real:500 rb real:400 screen lb real:300 screen
	check "RB goes to the next track" bash -c "grep -qE '^\|> Third .*' '$WORK/out' && grep -qE 'Track 3 of 4' '$WORK/out'"
	check "LB, early in a track, to the one before" bash -c "grep -qE 'Track 2 of 4' '$WORK/out'"
	runmu back down a a real:500 a real:300 screen real:1000
	check "A pauses" bash -c "grep -qE 'Track 1 of 4 +Paused' '$WORK/out'"
	check "and the sound stops while it's paused" pitches_are '^0\.[4-9]'
	runmu back down a a real:300 right real:300 screen x real:200 screen y real:200 screen
	check "right moves on ten seconds, or to the track's end" bash -c "grep -qE 'Track 2 of 4|0:02 / 0:02' '$WORK/out'"
	check "X shuffles" has "· shuffle"
	check "Y stops" bash -c "grep -qE '^\|> Nothing playing' '$WORK/out'"
	runmu back down a a real:1000 b b screen
	check "B leaves Now Playing and the music plays on, shown on the Music page" bash -c "grep -qE '^\|  Now playing: Sine Wave +Playing' '$WORK/out'"
	check "with the album chosen still chosen" bash -c "grep -qE '^\|> First Album' '$WORK/out'"
	runmu --lua "lumen.after(1500, function() lumen.log('launch', lumen.launch('$MU/games/Game/default.xex')) end)" back down a a real:2000
	check "the music stops as a game starts" bash -c "grep -qF 'music: stopped, as a game starts' '$WORK/out' && grep -qF 'launched: $MU/games/Game/default.xex' '$WORK/out'"

	# Tags and pictures: albums named by their tracks' tags, tracks titled and put in order by them, a compilation's
	# artists; an album's picture from its folder, or out of its tracks' tags, beside its row and its page.
	MT="$WORK/tagged"
	mkdir -p "$MT/music/Tagged Folder" "$MT/music/Pics" "$MT/music/Folder Art" "$MT/plugins"
	cp -r "$DIST/lib" "$DIST/ui" "$MT/"
	tone 440 -metadata title="Zebra" -metadata artist="Guest" -metadata album="Real Album Name" \
		-metadata album_artist="Main Artist" -metadata track=2 "$MT/music/Tagged Folder/a.mp3"
	tone 550 -metadata title="Aardvark" -metadata artist="Main Artist" -metadata album="Real Album Name" \
		-metadata album_artist="Main Artist" -metadata track=1 "$MT/music/Tagged Folder/b.mp3"
	tone 660 -metadata title="Pictured" -metadata ARTIST="Pic Artist" -metadata ALBUM="With Art" "$MT/plain.flac"
	ffmpeg -loglevel error -i "$MT/plain.flac" -i "$(dirname "$0")/cover.png" -map 0 -map 1 -c copy \
		-disposition:v attached_pic "$MT/music/Pics/c.flac"
	rm "$MT/plain.flac"
	tone 330 "$MT/music/Folder Art/only.wav"
	cp "$(dirname "$0")/cover.png" "$MT/music/Folder Art/cover.png"
	runmt() { rm -f "$MT/out.raw"; LUMEN_AUDIO_OUT="$MT/out.raw" HOST_BASE="$MT" runlib_base "$@"; }
	runmt back real:800 pixel:1016,156 screen
	check "an album is named, and its artist, by its tracks' tags" bash -c "grep -qE '^\|  Real Album Name +Main Artist · 2 tracks' '$WORK/out' && grep -qE '^\|  With Art +Pic Artist · 1 track' '$WORK/out'"
	check "a picture in an album's folder shows beside its row" bash -c "grep -qE '^\|> Folder Art' '$WORK/out' && ! grep -qF 'pixel 1016,156 = FF0E1420' '$WORK/out'"
	runmt back down a real:300 screen
	check "its tracks are titled by their tags, in their tags' order" bash -c "grep -qF \"music: Real Album Name's 2 tracks' tags read\" '$WORK/out' && grep -A3 '^|  Shuffle' '$WORK/out' | head -2 | grep -qE '^\|  Aardvark +1$'"
	check "a track by another artist than the album's says so" bash -c "grep -qE '^\|  Zebra +Guest · 2$' '$WORK/out'"
	runmt back down a a real:800 screen
	check "Now Playing gives a track's title from its tags" bash -c "grep -qE '^\|> Aardvark +0:0' '$WORK/out' && grep -qE '^\|  Main Artist +Real Album Name' '$WORK/out'"
	runmt back down down a real:800 pixel:1016,156
	check "an album's page copies out the picture in its tracks' tags" bash -c "grep -qF \"music: With Art's picture, from c.flac's tags\" '$WORK/out' && ls '$MT/cache/music/'*.png >/dev/null"
	check "and shows it" bash -c "! grep -qF 'pixel 1016,156 = FF0E1420' '$WORK/out'"
	runmt back down down real:800 pixel:1016,156
	check "beside its row ever after" bash -c "! grep -qF 'pixel 1016,156 = FF0E1420' '$WORK/out'"
	check "with no RmlUi warnings" lacks "rml: warning"
	runmt --lua "local t = lumen.tags(lumen.join(lumen.base, 'music', 'Tagged Folder', 'a.mp3')) lumen.log('tags', t.title, t.artist, t.album, t.album_artist, t.track, tostring(t.picture))"
	check "lumen.tags gives plugins a file's tags" has "lua: tags Zebra Guest Real Album Name Main Artist 2 false"

	# The visualizer: paused, its sound is silence, so Tunnel's ring is round, a quarter of its height across, in a
	# colour with one channel full; black within it.
	runmu back down a a real:800 a real:300 pixel:806,371 pixel:640,368 down screen up up screen b pixel:806,371
	check "Now Playing shows the visualizer, Tunnel's ring drawn" bash -c "grep -qE '^pixel 806,371 = FF(FF....|..FF..|....FF)$' '$WORK/out'"
	check "over black" has "pixel 640,368 = FF000000"
	check "down and up change its preset, round the list" bash -c "grep -qE '^\|  Visualizer +Ripple' '$WORK/out' && grep -qE '^\|  Visualizer +Spectrum' '$WORK/out' && grep -qF 'music: visualizer Ripple' '$WORK/out'"
	check "and it's gone with Now Playing" has "pixel 806,371 = FF0E1420"

	# Music CDs: an image of one, $LUMEN_CD, in a drive that $LUMEN_DISC stands for: two audio tracks, 440 Hz for 2 s and
	# 660 Hz for 1 s, and a data track after them, which isn't music.
	CD="$MU/cd"
	mkdir -p "$CD" "$MU/drive"
	ffmpeg -loglevel error -f lavfi -i "sine=frequency=440:duration=2" -ac 2 -ar 44100 -f s16le "$CD/1.pcm"
	ffmpeg -loglevel error -f lavfi -i "sine=frequency=660:duration=1" -ac 2 -ar 44100 -f s16le "$CD/2.pcm"
	python3 - "$CD" <<'PY'
import os, sys
cd = sys.argv[1]
image, toc, at = b"", [], 0
for number in (1, 2):
    pcm = open(os.path.join(cd, "%d.pcm" % number), "rb").read()
    sectors = (len(pcm) + 2351) // 2352
    image += pcm.ljust(sectors * 2352, b"\0")
    toc.append("%d audio %d %d" % (number, at, sectors))
    at += sectors
toc.append("3 data %d 100" % at)
image += b"\0" * 2352 * 100
open(os.path.join(cd, "image.bin"), "wb").write(image)
open(os.path.join(cd, "toc.txt"), "w").write("\n".join(toc) + "\n")
PY
	runcd() { LUMEN_DISC="$MU/drive" LUMEN_CD="$CD" runmu "$@"; }
	runcd real:2500 back screen a screen
	check "a music CD in the drive is told" has "notify: Music CD: 2 tracks, in Music"
	check "and is an album, first in Music" bash -c "grep -qE '^\|> Music CD +2 tracks' '$WORK/out'"
	check "its tracks, with their lengths from its table of contents, the data track left out" bash -c "grep -qE '^\|  Track 1 +0:02' '$WORK/out' && grep -qE '^\|  Track 2 +0:01' '$WORK/out' && ! grep -qE 'Track 3' '$WORK/out'"
	runcd real:2500 back a a real:4000 screen
	check "a CD's tracks play in turn, at their pitches" pitches_are '^3\.0 440 440 660$'
	check "and Now Playing names them" bash -c "grep -qF 'music: playing cdda:1, 44100 Hz, 2 channels' '$WORK/out' && grep -qF 'music: playing cdda:2' '$WORK/out'"
	runcd --lua "lumen.after(3500, function() os.rename('$CD/toc.txt', '$CD/toc.out') end)" real:2500 back a a real:5000 screen
	mv "$CD/toc.out" "$CD/toc.txt" 2>/dev/null
	check "taken out while it plays, the music stops" bash -c "grep -qE '^\|  1 track|^\|  2 tracks +Stopped' '$WORK/out' && grep -qF 'notify: The disc in the drive isn'\''t a game' '$WORK/out'"
	runcd real:2500 screen a screen
	check "a music CD is first in the games, before the others" bash -c "grep -qE '^\|> Music CD +Music CD · 2 tracks' '$WORK/out' && grep -qE '^\|  Game' '$WORK/out'"
	check "and A on it opens its tracks" bash -c "grep -qE '^\|All games > Music CD' '$WORK/out' && grep -qE '^\|  Track 2 +0:01' '$WORK/out'"
	runcd --lua "lumen.after(3000, function() lumen.log('cd launch', lumen.launch('cdda:')) end)" real:3500
	check "it isn't started as a game" has "cd launch nil a music CD plays in Music, not as a game"
	printf 'games_view = covers\n' >"$MU/lumen.ini"
	runcd real:2500 wait:500 shot:"$WORK/cd_covers.png"
	check "as covers, it shows as a CD" has "ui: cover ui/images/music-cd.png: made from 300x420"
	rm -f "$MU/lumen.ini"
	runcd real:2500 start pick:System screen
	check "System says a music CD is in the drive" bash -c "grep -qE 'Disc drive +a music CD · 2 tracks' '$WORK/out'"

	printf 'music = %s\n' "$MU/music/Empty" >"$MU/lumen.ini"
	runmu back screen
	check "no albums says where they're looked for" bash -c "grep -qE '^\|> No albums yet +folders of MP3, FLAC, OGG or WAV files' '$WORK/out' && grep -qE 'Music folders +$MU/music/Empty' '$WORK/out'"
	rm -f "$MU/lumen.ini"
	# Music folders, last on the Music page: the folders albums are looked in, removed and added as Game folders are.
	runmu back up a screen down a screen pick:"Stop looking" real:300 screen a pick:"$MU" start a real:300 screen
	check "Music folders lists where albums are looked for, with their albums" bash -c "grep -qF 'Music > Music folders' '$WORK/out' && grep -qE '^\|  $MU/music +2 albums' '$WORK/out'"
	check "a folder removed is saved, and the albums looked for again" bash -c "grep -qF 'notify: No longer looking in $MU/music' '$WORK/out' && grep -qF 'music: 0 albums in 0 folders' '$WORK/out'"
	check "a folder added through the browser is saved, its albums found" bash -c "grep -qF 'notify: Added 1 folder' '$WORK/out' && grep -qxF 'music = $MU' '$MU/lumen.ini' && grep -qE '^\|  $MU +2 albums' '$WORK/out'"
	rm -f "$MU/lumen.ini"
else
	echo "SKIP: music's tests need ffmpeg, with libvorbis, to make their tracks"
fi

fi

if part pages; then

# Writing plugins: values a plugin saves (lumen.store), its own and lasting across starts; what it says of itself
# (lumen.about) on the Plugins page; json.encode and format; and reloading the plugins from the Plugins page. A folder
# of its own, so the main one's Settings stay as its tests count them.
PD="$WORK/plugdev"
mkdir -p "$PD/plugins/e_store" "$PD/plugins/f_other"
cp -r "$DIST/lib" "$PD/"
cat >"$PD/plugins/e_store/main.lua" <<'EOF'
lumen.about({ description = "Tests the store", version = "2.0", author = "The tests" })
local loads = lumen.store.get("loads", 0) + 1
lumen.store.set("loads", loads)
lumen.log("loads " .. loads)
lumen.store.set("table", { a = 1, list = { "x", "y" } })
local t = lumen.store.get("table")
lumen.log("table " .. t.a .. " " .. t.list[2])
lumen.store.set("gone", true)
lumen.store.remove("gone")
lumen.log("keys " .. table.concat(lumen.store.keys(), ","))
lumen.log("default " .. tostring(lumen.store.get("missing", "dflt")))
local ok, err = lumen.store.set("bad", function() end)
lumen.log("bad " .. tostring(ok) .. " " .. tostring(err))
lumen.log("json " .. require("json").encode({ b = { 1, 2 }, a = 'q"' }))
local format = require("format")
lumen.log("format " .. format.size(2048) .. " " .. format.count(2, "game") .. " " .. format.duration(125))
lumen.menu("Store test", function() lumen.page({ title = "Store page", items = { "x" } }) end)
local values = lumen.settings({
	{ key = "units", label = "Units", choices = { "Metric", "Imperial" } },
	{ key = "clock", label = "Show the clock", default = true },
	{ key = "server", label = "Server", default = "", max = 32 },
}, function(key, value) lumen.log("changed " .. key .. " " .. tostring(value)) end)
lumen.log("settings " .. values.units .. " " .. tostring(values.clock) .. " [" .. values.server .. "]")
local ok, err = pcall(lumen.settings, { { key = "bad" , choices = {} } })
lumen.log("bad settings " .. tostring(ok) .. " " .. tostring(err):match("isn't%)") )
EOF
cat >"$PD/plugins/f_other/main.lua" <<'EOF'
lumen.log("other " .. tostring(lumen.store.get("loads", "none")))
EOF
runpd() { HOST_BASE="$PD" runlib_base "$@"; }
runpd screen
check "lumen.store saves a plugin's values" bash -c "grep -qF '[e_store] loads 1' '$WORK/out' && grep -qF '[e_store] table 1 y' '$WORK/out' && grep -qF '[e_store] keys loads,table' '$WORK/out'"
check "lumen.store.get gives the default for a key that isn't saved" has "[e_store] default dflt"
check "lumen.store.set says why for a value JSON can't hold" has "[e_store] bad nil a function can't be written as JSON"
check "a plugin doesn't see another's saved values" has "[f_other] other none"
check "json.encode writes JSON, keys sorted" has '[e_store] json {"a":"q\"","b":[1,2]}'
check "format gives sizes, counts and durations" has "[e_store] format 2.0 KB 2 games 2m 5s"
runpd start pick:Plugins pick:"Manage plugins" screen pick:e_store screen
check "they last across starts" has "[e_store] loads 2"
check "the Plugins page has Reload plugins, then each plugin with its version" bash -c "grep -qE '^\|> Reload plugins +2 plugins' '$WORK/out' && grep -qE '^\|  e_store +2.0 · loaded' '$WORK/out'"
check "A on a plugin shows what lumen.about says of it" bash -c "grep -qF '|All games > Menu > Plugins > Manage plugins > e_store' '$WORK/out' && grep -qF 'Tests the store' '$WORK/out' && grep -qE 'By +The tests' '$WORK/out' && grep -qE 'Version +2.0' '$WORK/out'"
# Settings a plugin declares: a page Lumen makes, from the plugin's page, each kept with lumen.store.
check "lumen.settings gives each setting's default until one is chosen" has "[e_store] settings Metric true []"
check "a setting without choices, a switch or text is refused" has "[e_store] bad settings false isn't)"
runpd start pick:Plugins pick:"Manage plugins" pick:e_store screen a screen a down a down a type:example.org real:300 screen
check "a plugin with settings has Settings on its page" bash -c "grep -qE '^\|> Settings' '$WORK/out'"
check "which opens its settings, with their values" bash -c "grep -qF 'e_store > Settings' '$WORK/out' && grep -qE '^\|> Units +Metric' '$WORK/out' && grep -qE 'Show the clock +On' '$WORK/out' && grep -qE 'Server +not set' '$WORK/out'"
check "A goes through choices, turns switches over and asks for text, telling the plugin" bash -c "grep -qF '[e_store] changed units Imperial' '$WORK/out' && grep -qF '[e_store] changed clock false' '$WORK/out' && grep -qF '[e_store] changed server example.org' '$WORK/out'"
check "and the page shows them" bash -c "grep -qE 'Units +Imperial' '$WORK/out' && grep -qE 'Show the clock +Off' '$WORK/out' && grep -qE '^\|> Server +example.org' '$WORK/out'"
runpd screen
check "they last across starts" has "[e_store] settings Imperial false [example.org]"
runpd start pick:Plugins pick:"Manage plugins" pick:f_other screen
check "a plugin without settings has none on its page" bash -c "grep -qF 'Manage plugins > f_other' '$WORK/out' && ! grep -qE '^\|. Settings' '$WORK/out'"
runpd start pick:Plugins pick:"Manage plugins" pick:"Reload plugins" screen
check "Reload plugins loads them again from their files, and says so" bash -c "grep -qF 'plugins: reloading' '$WORK/out' && grep -qF '[e_store] loads 7' '$WORK/out' && grep -qF 'notify: Plugins reloaded: 2' '$WORK/out'"
check "the Plugins page is filled again after, without RmlUi's complaints" bash -c "grep -qE '^\|> Reload plugins +2 plugins' '$WORK/out' && ! grep -qE 'rml: (warning|error)' '$WORK/out'"

# The photo viewer (docs/PHOTOS.md): Menu > Photos lists the pictures in the photo folders; A opens one full screen, turned
# upright by its EXIF orientation, with a caption; left and right change picture; A on a picture in Files opens it too.
# The pictures are made by tests/photo_make.py, which needs Pillow.
if python3 -c "import PIL" 2>/dev/null; then
PH="$WORK/photos_base"
PHP="$WORK/photo_pics"
python3 "$(dirname "$0")/photo_make.py" "$PHP" >"$WORK/photo_make.out" 2>&1
check "the test pictures are made, each EXIF orientation right by Pillow's own turn" bash -c "grep -qx ok '$WORK/photo_make.out'"
mkdir -p "$PH/photos/Turned" "$PH/photos/Sizes" "$PH/photos/Natural"
cp -r "$DIST/lib" "$DIST/ui" "$PH/"
cp "$PHP"/o?.jpg "$PH/photos/Turned/"
cp "$PHP"/big.jpg "$PHP"/huge.jpg "$PHP"/empty.jpg "$PHP"/broken.jpg "$PHP"/text.png "$PH/photos/Sizes/"
cp "$PHP/o1.jpg" "$PH/photos/Sizes/ok.jpg"
cp "$PHP/thumb.jpg" "$PH/photos/Sizes/thumb.jpg"
cp "$PHP/pic.webp" "$PHP/pic.gif" "$PH/photos/Sizes/"
cp "$PHP/anim.gif" "$PHP/anim.png" "$PHP/anim.webp" "$PH/photos/Sizes/"
for name in img_2 IMG_10 img_9; do cp "$PHP/o1.jpg" "$PH/photos/Natural/$name.jpg"; done
echo "not a picture's name" >"$PH/photos/Natural/notes.txt"
runph() { HOST_BASE="$PH" runlib_base "$@"; }
# The names of the rows on the last screen printed, in order.
list_names() { grep -E '^\|[> ] ' "$WORK/out" | sed 's/^|[> ] //' | awk '{print $1}' | tr '\n' ' '; }
# The red of the nth "pixel" line.
pixel_red() { local v; v=$(grep '^pixel' "$WORK/out" | sed -n "${1}p" | sed 's/.*= //'); echo $((16#${v:2:2})); }

runph start pick:Photos screen
check "Photos lists the pictures in the photo folders, by folder and in order as people count" test "$(list_names)" = "img_2.jpg img_9.jpg IMG_10.jpg anim.gif anim.png anim.webp big.jpg broken.jpg empty.jpg huge.jpg ok.jpg pic.gif pic.webp text.png thumb.jpg o1.jpg o2.jpg o3.jpg o4.jpg o5.jpg o6.jpg o7.jpg o8.jpg "
check "a file that isn't a picture isn't listed, and each row says its folder and size" bash -c "! grep -qF notes.txt '$WORK/out' && grep -qE '^\\|> img_2.jpg +Natural · [0-9]+ KB' '$WORK/out'"

# Each of EXIF's eight orientations is turned upright: red, green, blue and yellow where the base picture has them.
steps=""
for n in 1 2 3 4 5 6 7 8; do
	steps="$steps pick:o$n.jpg real:700 pixel:400,150 pixel:880,150 pixel:400,440 pixel:880,440 b"
done
runph start pick:Photos $steps
check "every EXIF orientation is turned upright" bash -c "python3 '$(dirname "$0")/photo_pixels.py' '$WORK/out' 8 | grep -qx 'ok 8'"
check "the log says how each was made" bash -c "grep -qE 'o6.jpg: 800x600 shown at 800x600, orientation 6 \\(decoded at 600x800; read' '$WORK/out'"
check "and the viewer leaves nothing behind" has "left over: 0 geometries, 0 textures"

# The caption: shown after a change, put away by A and brought back by A, and gone by itself after a few seconds.
runph start pick:Photos pick:o1.jpg real:700 pixel:880,700 a wait:600 pixel:880,700 a wait:600 pixel:880,700 wait:6000 pixel:880,700
check "the caption shows over the bottom of the picture" test "$(pixel_red 1)" -lt 200
check "A puts it away" test "$(pixel_red 2)" -gt 240
check "A brings it back" test "$(pixel_red 3)" -lt 200
check "and it goes by itself after five seconds" test "$(pixel_red 4)" -gt 240

# Left and right: the next and the one before, round at the ends.
runph start pick:Photos pick:img_2.jpg right right left left left real:300
check "right is the next picture, and the log says which" bash -c "grep -qE 'img_9.jpg, 2 of 23' '$WORK/out' && grep -qE 'IMG_10.jpg, 3 of 23' '$WORK/out'"
check "left goes back, and from the first round to the last" bash -c "grep -qE 'img_2.jpg, 1 of 23' '$WORK/out' && grep -qE 'o8.jpg, 23 of 23' '$WORK/out'"
runph start pick:Photos pick:img_2.jpg lb rb rb real:300
check "LB and RB change picture too" bash -c "grep -qE 'o8.jpg, 23 of 23' '$WORK/out' && grep -qE 'img_2.jpg, 1 of 23' '$WORK/out' && grep -qE 'img_9.jpg, 2 of 23' '$WORK/out'"

# Pictures already made are kept, so going back and forth over a few makes none again; two threads make the next ones.
runph start pick:Photos pick:o1.jpg pixel:1,1 real:1500 right pixel:1,1 real:200 right pixel:1,1 real:200 left pixel:1,1 real:200 left pixel:1,1 real:200 left pixel:1,1 real:200 right pixel:1,1 real:200
check "going back and forth makes each picture once" bash -c "[ \"\$(grep -c 'o[1-8].jpg: .*shown at' '$WORK/out')\" -ge 8 ] && [ \"\$(grep -c 'o2.jpg: .*shown at' '$WORK/out')\" = 1 ] && [ \"\$(grep -c 'o1.jpg: .*shown at' '$WORK/out')\" = 1 ] && [ \"\$(grep -c 'o8.jpg: .*shown at' '$WORK/out')\" = 1 ]"
runph start pick:Photos pick:o1.jpg pixel:1,1 real:1200 pixel:400,150 b pick:o1.jpg pixel:1,1 real:1200 pixel:1,1
check "leaving the viewer lets them go, so opening one again makes it again" bash -c "[ \"\$(grep -c 'o1.jpg: .*shown at' '$WORK/out')\" = 2 ]"

# A on a picture in Files opens the viewer on the pictures beside it.
runph start pick:Files pick:"$PH" pick:photos pick:Turned pick:o3.jpg real:700 screen
check "A on a picture in Files opens it, among those in its folder" has "o3.jpg, 3 of 8"
runph start pick:Files pick:"$PH" pick:photos pick:Natural pick:img_9.jpg real:500
check "and only those that are pictures" has "img_9.jpg, 2 of 3"

# WebP and GIF: the four colours, and what each says in the log.
runph start pick:Photos pick:pic.webp pixel:1,1 real:800 pixel:400,150 pixel:880,150 pixel:400,440 pixel:880,440 b pick:pic.gif pixel:1,1 real:800 pixel:400,150 pixel:880,150 pixel:400,440 pixel:880,440
check "a WebP and a GIF are shown, each with the four colours in place" bash -c "grep -qE 'pic.webp: 800x600 shown at 800x600' '$WORK/out' && grep -qE 'pic.gif: 400x300 shown at 400x300' '$WORK/out' && python3 '$(dirname "$0")/photo_pixels.py' '$WORK/out' 2 | grep -qx 'ok 2'"

# Animated GIF, APNG and WebP: each frame in turn, for its time, round and round (the frames are 480 ms, the steps a whole number
# of 16 ms frames of it, so each sample is one frame on from the last): red, red with a green square, blue.
for name in anim.gif anim.png anim.webp; do
	runph start pick:Photos pick:$name pixel:1,1 real:1500 wait:480 pixel:460,300 wait:480 pixel:460,300 wait:480 pixel:460,300
	check "$name shows its frames in turn" bash -c "grep -qE '$name: 400x300 animation of 3 frames' '$WORK/out' && [ \"\$(grep '^pixel 460' '$WORK/out' | sed 's/.*= //' | sort -u | tr '\\n' ' ')\" = 'FF0000FF FF00FF00 FFFF0000 ' ] || [ \"\$(grep '^pixel 460' '$WORK/out' | sed 's/.*= //' | sort -u | tr '\\n' ' ')\" = 'FF0000FF FF00FF01 FFFF0100 ' ]"
done
check "a still GIF is one frame, as before" bash -c "! grep -q 'pic.gif: .*animation' '$WORK/out'"

# The slideshow: Y starts it, a picture each interval (5 s unless set) crossfaded in over the last, X changes the interval,
# B stops it. Red, green and blue pictures, outside the photo folders, opened from Files. Colours as "pixel" prints them: AARRGGBB.
mkdir -p "$PH/show"
cp "$PHP"/s?.png "$PH/show/"
chan() { local v; v=$(grep '^pixel 640' "$WORK/out" | sed -n "${1}p" | sed 's/.*= //'); case $2 in r) echo $((16#${v:2:2}));; g) echo $((16#${v:4:2}));; b) echo $((16#${v:6:2}));; esac; }
runph start pick:Files pick:"$PH" pick:show pick:s1.png real:700 pixel:1,1 y pixel:1,1 wait:5000 pixel:1,1 wait:300 pixel:640,300 wait:700 pixel:640,300 wait:4250 pixel:640,300 wait:1150 pixel:640,300 pixel:100,300
check "Y starts a slideshow, and the log says so" bash -c "grep -qF 'photos: slideshow on, 5 s a picture' '$WORK/out' && grep -qE 's2.png, 2 of 3' '$WORK/out' && grep -qE 's3.png, 3 of 3' '$WORK/out'"
check "the next picture fades in over the last: partway, both colours show" bash -c "[ $(chan 1 r) -gt 40 ] && [ $(chan 1 r) -lt 215 ] && [ $(chan 1 g) -gt 40 ] && [ $(chan 1 g) -lt 215 ]"
check "and when it's done, only the new one shows" bash -c "[ $(chan 2 g) -gt 235 ] && [ $(chan 2 r) -lt 20 ] && [ $(chan 2 b) -lt 20 ]"
check "the one after fades from green to blue, and ends blue" bash -c "[ $(chan 3 g) -gt 40 ] && [ $(chan 3 b) -gt 40 ] && [ $(chan 4 b) -gt 235 ] && [ $(chan 4 g) -lt 20 ]"
check "a narrower picture leaves nothing of the one before it beside it when done" bash -c "g=\$(grep '^pixel 100' '$WORK/out' | tail -1 | sed 's/.*= //'); [ \$((16#\${g:4:2})) -lt 20 ]"
check "the slideshow leaves nothing behind" bash -c "! grep -qE 'runtime error:|AddressSanitizer|LeakSanitizer' '$WORK/out'"
runph start pick:Files pick:"$PH" pick:show pick:s1.png real:700 pixel:1,1 y pixel:1,1 wait:16000 pixel:1,1
check "a slideshow goes round at the end" has "s1.png, 1 of 3"
runph start pick:Files pick:"$PH" pick:show pick:s1.png real:700 pixel:1,1 x pixel:1,1 y pixel:1,1 wait:7000 pixel:1,1 b pixel:1,1 wait:12000 pixel:1,1 screen
check "X changes the interval, 10 s, and says so" has "Slideshow: 10 s a picture"
check "the interval is saved in lumen.ini" bash -c "grep -qx 'photo_interval = 10' '$PH/lumen.ini'"
check "at 10 s a picture hasn't changed by 7, and B then stops it, for good" bash -c "grep -qF 'photos: slideshow off' '$WORK/out' && ! grep -qE 's[23].png, [23] of 3' '$WORK/out'"
rm -f "$PH/lumen.ini"

# A picture with a preview in its EXIF shows it at once, until the picture itself is made.
runph start pick:Photos pick:thumb.jpg pixel:1,1 real:1500 pixel:1,1
check "a JPEG's EXIF preview is made first, then the picture" bash -c "grep -qE 'thumb.jpg: preview 80x60 from its EXIF' '$WORK/out' && grep -qE 'thumb.jpg: 800x600 shown at 800x600' '$WORK/out'"
check "and a picture without one makes none" bash -c "! grep -q 'o1.jpg: preview' '$WORK/out'"

# Big pictures, and ones it can't show.
runph start pick:Photos pick:big.jpg real:6000 pixel:400,150 pixel:880,150 pixel:400,440 pixel:880,440
check "a 24 megapixel picture is made to fit, its shape kept, decoded at half size as that's still bigger than shown" bash -c "grep -qE 'big.jpg: 6000x4000 shown at 1620x1080, orientation 1 \\(decoded at 3000x2000' '$WORK/out' && python3 '$(dirname "$0")/photo_pixels.py' '$WORK/out' 1 | grep -qx 'ok 1'"
runph start pick:Photos pick:huge.jpg real:2500 pixel:1,1
check "one over 40 megapixels says it's too big" has "huge.jpg: can't show it: 8000x6000 is bigger than it can show"
runph start pick:Photos pick:empty.jpg real:1500 pixel:1,1
check "an empty file says it can't be read" has "empty.jpg: can't read the file"
runph start pick:Photos pick:broken.jpg real:1500 pixel:1,1 b pick:text.png real:1500 pixel:1,1
check "a broken JPEG and a file that isn't a picture are said not to be shown" bash -c "grep -qF 'broken.jpg: can'\\''t show it' '$WORK/out' && grep -qF 'text.png: can'\\''t show it' '$WORK/out'"
check "none of those fail the sanitizers" bash -c "! grep -qE 'runtime error:|AddressSanitizer|LeakSanitizer' '$WORK/out'"

# What plugins can read: lumen.exif.
runph --lua "local e = lumen.exif('$PH/photos/Turned/o6.jpg') lumen.log('exif', e.orientation, e.taken, e.make, e.model)
lumen.log('none', tostring((lumen.exif('$PH/photos/Sizes/text.png'))))"
check "lumen.exif gives a JPEG's orientation, date and camera, and nil for a file without" bash -c "grep -qF 'exif 6 2026-12-10 21:35:06 TestCam Model 9' '$WORK/out' && grep -qF 'none nil' '$WORK/out'"

# With none in the photo folders, the page says where they go.
printf 'photos = %s/nothing here\n' "$PH" >"$PH/lumen.ini"
runph start pick:Photos screen
check "with no pictures, the page says where to put them" has "No pictures: JPEG, PNG, GIF, WebP, BMP and TGA files go in $PH/nothing here"
rm -f "$PH/lumen.ini"
else
	echo "SKIP: the photo viewer's tests need Pillow (python3 -m pip install pillow) to make their pictures"
fi

# The triggers scroll by how far down they are (lt:<n> and rt:<n>, of 255, held until said otherwise): a light tap is one
# item, held a little longer goes on, slowly when it's light and quickly when it's far down.
TR="$WORK/triggers"
mkdir -p "$TR/plugins/long"
cp -r "$DIST/lib" "$DIST/ui" "$TR/"
cat >"$TR/plugins/long/main.lua" <<'EOF'
lumen.menu("Long", function()
	local items = {}
	for i = 1, 100 do
		items[i] = "Item " .. i
	end
	lumen.page({ title = "Long", items = items })
end)
EOF
# A page's text for when it has no items can run to a sentence or two, a plugin's included.
HOST_BASE="$TR" runlib_base --lua "lumen.page({ title = 'Empty', items = {}, empty = string.rep('word ', 40) .. 'the end.' })" screen
check "a page's empty text isn't cut short" has "word word word word the end."
runtr() { HOST_BASE="$TR" runlib_base start pick:Plugins pick:Long "$@"; }
# The item selected when the last screen was printed.
item_at() { grep -oE '^\|> Item [0-9]+' "$WORK/out" | tail -1 | grep -oE '[0-9]+$'; }
item_between() { local n; n=$(item_at); [ -n "$n" ] && [ "$n" -ge "$1" ] && [ "$n" -le "$2" ]; }
runtr rt:60 wait:100 rt:0 wait:100 screen
check "a light tap on RT moves one item" bash -c "grep -qE '^\\|> Item 2 *\$' '$WORK/out'"
runtr rt:20 wait:500 rt:0 screen
check "a trigger barely touched does nothing" bash -c "grep -qE '^\\|> Item 1 *\$' '$WORK/out'"
runtr rt:60 wait:300 rt:0 screen
check "and held under a third of a second, it's still one item" bash -c "grep -qE '^\\|> Item 2 *\$' '$WORK/out'"
runtr rt:60 wait:1350 rt:0 screen
check "held lightly for a second it goes on slowly" item_between 4 12
runtr rt:140 wait:1350 rt:0 screen
check "halfway down it goes faster" item_between 18 34
runtr rt:255 wait:1350 rt:0 screen
check "all the way down it goes fastest" item_between 70 100
runtr rt:255 wait:3000 rt:0 screen lt:60 wait:100 lt:0 screen
check "it stops at the end of the list, and doesn't go round" bash -c "grep -qE '^\\|> Item 100 *\$' '$WORK/out'"
check "LT then moves up one for a tap" bash -c "[ \$(grep -cE '^\\|> Item 99 *\$' '$WORK/out') = 1 ]"
runtr rt:255 wait:3000 rt:0 lt:255 wait:3500 lt:0 screen
check "LT held all the way down goes back to the first item and stops" bash -c "grep -qE '^\\|> Item 1 *\$' '$WORK/out'"
runtr rt:200 wait:400 rt:100 wait:200 rt:0 screen
check "easing off a trigger slows it, without letting go" bash -c "grep -qE '^\\|> Item [0-9]+ *\$' '$WORK/out'"

# Pictures on a plugin's page: beside the list, the selected item's image, else the page's; none on a page without.
PIC="$WORK/pictures"
mkdir -p "$PIC/plugins/pics"
cp -r "$DIST/lib" "$DIST/ui" "$PIC/"
python3 -c "
import struct, sys, zlib
def png(path, rgb):
    raw = b''.join(b'\x00' + bytes(rgb) * 64 for _ in range(64))
    chunk = lambda t, d: struct.pack('>I', len(d)) + t + d + struct.pack('>I', zlib.crc32(t + d) & 0xffffffff)
    open(path, 'wb').write(b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', 64, 64, 8, 2, 0, 0, 0)) +
        chunk(b'IDAT', zlib.compress(raw)) + chunk(b'IEND', b''))
png(sys.argv[1] + '/blue.png', (0, 0, 255))
png(sys.argv[1] + '/red.png', (255, 0, 0))
" "$PIC/plugins/pics"
cat >"$PIC/plugins/pics/main.lua" <<'EOF'
lumen.menu("Pictures", function()
	lumen.page({ title = "Pictures", image = "blue.png", items = {
		{ label = "The page's", detail = "none of its own" },
		{ label = "Its own", image = "red.png" },
		{ label = "Taken away", action = function(item, page) page:set_image(nil) end },
	} })
end)
lumen.menu("Plain", function() lumen.page({ title = "Plain", items = { "x" } }) end)
EOF
HOST_BASE="$PIC" runlib_base start pick:Plugins pick:Pictures real:800 pixel:1016,170 down real:800 pixel:1016,170 down a real:500 pixel:1016,170 b down a real:500 pixel:1016,170 real:300 screen
check "a page's picture shows beside its list" has "pixel 1016,170 = FF0000FF"
check "the selected item's own picture in its place" has "pixel 1016,170 = FFFF0000"
check "page:set_image(nil) takes the page's away, and a page without shows none" bash -c "[ \$(grep -c 'pixel 1016,170 = FF0E1420' '$WORK/out') = 2 ]"
check "without RmlUi's complaints" lacks "rml: warning"
check "each made once, on the picture cache's thread" bash -c "[ \$(ls '$PIC/cache/pictures' | grep -c '\.lmc\$') = 2 ]"

# The walkthrough's plugin (examples/plugins/random_game, docs/PLUGINS.md), as a user would install it: it picks a
# game, A on "Start it" starts it, and the kind it was limited to lasts across starts.
RG="$WORK/random_game"
mkdir -p "$RG/games/alpha" "$RG/games/beta" "$RG/games/gamma" "$RG/plugins"
touch "$RG/games/alpha/default.xex" "$RG/games/beta/default.xex" "$RG/games/gamma/default.xex"
cp -r "$DIST/lib" "$RG/"
cp -r "$(dirname "$0")/../examples/plugins/random_game" "$RG/plugins/"
printf 'scan = %s/games\n' "$RG" >"$RG/lumen.ini"
# lumen.ask: a line of text from the keyboard, in a task, from a plugin of its own beside random_game.
mkdir -p "$RG/plugins/z_ask"
printf '%s\n' 'lumen.menu("Ask me", function()' '  lumen.spawn(function()' \
	'    local text, err = lumen.ask("Your name?", "Ben")' '    lumen.notify("answer " .. tostring(text))' \
	'  end)' 'end)' >"$RG/plugins/z_ask/main.lua"
runrg() { HOST_BASE="$RG" runlib_base "$@"; }
runrg start pick:Plugins pick:"Ask me" type:Lumen screen
check "lumen.ask gives the text typed" has "notify: answer Lumen"
runrg start pick:Plugins pick:"Ask me" type-cancel screen
check "and nil when it's cancelled" has "notify: answer nil"
runrg start pick:Plugins pick:"Random game" screen
check "the example plugin loads and opens its page" bash -c "grep -qF 'plugin random_game: loaded' '$WORK/out' && grep -qF '|All games > Menu > Plugins > Random game' '$WORK/out' && grep -qE 'Pick another +3 games' '$WORK/out' && grep -qE 'Kind +Any kind' '$WORK/out'"
check "it picks one of the games" bash -c "grep -qE '^\|> (alpha|beta|gamma) ' '$WORK/out'"
runrg start pick:Plugins pick:"Random game" down down down a screen
check "A on Kind goes to the next kind, and there's no game of it" bash -c "grep -qE 'Kind +Games on Demand' '$WORK/out' && grep -qE 'Pick another +0 games' '$WORK/out'"
runrg start pick:Plugins pick:"Random game" screen
check "the kind lasts across starts" has "Games on Demand"
# From Games on Demand, A on Kind three times reaches Folder games, these games' kind: the pick and "Start it" come
# back, the selection on "Start it".
runrg start pick:Plugins pick:"Random game" down a a a a
check "Start it starts the game picked" bash -c "grep -qE 'launched: $RG/games/(alpha|beta|gamma)/default.xex' '$WORK/out'"
runrg y down down down a screen
check "its action on a game's page picks another game of that kind" bash -c "grep -qE '^\|All games > (alpha|beta|gamma) > Like (alpha|beta|gamma)' '$WORK/out' && grep -qE '^\|  Start it' '$WORK/out'"

# The cookbook's recipes (docs/PLUGIN_COOKBOOK.md) as plugins, each from the docs as they stand: every one loads, so
# the docs can't fall behind the API unnoticed. Their pages and the network are tried by hand (the docs say so).
CB="$WORK/cookbook"
python3 - "$(dirname "$0")/../docs/PLUGIN_COOKBOOK.md" "$CB" <<'PY'
import os, re, sys
text = open(sys.argv[1]).read()
out = sys.argv[2]
n = 0
for block in re.findall(r"```lua\n(.*?)```", text, re.S):
    if block.startswith("-- plugins\\big_plugin\\util.lua"):
        open(os.path.join(out, "plugins", "r%02d" % n, "util.lua"), "w").write(block)
        continue
    n += 1
    os.makedirs(os.path.join(out, "plugins", "r%02d" % n))
    open(os.path.join(out, "plugins", "r%02d" % n, "main.lua"), "w").write(block)
print(n)
PY
cp -r "$DIST/lib" "$CB/"
printf 'online = no\n' >"$CB/lumen.ini"
HOST_BASE="$CB" runlib_base wait:100
check "every recipe in the cookbook loads as a plugin" bash -c "[ \$(grep -c 'plugin r[0-9]*: loaded' '$WORK/out') -eq \$(ls -d '$CB'/plugins/r* | wc -l) ] && ! grep -qE 'plugin r[0-9]*: error' '$WORK/out'"

# LuaSocket, through the bundled netcheck plugin: nothing at start-up, its checks when Network check (on Menu > System)
# is opened.
mkdir -p "$WORK/base/plugins/netcheck"
cp "$DIST/plugins/netcheck/main.lua" "$WORK/base/plugins/netcheck/"
run wait:1000
check "netcheck runs nothing at start-up" lacks "PASS: LuaSocket"
run start pick:System pick:"Network check" wait:3000 screen
check "opening Network check, on System, runs the checks" bash -c "grep -qx '|All games > Menu > System > Network check' '$WORK/out'"
check "LuaSocket loads" has "PASS: LuaSocket"
check "LuaSocket UDP broadcast" has "PASS: UDP broadcast send"
check "LuaSocket TCP loopback round trip" has "PASS: TCP loopback round trip"

fi

if part clock; then
# The console's clock and the rest of its kernel (lumen.clock, set_time, set_time_zone, console, set_tray, power), on the
# console $LUMEN_CONSOLE makes up, its clock that many seconds off; then plugins/clock.
CLK="$WORK/clk"
mkdir -p "$CLK/plugins/t"
cp -r "$DIST/lib" "$DIST/ui" "$CLK/"
runclk() { HOST_BASE="$CLK" runlib_base "$@"; }
cat >"$CLK/plugins/t/main.lua" <<'LUA'
local function near(a, b) return math.abs(a - b) < 5 end
local c = lumen.clock()
lumen.log("fresh", near(c.time, os.time() + 1000), c.offset, c.can_set, c.zone.name, c.zone.summer_name)
local US = { offset = -480, name = "PST", summer_name = "PDT", summer_starts = { 3, 2, 0, 2 }, summer_ends = { 11, 1, 0, 2 } }
local SYDNEY = { offset = 600, name = "AEST", summer_name = "AEDT", summer_starts = { 10, 1, 0, 2 }, summer_ends = { 4, 1, 0, 3 } }
local function offsets(...)
	local out = {}
	for i, time in ipairs({ ... }) do
		assert(lumen.set_time(time))
		out[i] = lumen.clock().offset
	end
	return table.unpack(out)
end
assert(lumen.set_time_zone(US))
-- A minute either side of 2027-03-14 10:00 UTC and 2027-11-07 09:00 UTC.
lumen.log("pacific", offsets(1805018340, 1805018460, 1825577940, 1825578060))
assert(lumen.set_time_zone(SYDNEY))
-- 2027-04-03 16:00 UTC and 2027-10-02 16:00 UTC.
lumen.log("sydney", offsets(1806767940, 1806768060, 1822492740, 1822492860))
SYDNEY.summer_on = false
assert(lumen.set_time_zone(SYDNEY))
lumen.log("no summer", lumen.clock().offset, lumen.clock().zone.summer_on)
local function refused(what, fn, ...)
	local ok, err = pcall(fn, ...)
	lumen.log("refused", what, not ok, (tostring(err):gsub("\n.*", "")))
end
refused("offset", lumen.set_time_zone, { offset = 2000, name = "X" })
refused("name", lumen.set_time_zone, { offset = 0, name = "TOOLONG" })
refused("rule", lumen.set_time_zone, { offset = 0, name = "X", summer_name = "Y", summer_starts = { 13, 1, 0, 2 }, summer_ends = { 4, 1, 0, 3 } })
refused("half a rule", lumen.set_time_zone, { offset = 0, name = "X", summer_name = "Y", summer_starts = { 3, 1, 0, 2 } })
refused("time", lumen.set_time, 12345)
refused("power", lumen.power, "up")
lumen.log("after", lumen.clock().zone.name, lumen.clock().zone.offset)
local console = lumen.console()
lumen.log("console", console.language, console.region, console.tray, console.kernel ~= nil, console.memory_free < console.memory_total)
lumen.set_tray("open")
lumen.log("tray", lumen.console().tray)
lumen.on("clock", function() lumen.log("told") end)
lumen.set_time(1805018340)
lumen.menu("Turn off", function() lumen.power("off") end)
lumen.menu("Start again", function() lumen.power("restart") end)
LUA
export LUMEN_CONSOLE=1000
runclk start pick:Plugins pick:"Turn off"
check "lumen.clock gives the time and zone" has "[t] fresh true 0 true UTC nil"
check "summer time starts and ends on the minute" has "[t] pacific -480 -420 -420 -480"
check "and south of the equator" has "[t] sydney 660 600 600 660"
check "summer time can be off" has "[t] no summer 600 false"
check "a zone the console couldn't store is refused" bash -c "[ \$(grep -cE '\[t\] refused (offset|name|rule|half a rule) true' '$WORK/out') -eq 4 ]"
check "a time long past is refused, and an unknown power action" bash -c "[ \$(grep -cE '\[t\] refused (time|power) true' '$WORK/out') -eq 2 ]"
check "what's refused changes nothing" has "[t] after AEST 600"
check "lumen.console says what the console does" has "[t] console en Europe empty true true"
check "lumen.set_tray opens the tray" has "[t] tray open"
check "plugins hear that the clock was set" has "[t] told"
check "lumen.power turns the console off" bash -c "grep -qx 'turned off' '$WORK/out' && grep -qF 'power: turning the console off' '$WORK/out'"
runclk start pick:Plugins pick:"Start again"
check "or starts it again" bash -c "grep -qx 'restarted' '$WORK/out'"
unset LUMEN_CONSOLE
cat >"$CLK/plugins/t/main.lua" <<'LUA'
lumen.log("set", lumen.clock().can_set, lumen.set_time(1805018340))
lumen.log("zone", lumen.set_time_zone({ offset = 0, name = "UTC" }))
lumen.log("tray", lumen.console().tray, lumen.set_tray("open"))
lumen.log("power", lumen.power("off"))
LUA
runclk wait:100
check "a PC's own clock, tray and power are left alone" bash -c "grep -qF '[t] set false nil not on a PC' '$WORK/out' && grep -qF '[t] zone nil not on a PC' '$WORK/out' && grep -qF '[t] tray nil nil not on a PC' '$WORK/out' && grep -qF '[t] power nil not on a PC' '$WORK/out'"

# plugins/clock, asking tests/ntp_server.py. Its server setting is in lumen.db, set here by a plugin of its name.
rm -rf "$CLK/plugins/t"
ntp() { # its arguments; sets NTP to where it answers
	[ -n "$SERVER_PID" ] && kill "$SERVER_PID" 2>/dev/null
	rm -f "$WORK/ntp_port"
	python3 -I "$(dirname "$0")/ntp_server.py" "$WORK/ntp_port" "$@" &
	SERVER_PID=$!
	for _ in $(seq 50); do [ -s "$WORK/ntp_port" ] && break; sleep 0.1; done
	NTP="127.0.0.1:$(cat "$WORK/ntp_port")"
}
clock_settings() { # server, at_start
	mkdir -p "$CLK/plugins/clock"
	echo "lumen.store.set('server', '$1') lumen.store.set('at_start', $2)" >"$CLK/plugins/clock/main.lua"
	runclk wait:50
	cp "$DIST/plugins/clock/"*.lua "$CLK/plugins/clock/"
}
export LUMEN_CONSOLE=-86400
ntp
clock_settings "$NTP" true
runclk real:1500 screen
check "clock sets a clock a day slow by itself at start" bash -c "grep -qE '^clock set: [0-9]+, 0 s off' '$WORK/out' && grep -qF 'notify: Clock: it was 24 hours slow, now right' '$WORK/out'"
printf 'online = no\n' >"$CLK/lumen.ini"
runclk real:1000
check "not when Lumen isn't to go online by itself" lacks "clock set"
rm "$CLK/lumen.ini"
clock_settings "$NTP" false
runclk real:1000
check "nor when its own setting is No" lacks "clock set"
runclk start pick:System pick:Clock pick:"Set it from the internet" real:1000 screen
check "asked, it sets it and says so" bash -c "grep -qE '^clock set: [0-9]+, 0 s off' '$WORK/out' && grep -qE '^\|.*Set it from the internet +it was 24 hours slow, now right' '$WORK/out'"
runclk start pick:System pick:Clock pick:"Time zone" pick:"Pacific (US and Canada)" screen pick:"Summer time" screen
check "a zone is chosen from the list, with today's rules" has "zone set: PST -480, PDT +60 from 3/2/0/2 to 11/1/0/2, on"
check "the page names it" bash -c "grep -qE '^\|.*Time zone +Pacific \(US and Canada\) · UTC-8' '$WORK/out'"
check "and its summer time turns off" has "zone set: PST -480, PDT +60 from 3/2/0/2 to 11/1/0/2, off"
runclk start pick:System pick:Clock pick:"Set it by hand" type:"2027-07-04 12:30" real:200 screen
check "a time is typed" bash -c "grep -q '^clock set: 1814704200,' '$WORK/out' && grep -qE '^\|.*Time +12:30:0[0-9], Sunday 4 July 2027' '$WORK/out'"
runclk start pick:System pick:Clock pick:"Set it by hand" type:"2027-02-30 12:30" real:200
check "a day that isn't one is refused" bash -c "! grep -q '^clock set' '$WORK/out' && grep -qF \"that isn't a date and time\" '$WORK/out'"
LUMEN_CONSOLE_ZONE=no runclk start pick:System pick:Clock screen pick:"Time zone" screen
check "where only the time can be set, the zone is shown and not offered" bash -c "grep -qF 'Set it by hand' '$WORK/out' && ! grep -qF 'Summer time' '$WORK/out' && ! grep -qF 'Clock > Time zone' '$WORK/out'"
export LUMEN_CONSOLE=1
runclk start pick:System pick:Clock pick:"Set it from the internet" real:1000
check "a clock that's right is left as it is" bash -c "! grep -q '^clock set' '$WORK/out' && grep -qF 'Clock: it was right' '$WORK/out'"
export LUMEN_CONSOLE=-86400
ntp --bad stratum
clock_settings "$NTP" true
runclk real:1000
check "a server that doesn't know the time isn't believed" bash -c "! grep -q '^clock set' '$WORK/out' && grep -qF \"the server doesn't know the time\" '$WORK/out'"
ntp --bad cookie
clock_settings "$NTP" true
runclk real:4000
check "nor is an answer to something else" lacks "clock set"
ntp --off -999999999
clock_settings "$NTP" true
runclk real:1000
check "nor a time long past" bash -c "! grep -q '^clock set' '$WORK/out' && grep -qF \"the server's time is long past\" '$WORK/out'"
unset LUMEN_CONSOLE
runclk start pick:System pick:Clock screen
check "where the clock can't be set, the page only shows it" bash -c "grep -qE '^\|.*Setting them from Lumen +not on this system' '$WORK/out' && ! grep -qF 'Set it by hand' '$WORK/out'"
kill "$SERVER_PID" 2>/dev/null
SERVER_PID=""
fi

echo "checks: $failures failed"
[ "$failures" -eq 0 ]
