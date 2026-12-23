#!/bin/bash
# build-nxdk.sh: builds nxdk's libraries (once) with lwIP sized for Lumen's FTP and Game Share. nxdk's lwIP allows 4 sockets
# as shipped; the limits are in lwip_defines.txt, which CMakeLists.txt also compiles Lumen with (fd_set's size, among
# others, follows them). Needs NXDK_DIR; run again, with the flags changed, to rebuild the network library.
set -eo pipefail
: "${NXDK_DIR:?set NXDK_DIR to your nxdk checkout}"
HERE=$(dirname "$(readlink -f "$0")")
FLAGS=$(tr '\n' ' ' < "$HERE/lwip_defines.txt")
STAMP=$NXDK_DIR/lib/nxdk_net.lib.lumen-flags
if [ ! -f "$STAMP" ] || [ "$(cat "$STAMP")" != "$FLAGS" ]; then
    echo "lwIP flags changed: rebuilding nxdk's network library"
    find "$NXDK_DIR/lib/net" -name "*.obj" -delete
    rm -f "$NXDK_DIR/lib/nxdk_net.lib"
fi
# nxdk's Makefile runs its compiler wrappers (nxdk-cc ...) by name.
export PATH="$NXDK_DIR/bin:$PATH"
# What Lumen's own build runs: the XBE maker and the shader compilers.
make -C "$NXDK_DIR" -j"$(nproc)" cxbe vp20compiler fp20compiler | tail -2
make -C "$NXDK_DIR" NXDK_ONLY=y NXDK_SDL=y NXDK_CXX=y CFLAGS="$FLAGS" -j"$(nproc)" | tail -2
for lib in nxdk_net SDL2 pbkit nxdk_automount_d nxdk_usb libc++; do
    [ -f "$NXDK_DIR/lib/$lib.lib" ] || { echo "nxdk's $lib.lib wasn't built" >&2; exit 1; }
done
echo "$FLAGS" > "$STAMP"
echo "nxdk's libraries are built with: $FLAGS"
