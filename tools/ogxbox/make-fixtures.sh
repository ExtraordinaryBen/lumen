#!/bin/bash
# make-fixtures.sh <dir> [real-test-game.xbe]: a games folder for trying the library without a console: one sub-folder per
# title, each with a generated default.xbe (title, ID, a title image in a mix of formats) and a few with cover.png.
# With the XBE built from tools/ogxbox/testgame it also adds "Launch Test", the one that can actually run.
set -e
HERE=$(dirname "$(readlink -f "$0")"); ROOT=$(readlink -f "$HERE/../..")
OUT=${1:?usage: make-fixtures.sh <dir> [launch-test.xbe]}
rm -rf "$OUT"; mkdir -p "$OUT"
MK="python3 -I $HERE/../../tests/xbe/make_xbe.py"
add() { # folder title id format [cover]
    mkdir -p "$OUT/$1"
    $MK "$OUT/$1/default.xbe" "$2" "$3" "$4"
    return 0
}
add Halo "Halo: Combat Evolved" 4D530004 dxt1
add NinjaGaiden "Ninja Gaiden Black" 5443000D argb
add JSRF "Jet Set Radio Future" 5345000A dxt5
add PGR2 "Project Gotham Racing 2" 4D53004B rgb565
add Orta "Panzer Dragoon Orta" 53450007 bmp
add Fable "Fable" 4D53000D dxt1
add Otogi2 "Otogi 2" 46530004 none
add NoName "" 4D530070 argb
[ -n "$2" ] && { mkdir -p "$OUT/LaunchTest"; cp "$2" "$OUT/LaunchTest/default.xbe"; }
ls "$OUT"
