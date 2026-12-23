#!/bin/bash
# ogxbox.sh deps|nxdk|build: builds default.xbe on a clean Arch Linux, as root, for .github/workflows/consoles.yml.
#   deps   the packages, by pacman
#   nxdk   nxdk and its libraries, into $WORK/nxdk; the workflow keeps them
#   build  Lumen, into build/ci-ogxbox/dist/Lumen
# The workflow's cache of nxdk is keyed on this file and port/nxdk's, so changing NXDK_COMMIT rebuilds it.
set -euo pipefail
NXDK_COMMIT=112f0f4a52076a6db1f8f67c6ca7b118cc9341e9
WORK=${WORK:-/opt/lumen-ci}
LUMEN=$(cd "$(dirname "$0")/../.." && pwd)
export NXDK_DIR=$WORK/nxdk

case "${1:-}" in
deps)
	pacman -Syu --noconfirm --needed base-devel git clang llvm lld cmake ninja python
	;;
nxdk)
	[ -d "$NXDK_DIR/.git" ] || git init -q "$NXDK_DIR"
	git -C "$NXDK_DIR" remote add origin https://github.com/XboxDev/nxdk.git 2>/dev/null || true
	git -C "$NXDK_DIR" fetch -q --depth 1 origin "$NXDK_COMMIT"
	git -C "$NXDK_DIR" checkout -q --detach FETCH_HEAD
	git -C "$NXDK_DIR" submodule update -q --init --recursive --depth 1 --jobs 4
	"$LUMEN/port/nxdk/build-nxdk.sh"
	;;
build)
	cmake -S "$LUMEN" -B "$LUMEN/build/ci-ogxbox" -G Ninja -DCMAKE_TOOLCHAIN_FILE="$LUMEN/port/nxdk/toolchain.cmake"
	cmake --build "$LUMEN/build/ci-ogxbox"
	[ "$(head -c 4 "$LUMEN/build/ci-ogxbox/dist/Lumen/default.xbe")" = XBEH ]
	ls -l "$LUMEN/build/ci-ogxbox/dist/Lumen"
	;;
*)
	echo "usage: ogxbox.sh deps|nxdk|build" >&2
	exit 2
	;;
esac
