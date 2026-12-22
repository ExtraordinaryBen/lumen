#!/bin/bash
# build-nxdk.sh: builds nxdk's libraries (once) with lwIP sized for Lumen's FTP and Game Share. nxdk's lwIP allows 4 sockets
# as shipped; the limits are in lwip_defines.txt, which CMakeLists.txt also compiles Lumen with (fd_set's size, among
# others, follows them). Needs NXDK_DIR; run again, with the flags changed, to rebuild the network library.
set -e
: "${NXDK_DIR:?set NXDK_DIR to your nxdk checkout}"
HERE=$(dirname "$(readlink -f "$0")")
FLAGS=$(tr '\n' ' ' < "$HERE/lwip_defines.txt")
STAMP=$NXDK_DIR/lib/nxdk_net.lib.lumen-flags
if [ ! -f "$STAMP" ] || [ "$(cat "$STAMP")" != "$FLAGS" ]; then
    echo "lwIP flags changed: rebuilding nxdk's network library"
    find "$NXDK_DIR/lib/net" -name "*.obj" -delete
    rm -f "$NXDK_DIR/lib/nxdk_net.lib"
fi
make -C "$NXDK_DIR" NXDK_ONLY=y NXDK_SDL=y NXDK_CXX=y CFLAGS="$FLAGS" -j"$(nproc)" main.exe >/dev/null 2>&1 || true
make -C "$NXDK_DIR" NXDK_ONLY=y NXDK_SDL=y NXDK_CXX=y CFLAGS="$FLAGS" -j"$(nproc)" "$NXDK_DIR/lib/nxdk_net.lib" 2>&1 | tail -2
echo "$FLAGS" > "$STAMP"
echo "nxdk's libraries are built with: $FLAGS"
