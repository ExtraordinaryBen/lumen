#!/bin/bash
# run-xemu-gpu.sh <iso> [secs] [tag]: boot an ISO in xemu on the REAL desktop with the Vulkan
# renderer on the real GPU (RADV). RISK: xemu's GL path hung the Radeon and restarted GNOME on
# this machine once; save your work first. A hard timeout kills xemu, but can't stop a GPU hang.
# NODVD=1 boots with no disc (ISO arg can be anything).
# HDD=/path/to.qcow2 overrides the (copied) hard disk image.
# BIOS=/path/to.bin overrides the flash image (default: build/Complex_4627.bin if present, else retail 4627, which gives error 13).
# Output: build/xemu/shot_<tag>.png, log run_<tag>.log.
set -e
HERE=$(dirname "$(readlink -f "$0")"); W=$(readlink -f "$HERE/../..")/build/xemu
E=${EMU_DIR:-$HOME/.local/share/aether-emu/xbox}
NODVD=${NODVD:-}
ISO=$(readlink -f "$1" 2>/dev/null || true); SECS=${2:-30}; TAG=${3:-spike-gpu}
[ -n "$NODVD" ] || [ -f "$ISO" ] || { echo "usage: $0 <iso> [secs] [tag]"; exit 2; }
for f in mcpx_1.0.bin bios_retail_4627.bin xbox_hdd.qcow2 xemu.AppImage; do
    [ -f "$E/$f" ] || { echo "missing $E/$f"; exit 1; }
done

DEFBIOS=$(readlink -f "$HERE/../..")/build/Complex_4627.bin; [ -f "$DEFBIOS" ] || DEFBIOS=$E/bios_retail_4627.bin
U=$W/$TAG
rm -rf "$U"; mkdir -p "$U"; rm -f "$W/shot_$TAG.png"
cp "${HDD:-$E/xbox_hdd.qcow2}" "$U/hdd.qcow2"
cat > "$U/xemu.toml" <<EOT
[general]
show_welcome = false
skip_boot_anim = true

[display]
renderer = 'VULKAN'

[sys.files]
bootrom_path = '$E/mcpx_1.0.bin'
flashrom_path = '${BIOS:-$DEFBIOS}'
eeprom_path = '$U/eeprom.bin'
hdd_path = '$U/hdd.qcow2'
$([ -n "$NODVD" ] || echo "dvd_path = '$ISO'")
EOT

export SDL_VIDEODRIVER=x11 # XWayland, so scrot can capture the window
export VK_ICD_FILENAMES=/usr/share/vulkan/icd.d/radeon_icd.json VK_DRIVER_FILES=/usr/share/vulkan/icd.d/radeon_icd.json
timeout -s KILL $((SECS + 15)) "$E/xemu.AppImage" -config_path "$U/xemu.toml" $([ -n "$NODVD" ] || echo "-dvd_path $ISO") > "$W/run_$TAG.log" 2>&1 &
pid=$!
# Until then, or until the console turns itself off.
for ((t = 0; t < SECS; t++)); do kill -0 $pid 2>/dev/null || break; sleep 1; done
# Screenshots usually fail on Wayland (GNOME denies them; xemu's monitor has no screendump).
gdbus call --session --dest org.gnome.Shell.Screenshot --object-path /org/gnome/Shell/Screenshot \
    --method org.gnome.Shell.Screenshot.Screenshot false false "$W/shot_$TAG.png" >/dev/null 2>&1 \
    || true
kill $pid 2>/dev/null; wait $pid 2>/dev/null || true
[ -f "$W/shot_$TAG.png" ] && echo "$TAG: build/xemu/shot_$TAG.png" || echo "$TAG: ran $SECS s (no screenshot captured; watch the window)"
