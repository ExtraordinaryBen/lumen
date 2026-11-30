#!/usr/bin/env bash
# Phase 1: two seeders share a multi-file game folder; a leecher downloads it from both.
# One seeder is killed mid-transfer, so the leecher must requeue its chunks and finish
# from the other.
# Phase 2: the first leecher now seeds the game. A second leecher downloads from it and
# the original seeder; one of them is frozen (SIGSTOP), so its requests must time out and
# move to the other.
set -euo pipefail

AGSD=${1:?agsd}
TMP=$(mktemp -d)
PIDS=()
cleanup() {
    for pid in "${PIDS[@]}"; do
        kill -CONT "$pid" 2>/dev/null || true
        kill "$pid" 2>/dev/null || true
    done
    wait 2>/dev/null || true
    rm -rf "$TMP"
}
trap cleanup EXIT

fail() {
    for f in seed-a seed-c leech leech2; do
        echo "--- $f log ---"
        cat "$TMP/$f.log" 2>/dev/null || true
    done
    echo "discovery transfer test failed: $1"
    exit 1
}

GAME="$TMP/share-a/Game One"
mkdir -p "$GAME/Media/Videos" "$GAME/Content/0000000000000000/4D5307E6/00007000" \
    "$TMP/share-b" "$TMP/share-c"
head -c 700001 /dev/urandom > "$GAME/default.xex"
: > "$GAME/empty.txt"
head -c 15000017 /dev/urandom > "$GAME/Media/Videos/intro.bmv"
head -c 9123457 /dev/urandom > "$GAME/Content/0000000000000000/4D5307E6/00007000/ABCDEF01"
cp -r "$GAME" "$TMP/share-c/"

read -r ID _ < <("$AGSD" --scan --share "$TMP/share-a" | grep -v '^sharing')
read -r ID_C _ < <("$AGSD" --scan --share "$TMP/share-c" | grep -v '^sharing')
[ "$ID" = "$ID_C" ] || fail "identical folders produced different ids"

COMMON=(--broadcast 127.0.0.1 --throttle-ms 30 --http-port 0)
"$AGSD" --netdisc-port 0 --name seed-a --share "$TMP/share-a" --udp-port 49710 --tcp-port 49711 \
    --peer 127.0.0.1:49720 --peer 127.0.0.1:49730 "${COMMON[@]}" >"$TMP/seed-a.log" 2>&1 &
PIDS+=($!)
"$AGSD" --netdisc-port 0 --name seed-c --share "$TMP/share-c" --udp-port 49730 --tcp-port 49731 \
    --peer 127.0.0.1:49720 --peer 127.0.0.1:49710 "${COMMON[@]}" >"$TMP/seed-c.log" 2>&1 &
SEED_C=$!
PIDS+=($SEED_C)
"$AGSD" --netdisc-port 0 --name leech --share "$TMP/share-b" --udp-port 49720 --tcp-port 49721 \
    --peer 127.0.0.1:49710 --peer 127.0.0.1:49730 "${COMMON[@]}" \
    --request "$ID" >"$TMP/leech.log" 2>&1 &
PIDS+=($!)

killed=0
for _ in $(seq 1 300); do
    if [ "$killed" = 0 ] && grep -q '^receiving' "$TMP/leech.log"; then
        sleep 0.3
        kill -9 "$SEED_C"
        { wait "$SEED_C"; } 2>/dev/null || true
        killed=1
    fi
    if grep -q '^download complete' "$TMP/leech.log"; then
        break
    fi
    sleep 0.1
done

grep -q '^download complete' "$TMP/leech.log" || fail "download did not complete"
[ "$killed" = 1 ] || fail "transfer finished before a seeder could be killed"
grep -q 'dropped; its chunks are requeued' "$TMP/leech.log" || fail "seeder drop not handled"
diff -r "$GAME" "$TMP/share-b/Game One" >/dev/null || fail "downloaded folder differs"
[ -f "$TMP/share-b/Game One/empty.txt" ] || fail "empty file missing"
ls -A "$TMP/share-b" | grep -q '\.partial$' && fail "partial folder left behind"
read -r ID_B _ < <("$AGSD" --scan --share "$TMP/share-b" | grep -v '^sharing')
[ "$ID" = "$ID_B" ] || fail "downloaded game has a different id"

mkdir -p "$TMP/share-d"
"$AGSD" --netdisc-port 0 --name leech2 --share "$TMP/share-d" --udp-port 49740 --tcp-port 49741 \
    --peer 127.0.0.1:49710 --peer 127.0.0.1:49720 --broadcast 127.0.0.1 --http-port 0 \
    --request "$ID" >"$TMP/leech2.log" 2>&1 &
PIDS+=($!)
SEED_A=${PIDS[0]}

stopped=0
for _ in $(seq 1 300); do
    if [ "$stopped" = 0 ] && grep -q '^receiving' "$TMP/leech2.log"; then
        sleep 0.3
        kill -STOP "$SEED_A"
        stopped=1
    fi
    if grep -q '^download complete' "$TMP/leech2.log"; then
        break
    fi
    sleep 0.1
done

grep -q 'found .* on 2 seeder' "$TMP/leech2.log" || fail "downloaded game was not re-shared"
grep -q '^download complete' "$TMP/leech2.log" || fail "second download did not complete"
grep -q 'timed out on seeder' "$TMP/leech2.log" || fail "frozen seeder did not time out"
diff -r "$GAME" "$TMP/share-d/Game One" >/dev/null || fail "second download differs"

echo "discovery transfer test passed"
