#!/bin/bash
# run.sh <test_xbe>: makes the fixture XBEs, then runs the test on them.
set -e
HERE=$(dirname "$(readlink -f "$0")"); F=$(mktemp -d); trap 'rm -rf "$F"' EXIT
MK="python3 -I $HERE/make_xbe.py"
$MK "$F/argb.xbe" "Argb Game" 4D530001 argb
$MK "$F/rgb565.xbe" "Rgb565 Game" 4D530002 rgb565
$MK "$F/dxt1.xbe" "Dxt1 Game" 4D530003 dxt1
$MK "$F/dxt5.xbe" "Dxt5 Game" 4D530004 dxt5
$MK "$F/bmp.xbe" "Bmp Game" 4D530007 bmp
$MK "$F/none.xbe" "No Icon" 4D530005 none
$MK "$F/unicode.xbe" $'Café ゲーム' 4D530006 none
echo "not an xbe" > "$F/notxbe.bin"
"$1" "$F"
