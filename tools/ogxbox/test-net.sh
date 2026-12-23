#!/bin/bash
# test-net.sh [ftp|gameshare|luasocket|http|clock] [tag]: the network on the original Xbox, in xemu: boots Lumen with FTP on and xemu's NAT networking, forwards the
# host's port 2121 to the guest's 21 (and each passive data port) through xemu's monitor, runs a real FTP session (ftp_test.py), then stops xemu cleanly
# and reads lumen.log out of the disk image. Same risks and requirements as run-xemu-gpu.sh; BIOS=... picks the BIOS.
set -e
HERE=$(dirname "$(readlink -f "$0")"); ROOT=$(readlink -f "$HERE/../..")
WHAT=${1:-ftp}; TAG=${2:-net-$WHAT}; W=$ROOT/build/xemu/$TAG; E=${EMU_DIR:-$HOME/.local/share/aether-emu/xbox}
# Without the self-test, which launches a game (and so stops FTP) a few seconds in: cmake -B build/ogxbox-net ... -DLUMEN_OGXBOX_AUTOTEST=OFF
DIST=${DIST:-$ROOT/build/ogxbox-net/dist/Lumen}
[ -f "$DIST/default.xbe" ] || { echo "build it first: docs/BUILDING.md"; exit 1; }
rm -rf "$W"; mkdir -p "$W"
GAME=$HERE/testgame/bin/default.xbe
[ -f "$GAME" ] || (cd "$HERE/testgame" && make >/dev/null)
"$HERE/make-fixtures.sh" "$ROOT/build/ogxbox/games" "$GAME" >/dev/null
case "$WHAT" in
ftp) printf 'ftp = on\n' > "$W/lumen.ini" ;;
# 10.0.2.2 is the host as xemu's NAT shows it; the node announces to it directly, as a LAN that drops broadcasts needs.
gameshare) printf 'gameshare = on\ngameshare_name = Xbox test\ngameshare_folder = E:\\Games\ngameshare_peer = 10.0.2.2\nftp = off\n' > "$W/lumen.ini" ;;
http) printf 'ftp = off\n' > "$W/lumen.ini"; mkdir -p "$W/plugins"; cp -r "$DIST/plugins/." "$W/plugins/"; cp -r "$HERE/httptest" "$W/plugins/httptest" ;;
luasocket) printf 'ftp = off\n' > "$W/lumen.ini"; mkdir -p "$W/plugins"; cp -r "$DIST/plugins/." "$W/plugins/"; cp -r "$HERE/socktest" "$W/plugins/socktest" ;;
clock) printf 'ftp = off\n' > "$W/lumen.ini"; mkdir -p "$W/plugins"; cp -r "$DIST/plugins/clock" "$W/plugins/"; cp -r "$HERE/clocktest" "$W/plugins/clocktest"
    sed -i 's/^local SERVERS = .*/local SERVERS = { "10.0.2.2:49923" }/' "$W/plugins/clock/main.lua" ;;
*) echo "usage: $0 [ftp|gameshare|luasocket|http|clock] [tag]"; exit 2 ;;
esac
case "$WHAT" in luasocket|http|clock) PLUGINS=$W/plugins ;; esac
python3 -I "$HERE/make-hdd.py" "$W/hdd.qcow2" "$DIST/default.xbe" "$DIST/ui:ui" "$DIST/lib:lib" "${PLUGINS:-$DIST/plugins}:plugins" "$DIST/cacert.pem" "$W/lumen.ini" \
    --e "$ROOT/build/ogxbox/games:Games" >/dev/null
BIOS_FILE=${BIOS:-$ROOT/build/Complex_4627.bin}
cat > "$W/xemu.toml" <<EOT
[general]
show_welcome = false
skip_boot_anim = true

[display]
renderer = 'VULKAN'

[net]
enable = true
backend = 'user'

[sys.files]
bootrom_path = '$E/mcpx_1.0.bin'
flashrom_path = '$BIOS_FILE'
eeprom_path = '$W/eeprom.bin'
hdd_path = '$W/hdd.qcow2'
EOT
export SDL_VIDEODRIVER=x11 VK_ICD_FILENAMES=/usr/share/vulkan/icd.d/radeon_icd.json VK_DRIVER_FILES=/usr/share/vulkan/icd.d/radeon_icd.json
"$E/xemu.AppImage" -config_path "$W/xemu.toml" -monitor unix:"$W/mon.sock",server,nowait > "$W/run.log" 2>&1 &
XPID=$!
trap 'kill $XPID 2>/dev/null; wait $XPID 2>/dev/null || true' EXIT
set +e
python3 -I "$HERE/${WHAT}_test.py" "$W/mon.sock" 2121
RESULT=$?
set -e
kill $XPID 2>/dev/null || true; wait $XPID 2>/dev/null || true; trap - EXIT
OUT=$W/out; rm -rf "$OUT"
python3 -I "$HERE/hdd-get.py" "$W/hdd.qcow2" "$OUT" lumen.log >/dev/null 2>&1 || true
echo "---- lumen.log (network, FTP) ----"
grep -i "PASS\|FAIL\|SKIP\|network\|ftp\|gameshare\|game share\|address\|FATAL" "$OUT/lumen.log" 2>/dev/null | head -20 || echo "(no log)"
exit $RESULT
