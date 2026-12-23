#!/bin/bash
# xbox360.sh deps|toolchain|build: builds lumen.xex on a clean Debian 13 (trixie), as root, for .github/workflows/consoles.yml.
#   deps       the packages, by apt
#   toolchain  xsdk's cross GCC, into $WORK/xsdk-gcc: most of an hour on GitHub's machines, so the workflow keeps it
#   build      xsdk's runtime and shader compiler, then Lumen, into build/ci-xbox360/dist/Lumen
# The workflow's cache of the toolchain is keyed on this file, so changing XSDK_COMMIT rebuilds it.
set -euo pipefail
XSDK_COMMIT=9e6de98f6b5d737bce0fecd2864edae94bdd2637
WORK=${WORK:-/opt/lumen-ci}
LUMEN=$(cd "$(dirname "$0")/../.." && pwd)
XSDK=$WORK/xsdk
export PREFIX=$WORK/xsdk-gcc

get_xsdk() {
	[ -d "$XSDK/.git" ] || git init -q "$XSDK"
	git -C "$XSDK" fetch -q --depth 1 https://github.com/xenosworks/xsdk.git "$XSDK_COMMIT"
	git -C "$XSDK" checkout -q --detach FETCH_HEAD
}

case "${1:-}" in
deps)
	apt-get update -q
	apt-get install -qy --no-install-recommends build-essential bison flex texinfo libgmp-dev libmpfr-dev libmpc-dev curl \
		ca-certificates xz-utils patch python3 cmake ninja-build git glslang-tools zstd
	;;
toolchain)
	get_xsdk
	if ! WORK="$WORK/xsdk-gcc-work" bash "$XSDK/tools/toolchain/build.sh"; then
		tail -n 40 "$WORK"/xsdk-gcc-work/logs/*-make.log
		exit 1
	fi
	# The compilers' own debug information is most of their 1.5 GB.
	find "$PREFIX/bin" "$PREFIX/libexec" -type f -exec sh -c 'file=$1; head -c 4 "$file" | grep -q ELF && strip "$file"' _ {} \; || true
	rm -rf "$WORK/xsdk-gcc-work"
	"$PREFIX/bin/powerpc-xsdk-elf-gcc" --version | head -1
	du -sh "$PREFIX"
	;;
build)
	get_xsdk
	make -C "$XSDK" -j"$(nproc)" TOOLCHAIN="$PREFIX/bin/powerpc-xsdk-elf-" build/libxsdk.a build/host/libxsc.so
	cmake -S "$LUMEN" -B "$LUMEN/build/ci-xbox360" -G Ninja -DCMAKE_TOOLCHAIN_FILE="$XSDK/cmake/xsdk.cmake" \
		-DXSDK_TOOLCHAIN="$PREFIX" -DCMAKE_BUILD_TYPE=RelWithDebInfo
	cmake --build "$LUMEN/build/ci-xbox360"
	[ "$(head -c 4 "$LUMEN/build/ci-xbox360/dist/Lumen/lumen.xex")" = XEX2 ]
	ls -l "$LUMEN/build/ci-xbox360/dist/Lumen"
	;;
*)
	echo "usage: xbox360.sh deps|toolchain|build" >&2
	exit 2
	;;
esac
