#!/usr/bin/env bash
# Content packages and several shared folders: a seeder shares a folder game from its share, and Games on Demand and
# arcade packages from another folder laid out as a console's Content\0000000000000000 (and one folder down), leaving
# out DLC, title updates, titles with no game and files that aren't packages; packages named by their headers. A
# leecher downloads each package into its content folder as <title ID>/<type>, and a folder game into its share.
set -euo pipefail

AGSD=${1:?agsd}
MAKE_STFS="python3 $(dirname "$0")/../make_stfs.py"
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
    for f in seed leech-god leech-arcade leech-folder; do
        echo "--- $f log ---"
        cat "$TMP/$f.log" 2>/dev/null || true
    done
    echo "packages test failed: $1"
    exit 1
}

SEED="$TMP/seed"
CONTENT="$SEED/content"
mkdir -p "$SEED/games/Folder Game" "$CONTENT/4D5307E6/00007000/ABCDEF01.data" "$CONTENT/4D5307E6/00000002" \
    "$CONTENT/4D5307E6/000B0000" "$CONTENT/FFFE07DF/00000002" "$SEED/games/Packs/58410001/000D0000" \
    "$CONTENT/.0123.partial/4D530004/00005000" "$CONTENT/4D530099/00007000"
head -c 300001 /dev/urandom >"$SEED/games/Folder Game/default.xex"
$MAKE_STFS "$CONTENT/4D5307E6/00007000/ABCDEF01" 4D5307E6 "Demand Game"
head -c 2000017 /dev/urandom >"$CONTENT/4D5307E6/00007000/ABCDEF01.data/Data0000"
head -c 1000 /dev/urandom >"$CONTENT/4D5307E6/00000002/DLC00001"
head -c 1000 /dev/urandom >"$CONTENT/4D5307E6/000B0000/TU000001"
head -c 1000 /dev/urandom >"$CONTENT/FFFE07DF/00000002/DLC00002"
$MAKE_STFS "$SEED/games/Packs/58410001/000D0000/AA11BB22" 58410001 "Arcade Game" --type arcade --magic PIRS
head -c 5000 /dev/urandom >"$CONTENT/4D530099/00007000/JUNK0001"
head -c 1000 /dev/urandom >"$CONTENT/.0123.partial/4D530004/00005000/HALF"

SCAN=$("$AGSD" --scan --share "$SEED/games" --folder "$CONTENT")
echo "$SCAN" | grep -q '^sharing 3 game(s) from 2 folder(s);' || { echo "$SCAN"; fail "expected 3 games from 2 folders"; }
GOD=$(echo "$SCAN" | awk '$3 == "Demand" {print $1}')
ARCADE=$(echo "$SCAN" | awk '$3 == "Arcade" {print $1}')
FOLDER=$(echo "$SCAN" | awk '$3 == "Folder" {print $1}')
[ -n "$GOD" ] && [ -n "$ARCADE" ] && [ -n "$FOLDER" ] || { echo "$SCAN"; fail "a game is missing from the scan"; }
# The Games on Demand package is its 00007000 folder alone, the .data folder included, and nothing else of the title.
GOD_BYTES=$(find "$CONTENT/4D5307E6/00007000" -type f -printf '%s\n' | awk '{n += $1} END {print n}')
echo "$SCAN" | awk -v id="$GOD" -v n="$GOD_BYTES" '$1 == id {exit $2 == n ? 0 : 1}' || { echo "$SCAN"; fail "the package's size isn't its 00007000 folder's"; }
echo "$SCAN" | grep -q 'FFFE07DF\|4D530004\|4D530099' && fail "a title with no game, a partial download or a file that isn't a package was shared"

COMMON=(--netdisc-port 0 --broadcast 127.0.0.1 --http-port 0)
"$AGSD" "${COMMON[@]}" --name seed --share "$SEED/games" --folder "$CONTENT" --udp-port 49770 --tcp-port 49771 \
    --peer 127.0.0.1:49780 >"$TMP/seed.log" 2>&1 &
PIDS+=($!)

# One leecher per game, each started once the last is done, on the same ports and folders.
LEECH="$TMP/leech"
mkdir -p "$LEECH/games" "$LEECH/content/4D5307E6/00000002"
head -c 10 /dev/urandom >"$LEECH/content/4D5307E6/00000002/MINE"
download() { # log name, game id
    "$AGSD" "${COMMON[@]}" --name "$1" --share "$LEECH/games" --content "$LEECH/content" --udp-port 49780 \
        --tcp-port 49781 --peer 127.0.0.1:49770 --request "$2" >"$TMP/$1.log" 2>&1 &
    local pid=$!
    PIDS+=($pid)
    for _ in $(seq 1 300); do
        grep -q '^download complete\|failed' "$TMP/$1.log" && break
        sleep 0.1
    done
    kill "$pid" 2>/dev/null || true
    wait "$pid" 2>/dev/null || true
    grep -q '^download complete' "$TMP/$1.log" || fail "$1 did not complete"
}

download leech-god "$GOD"
diff -r "$CONTENT/4D5307E6/00007000" "$LEECH/content/4D5307E6/00007000" >/dev/null ||
    fail "the Games on Demand package didn't arrive as <title ID>/00007000"
[ -f "$LEECH/content/4D5307E6/00000002/MINE" ] || fail "the title's folder that was there lost its files"
[ -e "$LEECH/content/4D5307E6/00000002/DLC00001" ] && fail "DLC came with the game"
[ -e "$LEECH/content/4D5307E6/000B0000" ] && fail "a title update came with the game"
ls -A "$LEECH/content" | grep -q '\.partial$' && fail "partial folder left in the content folder"
ls -A "$LEECH/games" | grep -q . && fail "a package landed in the share"

download leech-arcade "$ARCADE"
cmp "$SEED/games/Packs/58410001/000D0000/AA11BB22" "$LEECH/content/58410001/000D0000/AA11BB22" ||
    fail "the arcade package from a folder down didn't arrive as <title ID>/000D0000"

download leech-folder "$FOLDER"
cmp "$SEED/games/Folder Game/default.xex" "$LEECH/games/Folder/default.xex" 2>/dev/null ||
    cmp "$SEED/games/Folder Game/default.xex" "$LEECH/games/Folder Game/default.xex" ||
    fail "the folder game didn't arrive in the share"

# What the leecher has now is shared as the seeder's was: the same three games, by the same ids.
AFTER=$("$AGSD" --scan --share "$LEECH/games" --content "$LEECH/content")
for id in "$GOD" "$ARCADE" "$FOLDER"; do
    echo "$AFTER" | grep -q "^$id " || { echo "$AFTER"; fail "a downloaded game has a different id"; }
done

echo "packages test passed"
