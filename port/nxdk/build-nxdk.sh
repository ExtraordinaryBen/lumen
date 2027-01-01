#!/bin/bash
# build-nxdk.sh: patches nxdk (patches/README.md) and builds its libraries, optimised, which its own Makefile doesn't do,
# and with lwIP sized for Lumen's FTP and Game Share. nxdk's lwIP allows 4 sockets as shipped; the limits are in
# lwip_defines.txt, which CMakeLists.txt also compiles Lumen with (fd_set's size, among others, follows them). Needs
# NXDK_DIR; run again after changing the patches or flags, and it builds everything anew.
set -eo pipefail
: "${NXDK_DIR:?set NXDK_DIR to your nxdk checkout}"
HERE=$(dirname "$(readlink -f "$0")")
LWIP=$(tr '\n' ' ' < "$HERE/lwip_defines.txt")
OPTIMISE=-O2
STAMP=$NXDK_DIR/lib/lumen-build
WANT="$OPTIMISE $LWIP $(cat "$HERE"/patches/*.patch | sha256sum)"

# apply <folder in nxdk> <patch>: once; one that's in already (nxdk may have taken it since) is left alone.
apply() {
    local patch=$HERE/patches/$2
    cd "$NXDK_DIR/$1"
    if patch -p1 -R -f -s --dry-run < "$patch" > /dev/null 2>&1; then
        return
    fi
    patch -p1 -N -s --dry-run < "$patch" > /dev/null || { echo "$2 doesn't fit this nxdk (patches/README.md)" >&2; exit 1; }
    patch -p1 -N -s --no-backup-if-mismatch < "$patch"
    echo "patched: $2"
}
apply lib/pdclib pdclib-fread.patch
apply lib/pdclib pdclib-fwrite.patch
apply lib/pdclib pdclib-memcpy.patch
apply lib/pdclib pdclib-errno-threads.patch
apply . nxdk-audio.patch
apply . nxdk-net-rx-buffers.patch
apply . nxdk-net-single-netif.patch
apply . winapi-yield-sleeps.patch
apply lib/libcxx libcxx-steady-clock.patch
cd "$HERE"

if [ ! -f "$STAMP" ] || [ "$(cat "$STAMP")" != "$WANT" ]; then
    echo "nxdk's patches or flags changed: building all its libraries"
    rm -f "$STAMP" "$NXDK_DIR/lib/nxdk_net.lib.lumen-flags"
    find "$NXDK_DIR/lib" -name "*.obj" -delete
    # Not xboxkrnl.lib and the like, which aren't made from .obj files.
    (cd "$NXDK_DIR/lib" && rm -f nxdk*.lib winapi.lib winmm.lib xboxrt.lib pdclib.lib pbkit.lib libc++.lib zlib.lib png.lib jpeg.lib \
        freetype.lib SDL2*.lib SDL_ttf.lib)
fi
# nxdk's Makefile runs its compiler wrappers (nxdk-cc ...) by name.
export PATH="$NXDK_DIR/bin:$PATH"
# What Lumen's own build runs: the XBE maker and the shader compilers.
make -C "$NXDK_DIR" -j"$(nproc)" cxbe vp20compiler fp20compiler | tail -2
make -C "$NXDK_DIR" NXDK_ONLY=y NXDK_SDL=y NXDK_CXX=y CFLAGS="$OPTIMISE $LWIP" CXXFLAGS="$OPTIMISE" -j"$(nproc)" | tail -2
for lib in nxdk_net SDL2 pbkit nxdk_automount_d nxdk_usb libc++; do
    [ -f "$NXDK_DIR/lib/$lib.lib" ] || { echo "nxdk's $lib.lib wasn't built" >&2; exit 1; }
done
echo "$WANT" > "$STAMP"
echo "nxdk's libraries are built with: $OPTIMISE $LWIP"
