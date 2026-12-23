#!/bin/bash
# test-music.sh [tag]: the music player's sound on the original Xbox, in xemu: an album of a WAV, an MP3, a FLAC and an Ogg Vorbis
# file, each with its own tones, in E:\Music, played by a build with -DLUMEN_OGXBOX_MUSICTEST=ON (build/ogxbox-music) while
# xemu writes its sound to a file, which music_check.py measures. It pauses once, and starts a game while a fifth plays. Needs ffmpeg and numpy; run-xemu-gpu.sh has the risks.
#   BIOS=/path/to/Complex_4627.bin tools/ogxbox/test-music.sh
set -e
HERE=$(dirname "$(readlink -f "$0")"); ROOT=$(readlink -f "$HERE/../..")
TAG=${1:-music}; W=$ROOT/build/xemu/$TAG; E=${EMU_DIR:-$HOME/.local/share/aether-emu/xbox}
DIST=${DIST:-$ROOT/build/ogxbox-music/dist/Lumen}
[ -f "$DIST/default.xbe" ] || { echo "build it first: docs/BUILDING.md"; exit 1; }
rm -rf "$W"; mkdir -p "$W/Music/Tones"
tone() { # left right rate file, codec options; $LONG seconds
	local l=$1 r=$2 rate=$3 file=$4; shift 4
	ffmpeg -v error -y -f lavfi -i "aevalsrc=0.25*sin(2*PI*$l*t)|0.25*sin(2*PI*$r*t):s=$rate:d=${LONG:-4}" "$@" "$W/Music/Tones/$file"
}
tone 440 660 44100 "01 - Wav.wav"
tone 550 880 44100 "02 - Mp3.mp3" -b:a 192k
tone 700 1100 48000 "03 - Flac.flac"
tone 330 495 22050 "04 - Ogg.ogg" -c:a libvorbis
LONG=30 tone 220 220 44100 "05 - Long.mp3" -b:a 192k
GAME=$HERE/testgame/bin/default.xbe
[ -f "$GAME" ] || (cd "$HERE/testgame" && make >/dev/null)
mkdir -p "$W/Games/LaunchTest"; cp "$GAME" "$W/Games/LaunchTest/default.xbe"
printf 'ftp = off\n' > "$W/lumen.ini"
python3 -I "$HERE/make-hdd.py" "$W/hdd.qcow2" "$DIST/default.xbe" "$DIST/ui:ui" "$DIST/lib:lib" "$W/lumen.ini" --e "$W/Music:Music" --e "$W/Games:Games" >/dev/null
cat > "$W/xemu.toml" <<EOT
[general]
show_welcome = false
skip_boot_anim = true

[display]
renderer = 'VULKAN'

[sys.files]
bootrom_path = '$E/mcpx_1.0.bin'
flashrom_path = '${BIOS:-$ROOT/build/Complex_4627.bin}'
eeprom_path = '$W/eeprom.bin'
hdd_path = '$W/hdd.qcow2'
EOT
export SDL_VIDEODRIVER=x11 VK_ICD_FILENAMES=/usr/share/vulkan/icd.d/radeon_icd.json VK_DRIVER_FILES=/usr/share/vulkan/icd.d/radeon_icd.json
timeout -s KILL 70 "$E/xemu.AppImage" -config_path "$W/xemu.toml" -audio "driver=wav,path=$W/sound.wav" > "$W/run.log" 2>&1 &
XPID=$!
sleep "${SECS:-46}"
kill $XPID 2>/dev/null || true; wait $XPID 2>/dev/null || true
python3 -I "$HERE/hdd-get.py" "$W/hdd.qcow2" "$W/out" >/dev/null || true
for f in "$W/out"/*.bmp; do [ -f "$f" ] && python3 -I -c "import sys; from PIL import Image; Image.open(sys.argv[1]).save(sys.argv[2])" "$f" "${f%.bmp}.png" && echo "screenshot: ${f%.bmp}.png"; done
echo "---- lumen.log ----"; grep -i "music\|audio\|frames\|slow\|FATAL" "$W/out/lumen.log" || echo "(no log)"
echo "---- the sound ----"; python3 -I "$HERE/music_check.py" "$W/sound.wav" || RESULT=1
if python3 -I "$HERE/hdd-get.py" "$W/hdd.qcow2" "$W/out" --drive e --dir /Games/LaunchTest launched.txt >/dev/null 2>&1; then
	echo "PASS: a game starts while music plays"
else
	echo "FAIL: the game never ran"; RESULT=1
fi
exit ${RESULT:-0}
