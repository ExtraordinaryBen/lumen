#!/usr/bin/env bash
# Covers between consoles: a node asks the others for the covers it lacks, for its own games and the network's, and
# keeps those that are JPEGs or PNGs, never over one it has. A shares a Games on Demand package and has its cover, a
# file that claims to be another's cover but isn't a PNG, and a cover B has already; B asks A.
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
    for f in a b; do
        echo "--- $f log ---"
        cat "$TMP/$f.log" 2>/dev/null || true
    done
    echo "covers test failed: $1"
    exit 1
}

mkdir -p "$TMP/a/share/4D5307E6/00007000" "$TMP/a/share/4D5307E7/00007000" "$TMP/a/share/4D5307E8/00007000" \
    "$TMP/a/covers" "$TMP/b/share" "$TMP/b/covers"
$MAKE_STFS "$TMP/a/share/4D5307E6/00007000/ABCDEF01" 4D5307E6 "Has A Cover"
$MAKE_STFS "$TMP/a/share/4D5307E7/00007000/ABCDEF02" 4D5307E7 "Bad Cover"
$MAKE_STFS "$TMP/a/share/4D5307E8/00007000/ABCDEF03" 4D5307E8 "B Has One"
{ printf '\xff\xd8\xff\xe0'; head -c 50000 /dev/urandom; } >"$TMP/a/covers/4D5307E6.jpg"
head -c 4000 /dev/urandom >"$TMP/a/covers/4D5307E7.png"
{ printf '\xff\xd8\xff\xe0'; head -c 3000 /dev/urandom; } >"$TMP/a/covers/4D5307E8.jpg"
printf 'mine' >"$TMP/b/covers/4D5307E8.png"

COMMON=(--netdisc-port 0 --broadcast 127.0.0.1 --http-port 0)
"$AGSD" "${COMMON[@]}" --name a --share "$TMP/a/share" --covers "$TMP/a/covers" --udp-port 49790 --tcp-port 49791 \
    --peer 127.0.0.1:49795 >"$TMP/a.log" 2>&1 &
PIDS+=($!)
"$AGSD" "${COMMON[@]}" --name b --share "$TMP/b/share" --covers "$TMP/b/covers" --udp-port 49795 --tcp-port 49796 \
    --peer 127.0.0.1:49790 >"$TMP/b.log" 2>&1 &
PIDS+=($!)

for _ in $(seq 1 100); do
    [ -f "$TMP/b/covers/4D5307E6.jpg" ] && grep -q "4D5307E7" "$TMP/b.log" && break
    sleep 0.1
done
cmp "$TMP/a/covers/4D5307E6.jpg" "$TMP/b/covers/4D5307E6.jpg" || fail "the cover didn't come across whole"
grep -q '^cover 4D5307E6 from another console' "$TMP/b.log" || fail "the cover wasn't logged"
grep -q "^cover 4D5307E7 from another console isn't a JPEG or PNG" "$TMP/b.log" || fail "a file that isn't a PNG was taken"
[ -e "$TMP/b/covers/4D5307E7.png" ] && fail "a file that isn't a PNG was kept"
[ "$(cat "$TMP/b/covers/4D5307E8.png")" = mine ] || fail "a cover B had was replaced"
[ -e "$TMP/b/covers/4D5307E8.jpg" ] && fail "a cover B had was asked for again"
ls -A "$TMP/b/covers" | grep -q '\.part$' && fail "a partial cover was left"
echo "covers test passed"
