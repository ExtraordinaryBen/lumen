#!/usr/bin/env bash
# Several consoles at once: one that takes a game slowly and always has its next requests waiting (as a 360 writing to
# its drive does) doesn't keep the node from the others. While it takes the game, a console that joins afterwards finds
# the node, downloads the game whole, and the control API answers promptly.
set -euo pipefail

LGSD=${1:?lgsd}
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
    echo "turns test failed: $1"
    exit 1
}

mkdir -p "$TMP/seed/Shared Game" "$TMP/leech"
head -c 8000001 /dev/urandom >"$TMP/seed/Shared Game/default.xex"
read -r ID _ < <("$LGSD" --scan --share "$TMP/seed" | grep -v '^sharing')

COMMON=(--netdisc-port 0 --broadcast 127.0.0.1)
"$LGSD" "${COMMON[@]}" --name seed --share "$TMP/seed" --udp-port 49820 --tcp-port 49821 --http-port 49822 \
    --peer 127.0.0.1:49825 >"$TMP/seed.log" 2>&1 &
PIDS+=($!)

# The slow one: a small receive buffer, about 2 MB/s, and 64 requests ahead, for as long as the test runs.
cat >"$TMP/slow.py" <<'PY'
import socket, struct, sys, time
game = bytes.fromhex(sys.argv[1])
def packet(kind, body):
    return struct.pack("<4sBBHIQI", b"LGS1", 5, kind, 0, 24 + len(body), 77, 0) + body
for _ in range(100):
    s = socket.socket()
    s.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 32768)
    try:
        s.connect(("127.0.0.1", 49821))
        break
    except ConnectionRefusedError:
        s.close()
        time.sleep(0.1)
s.sendall(packet(0x10, game + struct.pack("<QII", 0, 0, 0)))
ask = packet(0x12, game + struct.pack("<II", 0, 0))
s.sendall(ask * 64)
got = asked = 0
while True:
    data = s.recv(20000)
    if not data:
        sys.exit("dropped")
    got += len(data)
    while got - asked > 262144:
        asked += 262144
        s.sendall(ask)
        print("taken", got, flush=True)
    time.sleep(0.01)
PY
python3 -I "$TMP/slow.py" "$ID" >"$TMP/slow.log" 2>&1 &
SLOW=$!
PIDS+=("$SLOW")
for _ in $(seq 1 100); do
    grep -q taken "$TMP/slow.log" && break
    sleep 0.1
done
grep -q taken "$TMP/slow.log" || fail "the slow console got nothing"

"$LGSD" "${COMMON[@]}" --name leech --share "$TMP/leech" --udp-port 49825 --tcp-port 49826 --http-port 0 \
    --peer 127.0.0.1:49820 --request "$ID" >"$TMP/leech.log" 2>&1 &
PIDS+=($!)
for _ in $(seq 1 200); do
    grep -q '^download complete' "$TMP/leech.log" && break
    sleep 0.1
done
grep -q '^download complete' "$TMP/leech.log" || fail "the second console couldn't download while the first was"
cmp "$TMP/seed/Shared Game/default.xex" "$TMP/leech/Shared Game/default.xex" || fail "the download differs"
python3 -Ic 'import urllib.request as u; u.urlopen("http://127.0.0.1:49822/api/status", timeout=2).read()' ||
    fail "the control API didn't answer"
taken=$(wc -l <"$TMP/slow.log")
sleep 1
kill -0 "$SLOW" 2>/dev/null && [ "$(wc -l <"$TMP/slow.log")" -gt "$taken" ] || fail "the slow console was dropped"
echo "turns test passed"
