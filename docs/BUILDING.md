# Building Lumen

## On a PC (lumen_host and the tests)

A C compiler with C23's `#embed` and a C++20 compiler (GCC 15 or Clang 19), CMake 3.25 and Ninja:

```bash
cmake -S . -B build/host -G Ninja && cmake --build build/host
ctest --test-dir build/host --output-on-failure -j6
```

The host tests (`tests/run_host.sh`) are four ctest tests, `host_main`, `host_discs`, `host_network` and
`host_music`, so `-j` runs them side by side: about two minutes in all, `host_network` the longest. The script still
runs whole on its own, or one part with `LUMEN_HOST_PART=<part>`.

For the sanitizers: add `-DCMAKE_BUILD_TYPE=Debug -DCMAKE_C_FLAGS="-fsanitize=address,undefined"
-DCMAKE_CXX_FLAGS="-fsanitize=address,undefined"`; the tests fail on any report.

`lumen_host` can also draw the UI in software and save it, for checking the look without a window:

```bash
build/host/lumen_host --base build/host/dist/Lumen a wait:300 shot:/tmp/games.png
```

With SDL3 installed (Arch: `sdl3`; Debian and Ubuntu: `libsdl3-dev`), it also builds `lumen_sdl`, Lumen in a window,
plugins and all, to play with the keyboard or a gamepad (docs/UI.md has the keys). It uses `dist/Lumen` beside it;
games go in its `games/` folder, or in folders named by `scan =` lines in its `lumen.ini`. For timings that mean
anything, build it without the sanitizers:

```bash
cmake -S . -B build/release -G Ninja -DCMAKE_BUILD_TYPE=Release && cmake --build build/release
build/release/lumen_sdl
```

Under the sanitizers, LeakSanitizer reports leaks inside SDL's window decorations (GTK, fontconfig) at exit; they
aren't Lumen's. `ASAN_OPTIONS=detect_leaks=0` quietens them.

## For the console (lumen.xex)

1. xsdk and its GCC toolchain, as xsdk's docs/GETTING_STARTED.md says. Lumen was built against xsdk commit
   `9e6de98`, its toolchain at `~/xsdk-gcc`. `make build/libxsdk.a` in xsdk builds the runtime titles link.
2. Configure with xsdk's toolchain file:

   ```bash
   cmake -S . -B build/xbox -G Ninja -DCMAKE_TOOLCHAIN_FILE=$HOME/xsdk/cmake/xsdk.cmake \
     -DCMAKE_BUILD_TYPE=RelWithDebInfo
   cmake --build build/xbox
   ```

   `build/xbox/dist/Lumen` is the folder to copy to the console: `lumen.xex`, `ui\`, `lib\` and `plugins\`.
   Once Lumen is on the console with a `dev.txt` beside it, `python3 tools/deploy.py <address> --token <token>` sends
   each new build over the network and starts it (docs/CONSOLE.md, "Working over the network").
   The build also prints a few `xenia_scan` lines: instructions the Xenia emulator gets wrong, which matter only in
   Xenia.
3. The UI's shaders are compiled at build time by xsdk's `tools/build_shaders.py`, which needs xsdk's shader
   compiler built for the PC: `make build/host/libxsc.so` in xsdk.

## Third-party code

`third_party/` holds, exactly as released:

- Lua 5.4.7: sha256 `9fbf5e28ef86c69858f6d3d34eccc32e911c1a28b4120ff3e84aaa70cfbf1e30`, from lua.org.
- LuaSocket 3.1.0: the v3.1.0 tag from GitHub.
- RmlUi 6.3: the 6.3 tag's archive from GitHub, sha256
  `d977298bb6147610e5984d5db85ddf284020d655a8713913f6982074f1dbdede`. CMake builds only its core, with
  `RMLUI_FONT_ENGINE=none`. It compiles for xsdk unchanged.
- SQLite 3.54.1: the amalgamation's sqlite3.c (sha256
  `0c657666d819f261cc4007526ad57e1669de9949df7a8ea847aa284a2bf0ee52`) and sqlite3.h (sha256
  `d6c84557261893439b341d2e6c35187ae3ea24fbfd843ad94616f72d89242b8c`), from sqlite.org. It's built with
  `SQLITE_OS_OTHER`, and `src/core/lm_vfs.c` is its file layer on the console and the PC alike.
- curl 8.23 and Mbed TLS 3.6.7 as xenosworks ports them for xsdk: the `xenon` branches of
  [curl-xenon](https://github.com/xenosworks/curl-xenon) at `a6b70bd06820e1c625f47fe0e592e08c5daaa6b4` and
  [mbedtls-xenon](https://github.com/xenosworks/mbedtls-xenon) at `591b04adbec4bc5582649601f4407506a610162b`, with
  mbedtls-framework at `dde0c4a0e448a0552f18817dcea633bb851fd288`. Only what builds the libraries is copied: for curl,
  `CMakeLists.txt`, `CMake/`, `include/`, `lib/`, `scripts/CMakeLists.txt` and its licence files; for Mbed TLS,
  `CMakeLists.txt`, `cmake/`, `configs/`, `include/`, `library/`, `3rdparty/`, `pkgconfig/`, `framework/CMakeLists.txt`
  and its licence. Each `docs/README-xsdk.md` is copied too. Both platforms build them, HTTP and HTTPS only, so the PC's
  tests run the console's curl. `third_party/cacert/cacert.pem` is mbedtls-xenon's `programs/xsdk/cacert.pem`,
  Mozilla's roots as of 2026-09-25.
- stb_truetype.h, stb_image.h, stb_dxt.h and stb_image_write.h: stb's commit `6b5799bae8a1fe3792691ef4b72ae26434c3e799`.

What the console needs is added from outside, in `port/`, so they can be updated by replacing the folders:

- `port/luasocket/xsdk_compat.{h,c}`: force-included into LuaSocket's files. IPv6 names so they compile (the calls
  fail at run time, as xsdk's sockets are IPv4), `getnameinfo` (numeric), `gethostbyname`/`gethostbyaddr` on
  `getaddrinfo`, `inet_ntoa`. `port/luasocket/include/sys/poll.h` points at xsdk's `<poll.h>`.
- `port/lua/lua_xsdk.h`: force-included into Lua's files; `os.execute` reports no shell instead of linking
  `system()`.
- `src/xbox/syscalls.c`: `times()` for `clock()` and `os.clock`, `gethostname()` for LuaSocket.
