#!/usr/bin/env bash
# Lumen on a PC (lumen_host): navigation, launching, the library, the plugin API (including a plugin that fails, one
# stuck in a loop, and one that won't parse), and the UI drawn in software. Run by ctest, or:
#   tests/run_host.sh <lumen_host> <dist/Lumen>
set -uo pipefail
HOST=${1:?lumen_host}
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

# A base folder like the console's: lib/ from dist, games, and test plugins.
mkdir -p "$WORK/base/games/Zeta" "$WORK/base/games/alpha" "$WORK/base/games/Not a game" "$WORK/base/plugins"
cp -r "$DIST/lib" "$DIST/ui" "$WORK/base/"
touch "$WORK/base/games/Zeta/default.xex" "$WORK/base/games/alpha/default.xex"
# A cover for alpha (the logo will do); Zeta gets a card with its name.
cp "$DIST/ui/images/logo.png" "$WORK/base/games/alpha/cover.png"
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
EOF
cat >"$WORK/base/plugins/b_broken/main.lua" <<'EOF'
lumen.menu("Broken", function() error("boom from the menu") end)
EOF
cat >"$WORK/base/plugins/c_loop/main.lua" <<'EOF'
lumen.menu("Loop", function() while true do end end)
lumen.spawn(function() lumen.sleep(50) local n = 0 while true do n = n + 1 end end)
EOF
cat >"$WORK/base/plugins/d_syntax/main.lua" <<'EOF'
this is not lua
EOF

# Home order: Games, Test page, Sticky, Broken, Loop, Plugins, System, Exit.

run screen
check "games found, a folder without default.xex left out" has "library: $WORK/base/games: 2 games"
check "home lists Games with its count" bash -c "grep -E 'Games +2' '$WORK/out' >/dev/null"
check "plugins add home menu entries" bash -c "grep -q 'Test page' '$WORK/out' && grep -q 'Sticky' '$WORK/out' && grep -q 'Broken' '$WORK/out'"
check "a plugin's syntax error is reported, not fatal" has "plugin d_syntax: error:"
check "lumen.sleep outside a task fails clearly" has "sleep outside a task: false works only inside"
check "lumen.join uses the platform separator" has "join a/b/c"
check "a plugin's globals stay in its own environment" has "env nil"

run a screen
check "games are sorted ignoring case" bash -c "[ \$(grep -n 'alpha' '$WORK/out' | head -1 | cut -d: -f1) -lt \$(grep -n 'Zeta' '$WORK/out' | head -1 | cut -d: -f1) ]"
run a down a
check "A on a game launches its default.xex" has "launched: $WORK/base/games/Zeta/default.xex"

run down a screen a wait:10 screen
check "a plugin page opens with its items" bash -c "grep -q 'Test 1' '$WORK/out' && grep -q 'First' '$WORK/out' && grep -q 'one' '$WORK/out'"
check "an item's action runs" has "chose First"
run down a down down down a screen
check "set_title renames the open page" last_screen_has "Renamed"
run down a down down a screen
check "page:close() takes the page off" last_screen_has "Home"
run down a b screen
check "on_back runs" has "back pressed"
check "B closes the page" last_screen_has "Home"
run down down a b screen
check "on_back returning true keeps the page" bash -c "grep -q 'staying' '$WORK/out'"
check "the kept page is still on top" last_screen_has "Sticky"
run down a down down down down a wait:400
check "lumen.after waits" lacks "later fired"
run down a down down down down a wait:600
check "lumen.after fires" has "later fired"
run wait:200
check "a task sleeps, wakes, and finishes" bash -c "grep -q 'task woke' '$WORK/out' && grep -q 'task done' '$WORK/out'"

run down down down a screen
check "an error in a menu action is reported with the plugin's name" has "plugin b_broken: error:"
check "the error shows on screen" last_screen_has "boom from the menu"
run down down down down a screen
check "a menu action stuck in a loop is stopped" has "plugin c_loop: error:"
check "the dashboard keeps running after the loop is stopped" last_screen_has "Home"
run wait:500
check "a task stuck in a loop is stopped" bash -c "grep -q 'ran too long' '$WORK/out'"

# The games as covers: Y switches, left and right move along the row, up and down don't, X scans again.
run a y screen right screen down screen y screen
check "Y shows the games as covers" has "Home > Games [covers]"
check "right moves along the covers" bash -c "grep -E '^\|> Zeta' '$WORK/out' | head -1 | grep -q Zeta"
check "down doesn't move in the covers" bash -c "[ \$(grep -cE '^\|> Zeta' '$WORK/out') -eq 3 ]"
check "Y goes back to the list" last_screen_has "Home > Games"
run a x screen
check "X scans the games again" last_screen_has "* 2 games found"

# The UI, drawn in software: it starts, draws the selected row in the accent, shows covers, and leaves nothing.
run wait:300 pixel:600,138 pixel:5,5 shot:"$WORK/home.png"
check "the UI starts" has "ui: RmlUi 6.3, 1280x720"
check "the selected row is drawn in the accent" has "pixel 600,138 = FF4FC3B0"
check "the background is drawn" has "pixel 5,5 = FF0E1420"
check "a screenshot is written" test -s "$WORK/home.png"
check "no RmlUi errors" lacks "rml: error"
check "no RmlUi warnings" lacks "rml: warning"
check "the UI leaves nothing behind" has "left over: 0 geometries, 0 textures"
run a y wait:400 pixel:640,326 b a wait:300 shot:"$WORK/back.png"
check "a game's cover image is drawn in the middle of the row" bash -c "grep -q 'pixel 640,326 = FF[CDEF]' '$WORK/out'"
check "covers are released after their page closes" has "left over: 0 geometries, 0 textures"
run down a a wait:300 shot:"$WORK/plugin.png"
check "a plugin page with a notification draws without errors" bash -c "test -s '$WORK/plugin.png' && ! grep -qE 'rml: (error|warning)' '$WORK/out'"

run up up up a screen
check "the plugins page shows each plugin's state" bash -c "grep -q 'd_syntax' '$WORK/out' && grep -q 'loaded' '$WORK/out'"

# LuaSocket, through the bundled netcheck plugin.
mkdir -p "$WORK/base/plugins/netcheck"
cp "$DIST/plugins/netcheck/main.lua" "$WORK/base/plugins/netcheck/"
run wait:3000
check "LuaSocket loads" has "PASS: LuaSocket"
check "LuaSocket UDP broadcast" has "PASS: UDP broadcast send"
check "LuaSocket TCP loopback round trip" has "PASS: TCP loopback round trip"

echo "checks: $failures failed"
[ "$failures" -eq 0 ]
