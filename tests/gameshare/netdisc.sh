#!/usr/bin/env bash
# Net Disc's server in lgsd, through netdisc.py: NetISO's protocol, as a console's virtual disc drive speaks it.
#   netdisc.sh <lgsd>
set -uo pipefail
LGSD=${1:?lgsd}
TMP=$(mktemp -d)
PID=""
trap '[ -n "$PID" ] && kill "$PID" 2>/dev/null; rm -rf "$TMP"' EXIT
mkdir -p "$TMP/share/More/Deeper"
# Two ISOs whose bytes netdisc.py can work out: byte o is (o * 7 + seed + o / 2048) & 255.
python3 - "$TMP/share" <<'PY'
import os, sys
share = sys.argv[1]
for path, size, seed in (("Alpha Game.iso", 3 << 20, 0), ("More/Deeper/Beta Game.ISO", 1 << 20, 1)):
    data = bytearray(size)
    for o in range(size):
        data[o] = (o * 7 + seed + (o >> 11)) & 0xFF
    open(os.path.join(share, path), "wb").write(data)
open(os.path.join(share, "notes.txt"), "w").write("not an ISO\n")
PY
"$LGSD" --name server --share "$TMP/share" --udp-port 49950 --tcp-port 49951 --http-port 0 --netdisc-port 49952 \
	--broadcast 127.0.0.1 >"$TMP/lgsd.log" 2>&1 &
PID=$!
for _ in $(seq 50); do grep -q "net disc: serving" "$TMP/lgsd.log" && break; sleep 0.1; done
python3 "$(dirname "$0")/netdisc.py" 49952 "$TMP/share"
status=$?
grep -q "net disc: serving 2 ISO(s) on tcp 49952" "$TMP/lgsd.log" && echo "PASS: lgsd logs what it serves" ||
	{ echo "FAIL: lgsd logs what it serves"; status=1; }
grep -q "net disc: mounted Alpha Game.iso" "$TMP/lgsd.log" && echo "PASS: and each mount" ||
	{ echo "FAIL: and each mount"; status=1; }
[ $status -ne 0 ] && cat "$TMP/lgsd.log"
exit $status
