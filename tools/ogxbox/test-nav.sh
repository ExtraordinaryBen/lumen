#!/bin/bash
# test-nav.sh [tag]: how smoothly the covers scroll on the original Xbox, in xemu: 40 games with covers of the size the archive
# has, gone along, back and along again by a build with -DLUMEN_OGXBOX_NAVTEST=ON (build/ogxbox-nav). Twice: with the cover
# cache empty, then filled. Prints the log's "frames:" lines, one for each five seconds. run-xemu-gpu.sh has the risks.
#   COVERS=<folder of cover images> BIOS=/path/to/Complex_4627.bin tools/ogxbox/test-nav.sh
set -e
HERE=$(dirname "$(readlink -f "$0")"); ROOT=$(readlink -f "$HERE/../..")
TAG=${1:-nav}; W=$ROOT/build/xemu/$TAG-files; DIST=${DIST:-$ROOT/build/ogxbox-nav/dist/Lumen}
[ -f "$DIST/default.xbe" ] || { echo "build it first: docs/BUILDING.md"; exit 1; }
rm -rf "$W"; mkdir -p "$W/Games" "$W/covers"
python3 -I - "$W" "${COVERS:-}" "$ROOT/tests/xbe/make_xbe.py" <<'PY'
import glob, os, subprocess, sys
from PIL import Image, ImageEnhance, ImageFilter
import random
work, covers, make = sys.argv[1:4]
sources = sorted(glob.glob(covers + "/*.jpg")) if covers else []
random.seed(1)
for i in range(40):
    folder = "%s/Games/Game%02d" % (work, i)
    os.makedirs(folder)
    name, title = "Game number %02d" % i, "%08X" % (0x4D53A000 + i)
    subprocess.run([sys.executable, "-I", make, folder + "/default.xbe", name, title, "dxt1"], check=True, stdout=subprocess.DEVNULL)
    if sources:
        image = Image.open(sources[i % len(sources)]).convert("RGB")
    else:
        image = Image.effect_noise((110, 150), 90).convert("RGB").filter(ImageFilter.GaussianBlur(2))
    image = ImageEnhance.Color(image.resize((440, 600))).enhance(random.uniform(0.3, 1.8))
    image.save("%s/covers/%s.jpg" % (work, title), quality=90)
PY
printf 'ftp = off\ngames_view = covers\n' > "$W/lumen.ini"
python3 -I "$HERE/make-hdd.py" "$W/hdd.qcow2" "$DIST/default.xbe" "$DIST/ui:ui" "$DIST/lib:lib" "$W/covers:covers" "$W/lumen.ini" --e "$W/Games:Games" >/dev/null
HDD=$W/hdd.qcow2
for run in empty filled; do
	HDD=$HDD NODVD=1 "$HERE/run-xemu-gpu.sh" x "${SECS:-38}" "$TAG-$run" >/dev/null || true
	HDD=$ROOT/build/xemu/$TAG-$run/hdd.qcow2
	rm -rf "$W/$run"; python3 -I "$HERE/hdd-get.py" "$HDD" "$W/$run" lumen.log >/dev/null || true
	echo "---- cover cache $run ----"
	# The log is added to: this run's part starts at its line about the games.
	awk '/\] start$/ {n=NR} {l[NR]=$0} END {for (i=n;i<=NR;i++) print l[i]}' "$W/$run/lumen.log" 2>/dev/null | grep -E "frames:|slow|FATAL|library: .* games" || echo "(no log)"
done
