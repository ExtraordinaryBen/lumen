#!/usr/bin/env bash
# The RmlUi trial on a PC (lumen_trial_host): the page loads, the controller moves through it by RmlUi's spatial
# navigation, A and B do what they should, it draws, and it ends cleanly. Run by ctest, or:
#   tests/run_trial.sh <lumen_trial_host> <dist/Lumen>
set -uo pipefail
HOST=${1:?lumen_trial_host}
DIST=${2:?dist/Lumen}
WORK=$(mktemp -d)
trap 'rm -rf "$WORK"' EXIT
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
# The focus lines in order, joined by spaces.
focus_path() { grep -oE "trial: focus [^ ]+" "$WORK/out" | awk '{print $3}' | paste -sd' '; }
run() {
	"$HOST" --base "$WORK/base" "$@" >"$WORK/out" 2>&1
	echo "exit $?" >>"$WORK/out"
	if grep -qE "runtime error:|AddressSanitizer|LeakSanitizer" "$WORK/out"; then
		echo "FAIL: sanitizer report for: $*"
		grep -E -A5 "runtime error:|Sanitizer" "$WORK/out" | head -20
		failures=$((failures + 1))
	fi
}

mkdir -p "$WORK/base/games"
cp -r "$DIST/trial" "$WORK/base/"
for game in "Alpha" "Bravo & Co" "Charlie <3>" "Delta" "Echo" "Foxtrot" "Golf" "Hotel" "India" "Juliet"; do
	mkdir -p "$WORK/base/games/$game"
	touch "$WORK/base/games/$game/default.xex"
done
# A cover for the first game (the logo will do); the others get name cards.
cp "$DIST/trial/images/logo.png" "$WORK/base/games/Alpha/cover.png"

# Starting: fonts, page, library, first focus.
run wait:100
check "starts and reports its timings" has "trial: RmlUi 6.3 ready in"
check "loads both fonts as one family" has 'family "latolatin", weight 700'
check "finds the games" has "library: $WORK/base/games: 10 games"
check "focuses the Games tile first" has "trial: focus tile-games"
check "no RmlUi errors or warnings" lacks "rml: error"
check "no RmlUi warnings" lacks "rml: warning"
check "leaves nothing behind" has "left over: 0 geometries, 0 textures"

# Moving: across the tiles, down into the list (an explicit nav-down), along it, back up (nav-up on the first game).
run right right left down down down up up up
check "moves across the tiles, into the list and back up" \
	test "$(focus_path)" = "tile-games tile-plugins tile-system tile-plugins game0 game1 game2 game1 game0 tile-games"

# A on a game, B back to the tile it came from; A on Games goes back into the list, to the same game.
run down down a b a
check "A on a game says what it would start" has "trial: status: Would start Bravo & Co"
check "B goes back to the tile, A back to the game" test "$(focus_path)" = "tile-games game0 game1 tile-games game1"

# RB moves eight games; holding isn't simulated, so this is the page step.
run down rb
check "RB moves eight games" test "$(focus_path)" = "tile-games game0 game8"

# The cover view: Y switches, left and right move along the row, up goes to the tiles and down comes back to the same
# game, RB moves eight, and Y again goes back to the list.
run down y right right up down
check "Y switches to the covers" has "trial: view covers"
check "the covers move left and right, up to the tiles and back" \
	test "$(focus_path)" = "tile-games game0 game1 game2 tile-games game2"
run down y rb left y down
check "RB moves eight covers, and the list still moves after" test "$(focus_path)" = "tile-games game0 game8 game7 game8"
check "Y goes back to the list" has "trial: view list"
check "no RmlUi warnings in the cover view" lacks "rml: warning"
# The focused cover in the middle of the row, drawn from the game's cover.png: the logo's light centre.
run down y wait:400 pixel:640,403
check "a game's cover image is drawn in the middle" bash -c "grep -q 'pixel 640,403 = FF[CDEF]' '$WORK/out'"
check "and released at the end" has "left over: 0 geometries, 0 textures"

# Drawing: the focused tile in the accent once its transition is done, the background, and the logo's centre.
run wait:400 pixel:150,230 pixel:5,5 pixel:84,64 shot:"$WORK/shot.png"
check "the focused tile is drawn in the accent" has "pixel 150,230 = FF4FC3B0"
check "the background is drawn" has "pixel 5,5 = FF0E1420"
check "the logo image is drawn" bash -c "grep -q 'pixel 84,64 = FF[CDEF]' '$WORK/out'"
check "a screenshot is written" test -s "$WORK/shot.png"

# Ending: the Exit tile, and Back.
run right right right a
check "Exit ends the trial" has "ended"
run back
check "Back ends the trial" has "ended"
check "and leaves nothing behind" has "left over: 0 geometries, 0 textures"

# No games: the list says where it looked, and down from the tiles goes nowhere.
rm -rf "$WORK/base/games"/*
run down a
check "an empty library says so" lacks "trial: focus game0"
check "and doesn't fail" has "exit 0"

# No page: it says so and stops.
rm -rf "$WORK/base/trial/trial.rml"
run
check "a missing page stops it with a reason" has "trial: trial/trial.rml didn't load"

echo "trial checks: $failures failed"
exit $((failures > 0))
