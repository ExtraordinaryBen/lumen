#!/usr/bin/env bash
# Drives a downloader entirely through the control API (docs/gameshare/API.md): catalog, errors,
# a full download, a cancelled download and a rescan. Needs curl and jq. The queue and carrying
# on are queue.sh's.
set -euo pipefail

AGSD=${1:?agsd}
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
    for f in seed leech; do
        echo "--- $f log ---"
        cat "$TMP/$f.log" 2>/dev/null || true
    done
    echo "--- last response ---"
    cat "$TMP/body" 2>/dev/null || true
    echo
    echo "api test failed: $1"
    exit 1
}

L=http://127.0.0.1:49762
# call METHOD PATH [curl args...] -> prints the status code, body in $TMP/body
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
    local path=$1 filter=$2
    for _ in $(seq 1 150); do
        if [ "$(call GET "$path")" = 200 ] && jq -e "$filter" "$TMP/body" >/dev/null; then
            return 0
        fi
        sleep 0.1
    done
    fail "timed out waiting for $path to satisfy: $filter"
}

mkdir -p "$TMP/seed/Small Game/media" "$TMP/seed/Big Game" "$TMP/leech"
head -c 3000000 /dev/urandom > "$TMP/seed/Small Game/default.xex"
head -c 12345 /dev/urandom > "$TMP/seed/Small Game/media/title.png"
head -c 24000000 /dev/urandom > "$TMP/seed/Big Game/default.xex"
SMALL=$("$AGSD" --scan --share "$TMP/seed" | awk '$3 == "Small" {print $1}')
BIG=$("$AGSD" --scan --share "$TMP/seed" | awk '$3 == "Big" {print $1}')
[ -n "$SMALL" ] && [ -n "$BIG" ] || fail "scan did not find both games"

"$AGSD" --netdisc-port 0 --name seed --share "$TMP/seed" --udp-port 49750 --tcp-port 49751 \
    --http-port 49752 --peer 127.0.0.1:49760 --broadcast 127.0.0.1 --throttle-ms 30 \
    >"$TMP/seed.log" 2>&1 &
PIDS+=($!)
"$AGSD" --netdisc-port 0 --name leech --share "$TMP/leech" --udp-port 49760 --tcp-port 49761 \
    --http-port 49762 --peer 127.0.0.1:49750 --broadcast 127.0.0.1 \
    >"$TMP/leech.log" 2>&1 &
PIDS+=($!)

wait_for /api/status '.name == "leech"'
check '.protocol == 5 and .games == 0 and .download == "idle"'
if command -v ss >/dev/null; then
    ss -ltnH 'sport = :49762' | grep -q '127.0.0.1:49762' || fail "API is not bound to loopback"
fi

# catalog
wait_for /api/games '(.games | length) == 2'
check "all(.games[]; .seeders == 1 and .local == false and .downloading == false)"
check ".games | map(select(.id == \"$SMALL\"))[0] | .title == \"Small Game\" and .size == 3012345"
expect 200 GET /api/peers
check '.peers | length == 1 and .[0].name == "seed" and .[0].games == 2 and .[0].ip == "127.0.0.1"'
expect 200 GET /api/download
check '.state == "idle" and .id == null'

# errors
expect 400 POST /api/download/start
check '.error | test("hex")'
expect 400 POST /api/download/start -d id=zzz
expect 404 POST /api/download/start -d id=00000000000000000000000000000000
check '.error | test("no console")'
expect 404 GET /nope
expect 405 PUT /api/status
exec 3<>/dev/tcp/127.0.0.1/49762
printf 'garbage\r\n\r\n' >&3
head -c 12 <&3 | grep -q '^HTTP/1.1 400' || fail "malformed request not rejected with 400"
exec 3<&-

# full download, started with a form POST
expect 200 POST /api/download/start -d "id=$SMALL"
check ".id == \"$SMALL\" and .title == \"Small Game\" and .size == 3012345"
check '.state == "searching" or .state == "downloading"'
wait_for /api/download '.state == "done"'
check ".percent == 100 and .received == .size and .size == 3012345 and .error == null"
check '.path | endswith("/Small Game")'
diff -r "$TMP/seed/Small Game" "$TMP/leech/Small Game" >/dev/null || fail "download differs"
expect 200 GET /api/games
check ".games | map(select(.id == \"$SMALL\"))[0] | .local == true"
expect 200 GET /api/local
check ".games | length == 1 and .[0].id == \"$SMALL\" and .[0].files == 2"
expect 409 POST /api/download/start -d "id=$SMALL"
check '.error | test("already in the share")'

# cancelled download, started with GET for script hosts without POST
expect 200 GET "/api/download/start?id=$BIG"
wait_for /api/download '.state == "downloading" and .received > 0 and .rate > 0'
check '.seeders == 1 and .chunk_count == 92 and .eta_s > 0'
expect 409 POST /api/download/start -d "id=$SMALL"
check '.error | test("already in the share")'
expect 409 POST /api/download/start -d "id=$BIG"
check '.error | test("downloading already")'
expect 200 GET /api/games
check ".games | map(select(.id == \"$BIG\"))[0] | .downloading == true"
[ -d "$TMP/leech/.$BIG.partial" ] || fail "partial folder missing during download"
expect 200 POST /api/download/cancel
check '.state == "idle" and .id == null'
[ -e "$TMP/leech/.$BIG.partial" ] && fail "partial folder left after cancel"
expect 200 GET /api/games
check ".games | map(select(.id == \"$BIG\"))[0] | .local == false and .downloading == false"
expect 200 POST /api/download/cancel
check '.state == "idle"'

# rescan picks up a folder added by hand
mkdir -p "$TMP/leech/Added Later"
head -c 1000 /dev/urandom > "$TMP/leech/Added Later/default.xex"
expect 200 POST /api/rescan
check '.games | length == 2 and any(.[]; .title == "Added Later")'
expect 200 GET /api/status
check '.games == 2'

echo "api test passed"
