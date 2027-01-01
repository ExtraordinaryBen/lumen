#!/bin/bash
# test-locks.sh: runs locktest/ in xemu, about 30 s: threads of two priorities sharing locks must all keep going
# (port/nxdk/patches/winapi-yield-sleeps.patch). run-xemu-gpu.sh has the risks. Needs NXDK_DIR, as docs/BUILDING.md has it.
set -e
HERE=$(dirname "$(readlink -f "$0")"); ROOT=$(readlink -f "$HERE/../.."); W=$ROOT/build/locktest
export PATH="$NXDK_DIR/bin:$PATH"  # nxdk's Makefile runs its compiler wrappers by name
mkdir -p "$W"; cp "$HERE/locktest/main.c" "$HERE/locktest/Makefile" "$W/"
(cd "$W" && rm -f main.exe bin/default.xbe && make > make.log 2>&1) || { tail "$W/make.log"; exit 1; }
python3 -I "$HERE/make-hdd.py" "$W/hdd.qcow2" "$W/bin/default.xbe" > /dev/null
HDD=$W/hdd.qcow2 NODVD=1 "$HERE/run-xemu-gpu.sh" x "${SECS:-45}" locks > "$W/run.log" 2>&1 || true
rm -rf "$W/out"; python3 -I "$HERE/hdd-get.py" "$ROOT/build/xemu/locks/hdd.qcow2" "$W/out" locks.txt > /dev/null
cat "$W/out/locks.txt"; grep -q '^PASS' "$W/out/locks.txt"
