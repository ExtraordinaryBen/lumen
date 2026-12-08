#!/usr/bin/env bash
# A server's rescans (agsd --rescan): a game added while it runs is shared once a second rescan finds it unchanged; one
# still being copied in, its files growing, isn't shared until it stops changing; one taken away stops being shared; one
# left alone keeps its id, rather than being read again.
set -euo pipefail

AGSD=${1:?agsd}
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
    echo "--- server log ---"
    cat "$TMP/server.log" 2>/dev/null || true
    echo "rescan test failed: $1"
    exit 1
}
local_games() { curl -s --max-time 2 "http://127.0.0.1:49812/api/local"; }
wait_for() { # a line the log must have, within about 5 s
    for _ in $(seq 1 50); do
        grep -qF -- "$1" "$TMP/server.log" && return 0
        sleep 0.1
    done
    return 1
}

mkdir -p "$TMP/share/Game One" "$TMP/share/Game Two" "$TMP/share/Copying"
head -c 300000 /dev/urandom >"$TMP/share/Game One/default.xex"
rmdir "$TMP/share/Game Two" "$TMP/share/Copying"

"$AGSD" --name server --share "$TMP/share" --udp-port 49810 --tcp-port 49811 --http-port 49812 --netdisc-port 0 \
    --broadcast 127.0.0.1 --rescan 1 >"$TMP/server.log" 2>&1 &
PIDS+=($!)
wait_for "control API on" || fail "the server didn't start"
ONE=$(local_games | jq -r '.games[] | select(.title == "Game One") | .id')
[ -n "$ONE" ] || fail "Game One isn't shared at start"

# A game added: found by one rescan, shared by the next.
mkdir -p "$TMP/share/Game Two"
head -c 200000 /dev/urandom >"$TMP/share/Game Two/default.xex"
wait_for "found Game Two; shared once the next rescan finds it unchanged" || fail "Game Two wasn't found"
wait_for "now sharing Game Two" || fail "Game Two wasn't shared"
local_games | jq -e '.games | map(.title) | index("Game Two")' >/dev/null || fail "Game Two isn't in /api/local"

# A game still being copied in: its file grows at every rescan, so it isn't shared until it stops.
mkdir -p "$TMP/share/Copying"
for _ in $(seq 1 6); do
    head -c 50000 /dev/urandom >>"$TMP/share/Copying/default.xex"
    sleep 0.6
done
grep -qF "now sharing Copying" "$TMP/server.log" && fail "a game still being copied was shared"
wait_for "now sharing Copying" || fail "the copied game wasn't shared once it stopped changing"

# A game taken away stops being shared; the one left alone keeps its id.
rm -rf "$TMP/share/Game Two"
wait_for "no longer sharing Game Two" || fail "Game Two is still shared after it was taken away"
[ "$(local_games | jq -r '.games[] | select(.title == "Game One") | .id')" = "$ONE" ] || fail "Game One's id changed"
echo "rescan test passed"
