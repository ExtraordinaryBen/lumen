#!/bin/bash
# test-share.sh <folder of games> [tag]: an original Xbox game shared from this PC to the original Xbox, in xemu. lgsd shares the
# folder (each game a folder with a default.xbe), as any PC would, on Game Share's own ports, so consoles on the LAN are offered
# the games too. The console downloads the first of them to E:\Games and starts it; then every file is compared with the PC's.
#   PLAY=1 leaves the choosing to you: On the network lists the games, and xemu runs until you close it. Its disk is kept, in
#          build/xemu/<tag>, and used again next time (remove the folder to start afresh).
#   SECS=<n> how long to wait for the download (300); AFTER=<n> how long the game runs before xemu stops (15).
#   SENDERS=2 shares the games from two nodes here, so that the console downloads from both at once.
#   XEMU_ARGS=<args> more arguments for xemu, such as "-gdb tcp:127.0.0.1:1234" to look inside the console.
#   FROM=<address> has that console, which shares the same game, send it alone; the folder here,
#          holding that game alone, is only compared with.
#   PEER=<address> another console to announce to, such as a 360 on the LAN.
# Needs the PC build, build/ogxbox-net and a patched BIOS; run-xemu-gpu.sh has the risks. No other lgsd may be running.
set -e
HERE=$(dirname "$(readlink -f "$0")"); ROOT=$(readlink -f "$HERE/../.."); E=${EMU_DIR:-$HOME/.local/share/aether-emu/xbox}
GAMES=$(readlink -f "${1:?a folder of games}"); TAG=${2:-share}; W=$ROOT/build/xemu/$TAG
DIST=${DIST:-$ROOT/build/ogxbox-net/dist/Lumen}; LGSD=${LGSD:-$ROOT/build/host/gameshare/lgsd}
PEER=${PEER:-$FROM}
BIOS=${BIOS:-$ROOT/build/Complex_4627.bin}
for f in "$DIST/default.xbe" "$LGSD" "$BIOS"; do [ -f "$f" ] || { echo "missing $f: docs/BUILDING.md"; exit 1; }; done
read -r ID SIZE TITLE < <("$LGSD" --scan --system xbox --share "$GAMES" | grep -E '^[0-9a-f]{32} ')
[ -n "$ID" ] || { echo "no games in $GAMES"; exit 1; }
if [ -z "$PLAY" ] || [ ! -f "$W/hdd.qcow2" ]; then
    rm -rf "$W"; mkdir -p "$W/plugins" "$W/empty/Games"
    # The node's own port isn't lgsd's, so that transfers forwarded to it can't be taken for lgsd's. 10.0.2.2 is this PC.
    { echo "gameshare = on"; echo "gameshare_name = xemu"; echo 'gameshare_folder = E:\Games'; echo "gameshare_port = 49710"
      echo "gameshare_peer = 10.0.2.2:49700"; echo "gameshare_peer = 10.0.2.2:49720"; [ -z "$PEER" ] || echo "gameshare_peer = $PEER:49700"; echo "ftp = off"; } > "$W/lumen.ini"
    cp -r "$DIST/plugins/." "$W/plugins/"
    EXTRA=()
    if [ -z "$PLAY" ]; then
        cp -r "$HERE/sharetest" "$W/plugins/"
        python3 -I "$HERE/share.py" "$W" prepare "$ID" "$TITLE" "$SIZE"
        EXTRA=("$W/lumen.db")
    fi
    python3 -I "$HERE/make-hdd.py" "$W/hdd.qcow2" "$DIST/default.xbe" "$DIST/ui:ui" "$DIST/lib:lib" "$W/plugins:plugins" \
        "$DIST/cacert.pem" "$W/lumen.ini" "${EXTRA[@]}" >/dev/null
fi
SHARED=$GAMES; [ -z "$FROM" ] || { SHARED=$W/nothing; mkdir -p "$SHARED"; }
cat > "$W/xemu.toml" <<EOT
[general]
show_welcome = false
skip_boot_anim = true

[input]
auto_bind = false

[input.bindings]
port1_driver = 'usb-xbox-gamepad'
port1 = 'keyboard'

[display]
renderer = 'VULKAN'

[net]
enable = true
backend = 'user'

[sys.files]
bootrom_path = '$E/mcpx_1.0.bin'
flashrom_path = '$BIOS'
eeprom_path = '$W/eeprom.bin'
hdd_path = '$W/hdd.qcow2'
EOT
"$LGSD" --name "$(hostname)" --share "$SHARED" --http-port 49702 > "$W/lgsd.log" 2>&1 &
NODE=$!
if [ "${SENDERS:-1}" = 2 ]; then
    "$LGSD" --name "$(hostname)-2" --share "$GAMES" --udp-port 49720 --tcp-port 49721 --http-port 0 --netdisc-port 0 \
        > "$W/lgsd-2.log" 2>&1 &
    NODE="$NODE $!"
fi
export SDL_VIDEODRIVER=x11 VK_ICD_FILENAMES=/usr/share/vulkan/icd.d/radeon_icd.json VK_DRIVER_FILES=/usr/share/vulkan/icd.d/radeon_icd.json
systemd-run --user --scope -q -p MemoryMax=4G "$E/xemu.AppImage" -config_path "$W/xemu.toml" $XEMU_ARGS > "$W/run.log" 2>&1 &
XEMU=$!
trap 'kill $XEMU $NODE 2>/dev/null; wait 2>/dev/null || true' EXIT
if [ -n "$PLAY" ]; then
    echo "sharing $TITLE and any others in $GAMES; close xemu to stop"
    wait $XEMU || true
    exit 0
fi
START=$(date +%s)
# The console leaves the network as it starts the game.
until grep -q '^peer xemu left' "$W/lgsd.log"; do
    [ $(($(date +%s) - START)) -lt "${SECS:-300}" ] && kill -0 $XEMU 2>/dev/null || { echo "FAIL: it didn't get as far as starting the game"; break; }
    sleep 1
done
echo "$TITLE, $((SIZE / 1048576)) MB: $(($(date +%s) - START)) s from power on to starting"
sleep "${AFTER:-15}"
kill $XEMU 2>/dev/null || true; wait $XEMU 2>/dev/null || true
python3 -I "$HERE/hdd-get.py" "$W/hdd.qcow2" "$W/out" lumen.log >/dev/null || true
echo "---- lumen.log ----"
grep -iE "gameshare|sharetest|launch|FATAL|network:" "$W/out/lumen.log" | tail -25
echo "connections dropped while downloading: $(grep -c 'dropped; its chunks' "$W/out/lumen.log" || true)"
if [ -n "$FROM" ]; then
    for d in "$GAMES"/*/default.xbe; do GAME=$(dirname "$d"); break; done
else
    GAME=$(curl -s "http://127.0.0.1:49702/api/local" | python3 -Ic 'import json, sys
print(next(g["path"] for g in json.load(sys.stdin)["games"] if g["id"] == sys.argv[1]))' "$ID")
fi
python3 -I "$HERE/share.py" "$W" check "$GAME"
