#!/usr/bin/env bash
# What each system is offered: a node shares an Xbox 360 folder game, a Games on Demand package, and original Xbox games
# as folders (one with its file as "Default.xbe"). An original Xbox is offered the original Xbox games alone, and is
# refused the others, asked for by id; an Xbox 360 is offered them all. Each says what it runs on.
set -euo pipefail

LGSD=${1:?lgsd}
HERE=$(dirname "$0")
TMP=$(mktemp -d)
PIDS=()
cleanup() {
    for pid in "${PIDS[@]}"; do
        kill "$pid" 2>/dev/null || true
    done
    wait 2>/dev/null || true
    rm -rf "$TMP"
}
trap cleanup EXIT

fail() {
    for f in "$TMP"/*.log "$TMP"/*.json; do
        echo "--- $(basename "$f") ---"
        cat "$f"
        echo
    done
    echo "systems test failed: $1"
    exit 1
}

SEED="$TMP/seed"
mkdir -p "$SEED/Folder Game" "$SEED/blinx/media" "$SEED/Upper" "$SEED/4D5307E6/00007000"
head -c 300001 /dev/urandom >"$SEED/Folder Game/default.xex"
python3 "$HERE/../xbe/make_xbe.py" "$SEED/blinx/default.xbe" "Original Game" 4D530017 dxt1
head -c 700001 /dev/urandom >"$SEED/blinx/media/data.bin"
python3 "$HERE/../xbe/make_xbe.py" "$SEED/Upper/Default.xbe" "Upper Case" 4D530018 none
python3 "$HERE/../make_stfs.py" "$SEED/4D5307E6/00007000/ABCDEF01" 4D5307E6 "Demand Game"

get() { python3 -c 'import sys, urllib.request as u
try: print(u.urlopen(sys.argv[1], timeout=5).read().decode())
except u.HTTPError as e: print(e.code, e.read().decode())' "$1"; }
# The titles in /api/games or the names in /api/peers, sorted, one a line, each with the field asked for.
rows() { python3 -c 'import json, sys
d = json.load(open(sys.argv[1]))
print("\n".join(sorted("%s=%s" % (r.get("title", r.get("name")), r[sys.argv[2]]) for r in next(iter(d.values())))))' "$1" "$2"; }

COMMON=(--netdisc-port 0 --broadcast 127.0.0.1)
mkdir -p "$TMP/og" "$TMP/360"
"$LGSD" "${COMMON[@]}" --name seed --share "$SEED" --udp-port 28770 --tcp-port 28771 --http-port 28772 \
    --peer 127.0.0.1:28780 --peer 127.0.0.1:28790 >"$TMP/seed.log" 2>&1 &
PIDS+=($!)
"$LGSD" "${COMMON[@]}" --name og --system xbox --share "$TMP/og" --udp-port 28780 --tcp-port 28781 --http-port 28782 \
    --peer 127.0.0.1:28770 >"$TMP/og.log" 2>&1 &
PIDS+=($!)
"$LGSD" "${COMMON[@]}" --name x360 --system xbox360 --share "$TMP/360" --udp-port 28790 --tcp-port 28791 \
    --http-port 28792 --peer 127.0.0.1:28770 >"$TMP/360.log" 2>&1 &
PIDS+=($!)

for _ in $(seq 1 100); do
    get http://127.0.0.1:28782/api/games >"$TMP/og.json" 2>/dev/null || true
    get http://127.0.0.1:28792/api/games >"$TMP/360.json" 2>/dev/null || true
    get http://127.0.0.1:28772/api/peers >"$TMP/peers.json" 2>/dev/null || true
    [ "$(rows "$TMP/360.json" kind 2>/dev/null | wc -l)" = 4 ] && [ "$(rows "$TMP/og.json" kind 2>/dev/null | wc -l)" = 2 ] &&
        [ "$(rows "$TMP/peers.json" system 2>/dev/null | wc -l)" = 2 ] && break
    sleep 0.1
done
[ "$(rows "$TMP/og.json" kind)" = $'Original Game=xbe\nUpper Case=xbe' ] ||
    fail "an original Xbox isn't offered the original Xbox games alone"
[ "$(rows "$TMP/360.json" kind)" = $'Demand Game=god\nFolder Game=folder\nOriginal Game=xbe\nUpper Case=xbe' ] ||
    fail "an Xbox 360 isn't offered every game"
[ "$(rows "$TMP/og.json" title_id)" = $'Original Game=4D530017\nUpper Case=4D530018' ] || fail "the title IDs are wrong"
[ "$(rows "$TMP/peers.json" system)" = $'og=xbox\nx360=xbox360' ] || fail "the consoles' systems aren't known"

id() { python3 -c 'import json, sys
print(next(g["id"] for g in json.load(open(sys.argv[1]))["games"] if g["title"] == sys.argv[2]))' "$TMP/360.json" "$1"; }
XEX=$(id "Folder Game")
OG=$(id "Original Game")
get "http://127.0.0.1:28782/api/download/start?id=$XEX" | grep -q "^409 .*this console can't run that game" ||
    fail "an original Xbox could start downloading an Xbox 360 game"

# One queued by an earlier run (as --request asks) fails rather than downloads.
"$LGSD" "${COMMON[@]}" --name old --system xbox --share "$TMP/og" --udp-port 28800 --tcp-port 28801 --http-port 0 \
    --peer 127.0.0.1:28770 --request "$XEX" >"$TMP/old.log" 2>&1 &
PIDS+=($!)
for n in 28782 28792; do
    get "http://127.0.0.1:$n/api/download/start?id=$OG" >/dev/null
done
for _ in $(seq 1 200); do
    grep -q '^download complete' "$TMP/og.log" && grep -q '^download complete' "$TMP/360.log" &&
        grep -q 'Folder Game failed' "$TMP/old.log" && break
    sleep 0.1
done
grep -q 'Folder Game failed' "$TMP/old.log" || fail "an Xbox 360 game asked for by id wasn't refused"
[ -e "$TMP/og/Folder Game" ] && fail "an Xbox 360 game reached an original Xbox"
for to in og 360; do
    diff -r "$SEED/blinx" "$TMP/$to/Original Game" >/dev/null || fail "the game didn't arrive whole on $to"
done
# Shared on from where it went, still as an original Xbox game.
get http://127.0.0.1:28782/api/games >"$TMP/og.json"
[ "$(rows "$TMP/og.json" local)" = $'Original Game=True\nUpper Case=False' ] || fail "the downloaded game isn't shared on"
echo "systems test passed"
