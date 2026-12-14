#!/usr/bin/env bash
# Downloads stopped and carried on, and downloads waiting their turn (docs/GAMESHARE.md): a download stopped by the
# node's end keeps what had come and carries on from it when it's started again; a download asked for while one runs
# is queued, listed and taken out through the control API, and starts when the one before it ends; a download no
# console shares goes to the back of the queue so one that a console shares starts. Needs curl and jq.
set -euo pipefail

LGSD=${1:?lgsd}
for tool in curl jq; do command -v $tool >/dev/null || { echo "SKIP: needs $tool"; exit 77; }; done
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
    for f in "$TMP"/*.log; do
        echo "--- $(basename "$f") ---"
        cat "$f"
    done
    echo "--- last response ---"
    cat "$TMP/body" 2>/dev/null || true
    echo
    echo "queue test failed: $1"
    exit 1
}

L=http://127.0.0.1:49862
call() {
    local method=$1 path=$2
    shift 2
    curl -s -o "$TMP/body" -w '%{http_code}' -X "$method" "$@" "$L$path"
}
expect() {
    local want=$1 got
    shift
    got=$(call "$@") || fail "curl failed: $*"
    [ "$got" = "$want" ] || fail "$* returned $got, expected $want"
}
check() {
    jq -e "$1" "$TMP/body" >/dev/null || fail "response does not satisfy: $1"
}
wait_for() {
    local path=$1 filter=$2 tries=${3:-200}
    for _ in $(seq 1 "$tries"); do
        if [ "$(call GET "$path" 2>/dev/null)" = 200 ] && jq -e "$filter" "$TMP/body" >/dev/null; then
            return 0
        fi
        sleep 0.1
    done
    fail "timed out waiting for $path to satisfy: $filter"
}
wait_log() {
    local file=$1 pattern=$2
    for _ in $(seq 1 200); do
        grep -q "$pattern" "$file" && return 0
        sleep 0.1
    done
    fail "$(basename "$file") never said: $pattern"
}

mkdir -p "$TMP/seed/Small Game" "$TMP/seed/Big Game/media" "$TMP/leech"
head -c 3000000 /dev/urandom >"$TMP/seed/Small Game/default.xex"
head -c 20000000 /dev/urandom >"$TMP/seed/Big Game/default.xex"
head -c 4000000 /dev/urandom >"$TMP/seed/Big Game/media/movie.bik"
SMALL=$("$LGSD" --scan --share "$TMP/seed" | awk '$3 == "Small" {print $1}')
BIG=$("$LGSD" --scan --share "$TMP/seed" | awk '$3 == "Big" {print $1}')
[ -n "$SMALL" ] && [ -n "$BIG" ] || fail "scan did not find both games"
NOBODY=0123456789abcdef0123456789abcdef

"$LGSD" --netdisc-port 0 --name seed --share "$TMP/seed" --udp-port 49850 --tcp-port 49851 --http-port 0 \
    --peer 127.0.0.1:49860 --broadcast 127.0.0.1 --throttle-ms 40 >"$TMP/seed.log" 2>&1 &
PIDS+=($!)
leech() {
    "$LGSD" --netdisc-port 0 --name leech --share "$TMP/leech" --udp-port 49860 --tcp-port 49861 --http-port 49862 \
        --peer 127.0.0.1:49850 --broadcast 127.0.0.1 "$@" >>"$TMP/leech.log" 2>&1 &
    LEECH=$!
    PIDS+=($LEECH)
}

# Stopped partway by the node's end, what had come is kept and noted.
leech
wait_for /api/games '(.games | length) == 2'
expect 200 POST /api/download/start -d "id=$BIG"
wait_for /api/download '.state == "downloading" and .chunks_done >= 30 and .chunks_done < .chunk_count'
kill -TERM "$LEECH"
wait "$LEECH" 2>/dev/null || true
grep -q 'download stopped at [0-9]* of 92 chunks' "$TMP/leech.log" || fail "the node's end didn't note where the download got to"
STOPPED=$(sed -n 's/.*download stopped at \([0-9]*\) of 92 chunks.*/\1/p' "$TMP/leech.log" | tail -1)
[ -d "$TMP/leech/.$BIG.partial" ] || fail "the partial folder went with the node's end"
[ -f "$TMP/leech/.$BIG.progress" ] || fail "no progress note beside the partial folder"

# Started again, it carries on from there, and what it ends with is the game.
leech
wait_for /api/games '(.games | length) == 2'
expect 200 POST /api/download/start -d "id=$BIG"
wait_log "$TMP/leech.log" 'carrying on: [0-9]* of 92 chunks had come before'
RESUMED=$(sed -n 's/.*carrying on: \([0-9]*\) of 92 chunks.*/\1/p' "$TMP/leech.log" | tail -1)
[ "$RESUMED" -gt 0 ] && [ "$RESUMED" -le "$STOPPED" ] || fail "carried on from $RESUMED chunks, having stopped at $STOPPED"
expect 200 GET /api/download
check ".chunks_done >= $RESUMED and .received >= $RESUMED * 262144"

# Asked for while it runs, Small Game waits its turn; taken out and put back through the API.
expect 200 POST /api/download/start -d "id=$SMALL"
check ".queued == 1 and .id == \"$SMALL\" and .title == \"Small Game\""
expect 409 POST /api/download/start -d "id=$SMALL"
check '.error | test("queued already")'
expect 409 POST /api/download/start -d "id=$BIG"
check '.error | test("downloading already")'
expect 200 GET /api/queue
check ".queue | length == 1 and .[0].id == \"$SMALL\" and .[0].size == 3000000"
expect 200 GET /api/status
check '.queued == 1 and .download == "downloading"'
expect 200 POST /api/queue/remove -d "id=$SMALL"
check '.queue | length == 0'
expect 404 POST /api/queue/remove -d "id=$SMALL"
expect 200 POST /api/download/start -d "id=$SMALL"
check '.queued == 1'

# Big Game done, Small Game starts by itself.
wait_log "$TMP/leech.log" 'download complete: .*Big Game'
diff -r "$TMP/seed/Big Game" "$TMP/leech/Big Game" >/dev/null || fail "the carried-on download differs from the game"
[ -e "$TMP/leech/.$BIG.progress" ] && fail "the progress note was left after the download completed"
wait_for /api/download ".id == \"$SMALL\" and .state == \"done\""
diff -r "$TMP/seed/Small Game" "$TMP/leech/Small Game" >/dev/null || fail "the queued download differs"
expect 200 GET /api/queue
check '.queue | length == 0'

# A cancelled download deletes what had come, its note too.
kill -TERM "$LEECH"
wait "$LEECH" 2>/dev/null || true
rm -rf "$TMP/leech/Big Game" "$TMP/leech/Small Game"
leech
wait_for /api/games '(.games | length) == 2 and all(.games[]; .local == false)'
expect 200 POST /api/download/start -d "id=$BIG"
wait_for /api/download '.state == "downloading" and .chunks_done >= 10'
sleep 2.5
[ -f "$TMP/leech/.$BIG.progress" ] || fail "the progress isn't noted as the download runs"
expect 200 POST /api/download/cancel
[ -e "$TMP/leech/.$BIG.partial" ] && fail "the partial folder was left after cancel"
[ -e "$TMP/leech/.$BIG.progress" ] && fail "the progress note was left after cancel"

# A download no console shares goes to the back after 20 s of looking, and the next that one shares starts.
kill -TERM "$LEECH"
wait "$LEECH" 2>/dev/null || true
mv "$TMP/leech.log" "$TMP/leech-before.log"
rm -rf "$TMP/leech/Small Game"
leech --request "$NOBODY" --request "$SMALL"
wait_log "$TMP/leech.log" 'queued Small Game\|queued a game, 1 waiting'
for _ in $(seq 1 300); do
    grep -q 'download complete: .*Small Game' "$TMP/leech.log" && break
    sleep 0.1
done
grep -q 'download complete: .*Small Game' "$TMP/leech.log" || fail "the queued download behind the unshared one didn't run"
grep -q 'no console is sharing the download; Small Game goes first\|no console is sharing the download; the next goes first' \
    "$TMP/leech.log" || fail "the unshared download didn't go to the back of the queue"
# Then the unshared one is looked for again, nothing left waiting.
wait_for /api/download ".id == \"$NOBODY\" and .state == \"searching\""
expect 200 GET /api/queue
check '.queue | length == 0'

echo "queue test passed"
