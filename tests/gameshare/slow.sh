#!/usr/bin/env bash
# A slow seeder isn't a hung one: a seeder taking 1.5 s a chunk answers the fourth of the four asked for at once 6 s
# after it was asked, past the 5 s timeout counted from the asking. The download completes without a chunk timing out,
# as a seeder is timed out for going quiet.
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
    for f in seed leech; do
        echo "--- $f log ---"
        cat "$TMP/$f.log" 2>/dev/null || true
    done
    echo "slow seeder test failed: $1"
    exit 1
}

mkdir -p "$TMP/seed/Slow Game" "$TMP/leech"
head -c 1048576 /dev/urandom >"$TMP/seed/Slow Game/default.xex"
read -r ID _ < <("$AGSD" --scan --share "$TMP/seed" | grep -v '^sharing')

COMMON=(--netdisc-port 0 --broadcast 127.0.0.1 --http-port 0)
"$AGSD" "${COMMON[@]}" --name seed --share "$TMP/seed" --udp-port 49800 --tcp-port 49801 --peer 127.0.0.1:49805 \
    --throttle-ms 1500 >"$TMP/seed.log" 2>&1 &
PIDS+=($!)
"$AGSD" "${COMMON[@]}" --name leech --share "$TMP/leech" --udp-port 49805 --tcp-port 49806 --peer 127.0.0.1:49800 \
    --request "$ID" >"$TMP/leech.log" 2>&1 &
PIDS+=($!)

for _ in $(seq 1 200); do
    grep -q '^download complete' "$TMP/leech.log" && break
    sleep 0.1
done
grep -q '^download complete' "$TMP/leech.log" || fail "the download didn't complete"
grep -q 'timed out' "$TMP/leech.log" && fail "a chunk timed out while the seeder was sending"
cmp "$TMP/seed/Slow Game/default.xex" "$TMP/leech/Slow Game/default.xex" || fail "the download differs"
echo "slow seeder test passed"
