# Lumen for the original Xbox: nxdk's own toolchain file, plus what its compiler check needs.
#   export NXDK_DIR=$HOME/nxdk        (built once: make -C $NXDK_DIR NXDK_ONLY=y NXDK_SDL=y NXDK_CXX=y)
#   cmake -S . -B build/ogxbox -G Ninja -DCMAKE_TOOLCHAIN_FILE=$PWD/port/nxdk/toolchain.cmake
if(NOT DEFINED ENV{NXDK_DIR})
	message(FATAL_ERROR "Set NXDK_DIR to your nxdk checkout (docs/BUILDING.md).")
endif()
include($ENV{NXDK_DIR}/share/toolchain-nxdk.cmake)
# nxdk's linker makes an XBE-ready .exe, not something CMake's compiler check can run; check by compiling a library.
set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)
