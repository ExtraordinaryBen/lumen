#!/usr/bin/env bash
# Dialogs (lumen.dialog), packages (lumen.verify, lumen.sha256, lumen.unzip) and the bundled homebrew plugin, against a
# catalogue made and signed here (catalogue.py).
#   run.sh <lumen_host> <dist folder>
set -u
command -v openssl >/dev/null || { echo "SKIP: needs openssl"; exit 77; }
HOST=$1
DIST=$2
HERE=$(cd "$(dirname "$0")" && pwd)
WORK=$(mktemp -d)
SERVER_PID=
trap 'kill $SERVER_PID 2>/dev/null; rm -rf "$WORK"' EXIT
FAILED=0
check() { # name, then a command that must succeed
	local name=$1
	shift
	if "$@"; then
		echo "ok: $name"
	else
		echo "FAIL: $name"
		tail -40 "$WORK/out" | sed 's/^/    /'
		FAILED=1
	fi
}
has() { grep -qF -- "$1" "$WORK/out"; }
lacks() { ! grep -qF -- "$1" "$WORK/out"; }
run() {
	"$HOST" --base "$BASE" "$@" >"$WORK/out" 2>&1
	if grep -qE "runtime error:|AddressSanitizer|LeakSanitizer" "$WORK/out"; then
		echo "FAIL: sanitizer report for: $*"
		cat "$WORK/out"
		FAILED=1
	fi
}

# Dialogs
BASE="$WORK/dialogs"
mkdir -p "$BASE/plugins/d"
cp -r "$DIST/lib" "$DIST/ui" "$BASE/"
cp "$HERE/../cover.png" "$BASE/plugins/d/"
cat >"$BASE/plugins/d/main.lua" <<'LUA'
local function ask(name, def)
	lumen.menu(name, function()
		lumen.spawn(function()
			local d = lumen.dialog(def)
			lumen.log("second", lumen.dialog({ title = "Another" }))
			lumen.log("answer", d:wait())
			lumen.log("open", d:is_open())
		end)
	end)
end
ask("Three", { title = "A <title>", text = "One\n\nTwo", image = "cover.png", buttons = { "Yes", "No", "Maybe" }, selected = 2 })
ask("Plain", { title = "Plain" })
ask("Long", { title = "Long", text = ("Some words that go on. "):rep(62), buttons = { "Cancel", "Install" } })
lumen.menu("Bar", function()
	lumen.spawn(function()
		local d = lumen.dialog({ title = "Bar", progress = 0.5, status = "half", buttons = { "Stop" } })
		lumen.sleep(300)
		d:update({ progress = 2, status = "all" })
		lumen.sleep(300)
		d:close()
		lumen.log("closed answer", d:answer(), d:is_open())
	end)
end)
lumen.menu("Breaks", function()
	lumen.spawn(function()
		lumen.dialog({ title = "Left open" })
		lumen.sleep(200)
		error("broken")
	end)
end)
lumen.menu("Wrong", function()
	lumen.log("outside", pcall(lumen.dialog, { title = "x" }))
	lumen.spawn(function() lumen.log("many", pcall(lumen.dialog, { buttons = { "1", "2", "3", "4", "5" } })) end)
end)
LUA
P="start pick:Plugins"
run $P pick:Three screen right right right a screen
check "a dialog shows its words and buttons, the one asked for selected" bash -c "grep -qF '|[ A <title>' '$WORK/out' && grep -qF '|[ Yes >No Maybe' '$WORK/out'"
check "right stops at the last button, and A answers with it" has "lua: [d] answer 3 Maybe"
check "then it's closed, the page under it as it was" bash -c "grep -qF '[d] open false' '$WORK/out' && tail -20 '$WORK/out' | grep -qE '^\|> Three'"
check "a second dialog isn't opened over it" has "[d] second nil another dialog is open"
run $P pick:Three down down left b screen
check "B answers with nothing" bash -c "grep -qE '\[d\] answer *$' '$WORK/out'"
check "and the page under it doesn't move" bash -c "grep -qE '^\|> Three' '$WORK/out'"
run $P pick:Plain screen a
check "a dialog has an OK button unless told otherwise" bash -c "grep -qF '|[ >OK' '$WORK/out' && grep -qF '[d] answer 1 OK' '$WORK/out'"
run $P pick:Bar screen wait:350 screen wait:350 screen
check "a bar and its words change while it's open" bash -c "grep -qF '|[ 50% half' '$WORK/out' && grep -qF '|[ 100% all' '$WORK/out'"
check "a plugin can close its own" has "[d] closed answer nil false"
run $P pick:Breaks screen wait:400 screen down screen
check "a dialog goes when its task fails, rather than hold the buttons" bash -c "grep -qF '|[ Left open' '$WORK/out' && tail -20 '$WORK/out' | grep -qE '^\|> Wrong'"
run $P pick:Wrong wait:100
check "a dialog needs a task" bash -c "grep -F 'outside false' '$WORK/out' | grep -q 'only inside lumen.spawn'"
check "and one to four buttons" bash -c "grep -F 'many false' '$WORK/out' | grep -q 'one to four'"
run $P pixel:300,400 pick:Three real:300 pixel:300,400 pixel:640,250 b pixel:300,400
mapfile -t PIXELS < <(grep '^pixel' "$WORK/out" | sed 's/.*= //')
check "a dialog is drawn over the page, and put away" test "${PIXELS[0]}" != "${PIXELS[1]}" -a "${PIXELS[0]}" = "${PIXELS[3]}"
check "without RmlUi errors" bash -c "! grep -E 'rml: (error|warning)' '$WORK/out'"
# More words than fit: a button is where it's drawn when the box is as tall as it gets, and the scrollbar's top is its bar,
# then its track once it's scrolled.
run $P pick:Long real:200 pixel:792,575 pixel:1013,200 down down down down down real:100 pixel:792,575 pixel:1013,200
mapfile -t PIXELS < <(grep '^pixel' "$WORK/out" | sed 's/.*= //')
check "words that don't fit leave the buttons on the screen, and scroll" test "${PIXELS[0]}" = FF4FC3B0 -a "${PIXELS[2]}" = FF4FC3B0 -a "${PIXELS[1]}" != "${PIXELS[3]}"
run --size 640x480 $P pick:Long real:200 pixel:407,380
check "at 480p too" grep -qE '^pixel.*= FF4FC3B0' "$WORK/out"
# A page and stylesheet from before there were dialogs, as a theme may bring.
python3 -c "
import re, sys
p = sys.argv[1]
s = open(p).read()
open(p, 'w').write(re.sub(r'\t<div id=\"dialog\">.*?\n\t</div>\n', '', s, flags=re.S))" "$BASE/ui/shell.rml"
check "(the page has no dialog now)" bash -c "! grep -q 'id=\"dialog' '$BASE/ui/shell.rml'"
run --size 640x480 $P pixel:150,240 pick:Three real:300 pixel:150,240 b
check "a page made before dialogs shows them too, at 480p" bash -c "[ \$(grep '^pixel' '$WORK/out' | sed 's/.*= //' | sort -u | wc -l) = 2 ] && ! grep -E 'rml: (error|warning)' '$WORK/out'"

# Packages
WWW="$WORK/www"
mkdir -p "$WWW"
openssl ecparam -name prime256v1 -genkey -noout -out "$WORK/key.pem" 2>/dev/null
openssl ec -in "$WORK/key.pem" -pubout -out "$WORK/pub.pem" 2>/dev/null
openssl ecparam -name prime256v1 -genkey -noout -out "$WORK/other.pem" 2>/dev/null
python3 "$HERE/catalogue.py" serve "$WWW" "$WORK/port" &
SERVER_PID=$!
for _ in $(seq 50); do [ -s "$WORK/port" ] && break; sleep 0.1; done
URL="http://127.0.0.1:$(cat "$WORK/port")"
make() { python3 "$HERE/catalogue.py" make "$WWW" "$URL" "$@"; }
make 5 "$WORK/key.pem"

BASE="$WORK/packages"
mkdir -p "$BASE"
cp -r "$DIST/lib" "$BASE/"
SHA=$(sha256sum "$WWW/beta.zip" | cut -d' ' -f1)
BETA=$(printf beta | sha256sum | cut -d' ' -f1)
run --lua "local W, K, B, BETA = '$WWW', '$WORK', '$BASE', '$BETA'"'
local function read(p) local f = io.open(p, "rb") if not f then return nil end local d = f:read("a") f:close() return d end
local function files(path, size, sha) return { { path = path, size = size, sha256 = sha } } end
lumen.spawn(function()
	local data, sig, key = read(W .. "/catalogue.json"), read(W .. "/catalogue.json.sig"), read(K .. "/pub.pem")
	lumen.log("verify", lumen.verify(data, sig, key))
	lumen.log("changed", lumen.verify(data .. " ", sig, key))
	lumen.log("cut", lumen.verify(data, sig:sub(1, 20), key))
	lumen.log("nokey", lumen.verify(data, sig, "not a key"))
	lumen.log("sha", lumen.sha256(W .. "/beta.zip"))
	lumen.log("nofile", lumen.sha256(W .. "/none"))
	local z = W .. "/beta.zip"
	lumen.log("unzip", lumen.unzip(z, B .. "/out", files("default.xex", 4, BETA)), read(B .. "/out/default.xex"))
	lumen.log("size", lumen.unzip(z, B .. "/no", files("default.xex", 5, BETA)))
	lumen.log("sum", lumen.unzip(z, B .. "/no", files("default.xex", 4, ("0"):rep(64))))
	lumen.log("absent", lumen.unzip(z, B .. "/no", files("other", 4, BETA)))
	lumen.log("notzip", lumen.unzip(K .. "/pub.pem", B .. "/no", files("default.xex", 4, BETA)))
	for _, path in ipairs({ "../x", "/x", "a//b", "a/../x", "a\\x", "c:x", "x.", "", ("n"):rep(38) }) do
		lumen.log("path", path, (lumen.unzip(z, B .. "/no", files(path, 4, BETA))))
	end
	lumen.notify("packages done")
end)' until:"packages done"
check "a signature is checked" has "lua: verify true"
check "changed data, a cut signature and a bad key are refused" bash -c "grep -qF \"changed nil the signature isn't the key's\" '$WORK/out' && grep -qF 'cut nil' '$WORK/out' && grep -qF \"nokey nil the key isn't\" '$WORK/out'"
check "a file's SHA-256 is worked out, or why not" bash -c "grep -qF 'sha $SHA' '$WORK/out' && grep -qF 'nofile nil can' '$WORK/out'"
check "a zip is unpacked" has "lua: unzip true beta"
check "a file of another size or checksum, one that isn't there, and no zip are refused" bash -c "for w in size sum absent notzip; do grep -qF \"lua: \$w nil\" '$WORK/out' || exit 1; done"
check "and leave nothing behind" test ! -e "$BASE/no"
check "paths leading out of the folder, or that FATX can't hold, are refused" bash -c "[ \$(grep -c 'lua: path .*nil$' '$WORK/out') = 9 ] && test ! -e '$BASE/x'"

# The same out of 7z's: solid, by each packing Lumen can unpack, and ones it can't.
if command -v 7z >/dev/null; then
	Z="$WORK/7z"
	mkdir -p "$Z/in/sub"
	python3 - "$Z/in" <<'PY'
import random, sys
random.seed(7)
folder = sys.argv[1]
# Branches of PowerPC's and x86's, for the filters to change; what can't be packed; nothing; and a name that isn't ASCII.
code = b"".join((0x48000001 | random.randrange(1 << 20) << 2).to_bytes(4, "big") + b"\xe8" + random.randbytes(2) + b"\0\0"
                for _ in range(20000))
for name, data in (("code.bin", code), ("sub/noise.bin", random.randbytes(300000)), ("empty", b""), ("caf\u00e9.txt", b"name")):
    open(f"{folder}/{name}", "wb").write(data)
PY
	pack() { (cd "$Z/in" && 7z a "$Z/$1.7z" "${@:2}" . >/dev/null); }
	pack lzma2
	pack lzma -m0=lzma -mhc=off
	pack x86 -mf=BCJ
	pack bcj2 -mf=BCJ2
	pack ppc -mf=PPC
	pack delta -mf=Delta:4
	pack stored -mx=0
	pack split -ms=off
	pack ppmd -m0=PPMd
	pack locked -psecret
	head -c 20000 "$Z/lzma2.7z" >"$Z/cut.7z"
	python3 -c "
import sys
d = bytearray(open(sys.argv[1], 'rb').read())
d[len(d) // 2] ^= 0xff
open(sys.argv[2], 'wb').write(d)" "$Z/lzma2.7z" "$Z/spoilt.7z"
	head -c 220000000 /dev/zero | 7z a "$Z/big.7z" -mx=1 -sibig.bin >/dev/null
	# Its files' sizes and checksums as a Lua table, out of the archive's order.
	FILES=$(cd "$Z/in" && for f in sub/noise.bin empty code.bin; do
		echo "{ path = '$f', size = $(stat -c %s $f), sha256 = '$(sha256sum <$f | cut -c1-64)' },"
	done
	echo "{ path = 'cafe.txt', from = 'café.txt', size = 4, sha256 = '$(printf name | sha256sum | cut -c1-64)' }")
	run --lua "local Z, B, FILES = '$Z/', '$BASE/', { $FILES }"'
local none = ("0"):rep(64)
lumen.spawn(function()
	for _, name in ipairs({ "lzma2", "lzma", "x86", "bcj2", "ppc", "delta", "stored", "split" }) do
		lumen.log("7z", name, lumen.unzip(Z .. name .. ".7z", B .. "7z-" .. name, FILES))
	end
	for _, name in ipairs({ "ppmd", "locked", "cut", "spoilt" }) do
		lumen.log("not", name, lumen.unzip(Z .. name .. ".7z", B .. "no", FILES))
	end
	local z = Z .. "lzma2.7z"
	lumen.log("not", "big", lumen.unzip(Z .. "big.7z", B .. "no", { { path = "big.bin", size = 220000000, sha256 = none } }))
	lumen.log("not", "absent", lumen.unzip(z, B .. "no", { { path = "other", size = 1, sha256 = none } }))
	lumen.log("not", "sum", lumen.unzip(z, B .. "no", { { path = "empty", size = 0, sha256 = none } }))
	lumen.log("not", "stopped", lumen.unzip(z, B .. "no", FILES, function() return false end))
	lumen.notify("7z done")
end)' until:"7z done"
	for name in lzma2 lzma x86 bcj2 ppc delta stored split; do
		mv "$BASE/7z-$name/cafe.txt" "$BASE/7z-$name/café.txt"
		check "a 7z is unpacked ($name)" bash -c "grep -qF '7z $name true' '$WORK/out' && diff -r '$Z/in' '$BASE/7z-$name'"
	done
	check "one packed another way is refused, and why" grep -q "not ppmd nil .*packed in a way" "$WORK/out"
	check "and one with a password" grep -q "not locked nil .*password" "$WORK/out"
	check "and one cut short or damaged" bash -c "grep -q 'not cut nil .*damaged' '$WORK/out' && grep -q 'not spoilt nil .*damaged' '$WORK/out'"
	check "and one that takes too much memory" grep -q "not big nil .*more than 200 MB" "$WORK/out"
	check "and a file that isn't in it, or isn't the one listed" bash -c "grep -q 'not absent nil .*hasn.t other' '$WORK/out' && grep -q 'not sum nil .*checksum differs' '$WORK/out'"
	check "unpacking a 7z can be stopped" has "not stopped nil cancelled"
	check "and none of those leaves anything behind" test ! -e "$BASE/no"
else
	echo "skipped: 7z's (there's no 7z program)"
fi

# The homebrew plugin
BASE="$WORK/homebrew"
G="$BASE/games"
mkdir -p "$BASE/plugins" "$G"
cp -r "$DIST/lib" "$DIST/ui" "$BASE/"
cp -r "$DIST/plugins/homebrew" "$BASE/plugins/"
cp "$WORK/pub.pem" "$BASE/plugins/homebrew/key.pem"
echo "$URL/catalogue.json" >"$BASE/plugins/homebrew/source.txt"
OWN="$BASE/plugins/homebrew/list.json"
mv "$OWN" "$WORK/lumens.json"
OPEN="start pick:Games pick:Get"
run $OPEN until:"Tools ·" screen real:1000 pick:Alpha screen b b b screen
check "the catalogue is listed" bash -c "grep -qE '^\|> Alpha +Tools · ' '$WORK/out' && grep -qE '^\|  Beta' '$WORK/out'"
check "an app whose files would leave its folder is left out" bash -c "grep -qF 'left out: escape' '$WORK/out' && ! grep -qE '^\|.*Escape' '$WORK/out'"
check "its screenshots are fetched" bash -c "ls '$BASE/homebrew/shots/' | grep -qE '^[0-9a-f]{16}\.png$'"
rm -r "$BASE/homebrew/shots" "$WWW/shots.log"
run $OPEN until:"Tools ·" real:150 b pick:Get until:"Tools ·" real:1800
check "the page closed and opened again fetches each picture once" bash -c "[ \$(sort '$WWW/shots.log' | uniq -d | wc -l) = 0 ] && ls '$BASE/homebrew/shots/' | grep -qE '^[0-9a-f]{16}\.png$' && ! grep -q 'no screenshot' '$WORK/out'"
run $OPEN until:"Tools ·" pick:Alpha screen b b b screen
check "an app's dialog says what it is and needs" bash -c "grep -qF 'What it is.' '$WORK/out' && grep -qF 'Needs: A thing' '$WORK/out' && grep -qF '|[ Close >Install' '$WORK/out'"
run $OPEN until:"Tools ·" pick:Alpha a until:"is installed" screen b b b b screen
check "Install downloads, checks and unpacks it" bash -c "grep -qF 'alpha 0.1 installed' '$WORK/out' && test -s '$G/alpha/alpha.xex' && test -s '$G/alpha/data/deep/a.bin' && test -s '$G/alpha/old/gone.bin'"
check "with a receipt, nothing half-written, and the zip gone" bash -c "grep -q '\"version_number\": *1' '$G/alpha/app.json' && [ -z \"\$(find '$BASE' -name '*.part' -o -name '*.zip')\" ]"
check "it's among the games, though it has no default.xex" bash -c "grep -qE '^\|> alpha' '$WORK/out' && ! grep -qF \"isn't one of the game folders\" '$WORK/out'"
run $OPEN until:"Tools ·" pick:Beta a until:"is by someone" screen a screen
check "someone else's app is asked about, Cancel first" bash -c "grep -qF '|[ >Cancel Install' '$WORK/out' && test ! -e '$G/beta'"
run $OPEN until:"Tools ·" pick:Beta a until:"is by someone" right a until:"is installed" right a
check "then installed, and started from there" bash -c "test -s '$G/beta/default.xex' && grep -qE 'launch.*beta/default.xex' '$WORK/out'"
run $OPEN until:"Tools ·" pick:Slow a until:"KB of" real:400 screen a real:500 screen
check "a download shows how far it is, and Cancel stops it" bash -c "grep -qE '^\|\[ [0-9]+% [0-9.]+ KB of' '$WORK/out' && grep -qF 'slow 0.1 not installed cancelled' '$WORK/out' && test ! -e '$G/slow' && [ -z \"\$(ls '$BASE/homebrew' | grep slow)\" ]"

echo mine >"$G/alpha/data/save.dat"
make 6 "$WORK/key.pem" --v2 --spoil package
run $OPEN until:"update to 0.2" pick:Alpha screen a until:"Can't install" screen
check "an update is offered" has "|[ Close Remove Start >Update"
check "a package that isn't the one signed is refused, the app left as it was" bash -c "grep -qF 'its checksum differs' '$WORK/out' && tail -c1 '$G/alpha/alpha.xex' | grep -q 1 && test -s '$G/alpha/old/gone.bin'"
make 7 "$WORK/key.pem" --v2 --spoil file
run $OPEN until:"update to 0.2" pick:Alpha a until:"Can't install" screen
check "so is a file in it" bash -c "grep -qF \"alpha.xex isn't the file it should be\" '$WORK/out' && tail -c1 '$G/alpha/alpha.xex' | grep -q 1 && [ -z \"\$(find '$G' -name '*.part')\" ]"
make 8 "$WORK/key.pem" --v2
run $OPEN until:"update to 0.2" pick:Alpha a until:"is updated"
check "an update puts the new files in and takes the old one's away" bash -c "tail -c1 '$G/alpha/alpha.xex' | grep -q 2 && test -s '$G/alpha/data/new.bin' && test ! -e '$G/alpha/old' && grep -q mine '$G/alpha/data/save.dat'"

make 9 "$WORK/other.pem"
run $OPEN until:"Tools ·" screen
check "a catalogue signed with another key isn't used, the last good one is" bash -c "grep -qF \"the signature isn't the key's\" '$WORK/out' && grep -qE '^\|. Alpha +installed' '$WORK/out'"
make 9 "$WORK/key.pem" --spoil signature
run $OPEN until:"Tools ·"
check "nor one changed since it was signed" has "the signature isn't the key's"
make 3 "$WORK/key.pem"
run $OPEN until:"Tools ·"
check "nor an older one" has "older than the one kept"
mv "$BASE/homebrew/catalogue.json" "$WORK/kept.json"
make 9 "$WORK/other.pem"
run $OPEN until:"Can't get" screen
check "with none kept, the page says why there's nothing" bash -c "grep -qE \"^\|.*the signature isn't\" '$WORK/out'"
make 8 "$WORK/key.pem" --v2

run $OPEN until:"Tools ·" pick:Alpha pick:Remove until:"Remove Alpha?" screen right a real:300 screen
check "Remove asks, then takes away what came with it" bash -c "grep -qF '|[ >Cancel Remove' '$WORK/out' && test ! -e '$G/alpha/alpha.xex' && test ! -e '$G/alpha/app.json' && test ! -e '$G/alpha/data/deep'"
check "but not what was added" bash -c "grep -q mine '$G/alpha/data/save.dat' && grep -qF 'your files are still in' '$WORK/out'"
run $OPEN until:"Tools ·" pick:Beta pick:Remove until:"Remove Beta?" right a real:300
check "the folder goes when nothing is left in it" test ! -e "$G/beta"

# Lumen's own list, beside the catalogue
own() { python3 "$HERE/catalogue.py" own "$WWW" "$URL" "$OWN" "$@"; }
own
run $OPEN until:"Tools ·" screen
check "Lumen's list is shown with the catalogue, by category, one in both once" bash -c "[ \"\$(grep -oE '^\|. (Bare|Gone|Spoilt|Alpha|Our Alpha|Beta|Packed|Slow)' '$WORK/out' | cut -c4- | tr '\n' ' ')\" = 'Bare Gone Spoilt Alpha Beta Packed Slow ' ]"
check "and what's from it says so" bash -c "grep -qE \"^\|. Bare .*Lumen's list\" '$WORK/out' && ! grep -qE \"^\|. Beta .*Lumen's list\" '$WORK/out'"
run $OPEN until:"Tools ·" pick:Packed screen a until:"is by someone" screen right a until:"is installed" b b b b screen
check "what an app needs is said before it's installed" bash -c "[ \$(grep -cE 'needs: A disc|Needs: A disc' '$WORK/out') -ge 2 ]"
check "a zip's folder is left out, and names with \\ in them are folders" bash -c "[ \"\$(cat '$G/packed/app.xex')\" = packed ] && [ \"\$(cat '$G/packed/data/a.bin')\" = data ] && [ \$(find '$G/packed' -type f | wc -l) = 3 ]"
check "it's among the games" bash -c "grep -qE '^\|. packed' '$WORK/out'"
if command -v 7z >/dev/null; then
	run $OPEN until:"Tools ·" pick:Seven a until:"is by someone" right a until:"is installed"
	check "an app in a 7z is installed as one in a zip is" bash -c "[ \"\$(cat '$G/seven/app.xex')\" = seven ] && [ \$(stat -c %s '$G/seven/data/a.bin') = 36000 ] && [ \$(find '$G/seven' -type f | wc -l) = 3 ]"
fi
# A receipt that can't be written: a folder is where it goes.
mkdir -p "$G/bare/app.json.part"
run $OPEN until:"Tools ·" pick:Bare a until:"is by someone" right a until:"Can't install" screen
check "an install whose receipt can't be written takes its files away again" bash -c "[ \"\$(ls '$G/bare')\" = app.json.part ]"
rmdir "$G/bare/app.json.part"
run $OPEN until:"Tools ·" pick:Bare a until:"is by someone" right a until:"is installed"
check "a bare .xex is installed as it is, with a receipt" bash -c "[ \"\$(cat '$G/bare/bare.xex')\" = 'bare 1' ] && grep -q '\"catalogue\": *\"own\"' '$G/bare/app.json' && [ \$(find '$G/bare' -type f | wc -l) = 2 ]"
run $OPEN until:"Tools ·" pick:Gone screen a until:"is by someone" right a until:"Can't install" screen
check "an app without a sentence has the rest of its dialog, in order" test "$(grep -oE 'Needs: A disc|By someone|Version 0.1' "$WORK/out" | head -3 | tr '\n' ,)" = "Needs: A disc,By someone,Version 0.1,"
check "a link to nothing says the file has gone, and leaves nothing" bash -c "grep -qF \"isn't at the address\" '$WORK/out' && test ! -e '$G/gone'"
run $OPEN until:"Tools ·" pick:Spoilt a until:"is by someone" right a until:"Can't install" screen
check "a .xex that isn't the one listed is refused" bash -c "grep -qF 'its checksum differs' '$WORK/out' && test ! -e '$G/spoilt'"
run $OPEN until:"Tools ·" pick:Late a until:"is by someone" right a until:"KB of" real:400 a real:500
check "a bare .xex's download cancelled leaves nothing, its folder included" bash -c "grep -qF 'late 0.1 not installed cancelled' '$WORK/out' && test ! -e '$G/late' && [ -z \"\$(find '$G' -name 'lumen-download*')\" ]"
own --v2
echo save >"$G/bare/save.dat"
run $OPEN until:"update to 0.2" pick:Bare a until:"is updated"
check "a bare .xex is updated in place" bash -c "[ \"\$(cat '$G/bare/bare.xex')\" = 'bare 2' ] && test -s '$G/bare/save.dat' && [ -z \"\$(find '$G' -name '*.part')\" ]"
run $OPEN until:"Tools ·" pick:Alpha a until:"is installed"
rm "$BASE/homebrew/catalogue.json"
make 9 "$WORK/other.pem"
# alpha 0.2 came from the catalogue, and only Lumen's list has it now.
alpha() { python3 -c "import json, sys; p, v = sys.argv[1:]; l = json.load(open(p)); [a.update(version=v) for a in l['apps'] if a['id'] == 'alpha']; json.dump(l, open(p, 'w'))" "$OWN" "$1"; }
alpha 0.1
run $OPEN until:"Lumen's list" screen
check "an older version in the other list isn't an update" bash -c "grep -qE '^\|. Our Alpha +installed' '$WORK/out'"
alpha 0.10
run $OPEN until:"Lumen's list" screen
check "a newer one is, 0.10 being after 0.2" bash -c "grep -qE '^\|. Our Alpha +update to 0.10' '$WORK/out'"
run $OPEN until:"Lumen's list" screen
check "without the catalogue, Lumen's list is still there" bash -c "grep -qE '^\|. Packed' '$WORK/out' && ! grep -qE '^\|. Beta' '$WORK/out'"
# The one Lumen comes with.
cp "$WORK/lumens.json" "$OWN"
run $OPEN until:"Lumen's list" screen
COUNT=$(python3 -c "import json, sys; print(len(json.load(open(sys.argv[1]))['apps']))" "$OWN")
SHOWN=$(grep -c "Lumen's list" "$WORK/out")
check "Lumen's list ($COUNT apps, $SHOWN on the first screen) is one the plugin takes whole" bash -c "[ $COUNT -gt 0 ] && [ $SHOWN -gt 0 ] && ! grep -qF 'left out:' '$WORK/out'"
exit $FAILED
