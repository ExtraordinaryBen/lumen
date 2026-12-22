#!/bin/bash
# test-xemu.sh [secs] [tag]: Lumen for the original Xbox, tried in xemu. Builds a hard-disk image with build/ogxbox's dist
# as the dashboard (C:\xboxdash.xbe) and a library of generated games on E:, boots it (real GPU, Vulkan: see
# run-xemu-gpu.sh for the risks), then reads lumen.log and the framebuffer dumps (shot_*.bmp, from a build with
# -DLUMEN_OGXBOX_AUTOTEST=ON) back out of the image as PNGs. docs/BUILDING.md has the setup.
#   BIOS=/path/to/Complex_4627.bin tools/ogxbox/test-xemu.sh 60
set -e
HERE=$(dirname "$(readlink -f "$0")"); ROOT=$(readlink -f "$HERE/../..")
SECS=${1:-60}; TAG=${2:-ogxbox}
DIST=${DIST:-$ROOT/build/ogxbox/dist/Lumen}
[ -f "$DIST/default.xbe" ] || { echo "build it first: docs/BUILDING.md, \"The original Xbox\""; exit 1; }
GAME=$HERE/testgame/bin/default.xbe
[ -f "$GAME" ] || (cd "$HERE/testgame" && make >/dev/null)
"$HERE/make-fixtures.sh" "$ROOT/build/ogxbox/games" "$GAME" >/dev/null
python3 -I "$HERE/make-hdd.py" "$ROOT/build/ogxbox/hdd.qcow2" "$DIST/default.xbe" "$DIST/ui:ui" "$DIST/lib:lib" "$DIST/plugins:plugins" \
    --e "$ROOT/build/ogxbox/games:Games" >/dev/null
HDD=$ROOT/build/ogxbox/hdd.qcow2 NODVD=1 "$HERE/run-xemu-gpu.sh" x "$SECS" "$TAG" || true
OUT=$ROOT/build/xemu/$TAG/out; rm -rf "$OUT"
python3 -I "$HERE/hdd-get.py" "$ROOT/build/xemu/$TAG/hdd.qcow2" "$OUT" >/dev/null
for f in "$OUT"/*.bmp; do [ -f "$f" ] && python3 -I -c "import sys; from PIL import Image; Image.open(sys.argv[1]).save(sys.argv[2])" "$f" "${f%.bmp}.png" && echo "screenshot: ${f%.bmp}.png"; done
python3 -I "$HERE/hdd-get.py" "$ROOT/build/xemu/$TAG/hdd.qcow2" "$OUT" --drive e --dir /Games/LaunchTest launched.txt 2>/dev/null \
    && echo "launch marker: FOUND (Lumen started the test game)" || echo "launch marker: NOT FOUND (the test game never ran)"
echo "---- lumen.log ----"; cat "$OUT/lumen.log" 2>/dev/null || echo "(no log: Lumen never ran)"
