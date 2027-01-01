# Building Lumen

## On a PC (lumen_host and the tests)

A C compiler with C23's `#embed` and a C++20 compiler (GCC 15 or Clang 19), CMake 3.25 and Ninja:

```bash
cmake -S . -B build/host -G Ninja && cmake --build build/host
ctest --test-dir build/host --output-on-failure -j6
```

The host tests (`tests/run_host.sh`) are a ctest test for each part (`host_main`, `host_files`, `host_network` and
the rest, in CMakeLists.txt), so `-j` runs them side by side: about four minutes for the whole suite. The script still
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

`third_party/` holds, exactly as released but for RmlUi:

- Lua 5.4.7: sha256 `9fbf5e28ef86c69858f6d3d34eccc32e911c1a28b4120ff3e84aaa70cfbf1e30`, from lua.org.
- LuaSocket 3.1.0: the v3.1.0 tag from GitHub.
- RmlUi 6.3: the 6.3 tag's archive from GitHub, sha256
  `d977298bb6147610e5984d5db85ddf284020d655a8713913f6982074f1dbdede`. CMake builds only its core, with
  `RMLUI_FONT_ENGINE=none`. `third_party/rmlui.patch` is what Lumen changed, already applied: an element whose transform or
  opacity alone is animated computes those two and not all its properties, and new contents that can't change anything
  around them are laid out alone, not with the whole page (docs/UI.md, "Frame rate"). After an update of RmlUi, apply it again with
  `patch -p1`, and after a change to RmlUi make it again: `diff -ruN` of the release's `Source` and `Include` against these.
  `ctest`'s `rmlui` tests both; RmlUi's own unit tests, in the full release, pass with them.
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
- LZMA SDK 26.06: only the C files its 7z reader needs, and `lzma-sdk.txt`, from `lzma2606.7z` (sha256
  `1d9da340870b12712e9068be178a4436fbad785486b62aed6e2aa88ea1e3bb65`), from 7-Zip's GitHub releases.

What the console needs is added from outside, in `port/`, so they can be updated by replacing the folders:

- `port/luasocket/xsdk_compat.{h,c}`: force-included into LuaSocket's files. IPv6 names so they compile (the calls
  fail at run time, as xsdk's sockets are IPv4), `getnameinfo` (numeric), `gethostbyname`/`gethostbyaddr` on
  `getaddrinfo`, `inet_ntoa`. `port/luasocket/include/sys/poll.h` points at xsdk's `<poll.h>`.
- `port/lua/lua_xsdk.h`: force-included into Lua's files; `os.execute` reports no shell instead of linking
  `system()`.
- `src/xbox/syscalls.c`: `times()` for `clock()` and `os.clock`, `gethostname()` for LuaSocket.

## The original Xbox

Lumen also builds for the original Xbox, with [nxdk](https://github.com/XboxDev/nxdk) (MIT), as `default.xbe`. It runs the
same core and the same RmlUi page; a game there is a folder with a `default.xbe` under `E:\Games`, `F:\Games` or
`G:\Games`.

Tried in xemu, and not yet on a console:

- the games (name, title ID and title image from each XBE's certificate, cached in `lumen.db`) as a list and as covers, a
  game's page, moving by buttons, and starting a game;
- Lua 5.4 and the plugins, with covers fetched from the internet;
- the network: an address by DHCP, or the one in the console's own network settings;
- **FTP**: a real client's login, the drives' listing, uploads, downloads, resuming, renaming and deleting;
- **Game Share**: a second node finds the console, lists its games with their names and title IDs, and downloads one,
  verified;
- **HTTP and HTTPS** (`lumen.http`: GET, POST, a download to a file, a 404, and a public site's certificate chain checked
  against `cacert.pem` and the clock) and **LuaSocket** (TCP, UDP, `socket.url`);
- the **on-screen keyboard** (`src/ogxbox/osk.cpp`, drawn by a second RmlUi context over the page), typing a line by scripted
  buttons (`-DLUMEN_OGXBOX_OSKTEST=ON`, run with `DIST=build/ogxbox-osk/dist/Lumen tools/ogxbox/test-xemu.sh`); its logic,
  `osk_model.h`, is tested on a PC (`ctest -R osk`);
- **music** from `E:\Music`, `F:\Music` and `G:\Music` (`src/ogxbox/audio.c`): WAV, MP3, FLAC and Ogg Vorbis, a pause, and a
  game started while it plays. `tools/ogxbox/test-music.sh` plays files of known tones and measures what xemu played, with a
  build of its own (`cmake -B build/ogxbox-music ... -DLUMEN_OGXBOX_MUSICTEST=ON`).
  xemu 0.8.139 is silent on a PC's speakers here: it plays only the APU's sound, and nxdk's goes straight to the AC97
  output, which it can only write to a WAV file. To listen, make that file a pipe: `mkfifo sound.pipe`,
  `pacat --format=s16le --rate=48000 --channels=2 < sound.pipe &`, then xemu with
  `-audio driver=wav,path=sound.pipe,out.frequency=48000`.

`tools/ogxbox/test-nav.sh` measures how smoothly the covers scroll, with a build of its own (`cmake -B build/ogxbox-nav ...
-DLUMEN_OGXBOX_NAVTEST=ON`): the log's `frames:` lines, with how many were late.

Built but hardly tried: favorites, settings, Files, Photos. Retail XBEs' own title images haven't been tried (generated
ones in each format have). Not done: CD audio, the disc drive, temperatures and the dev server.

```bash
git clone --recursive https://github.com/XboxDev/nxdk.git ~/nxdk
export NXDK_DIR=$HOME/nxdk
port/nxdk/build-nxdk.sh                                  # patches nxdk and builds its libraries, optimised
cmake -S . -B build/ogxbox -G Ninja -DCMAKE_TOOLCHAIN_FILE=$PWD/port/nxdk/toolchain.cmake
cmake --build build/ogxbox                                # build/ogxbox/dist/Lumen holds default.xbe and its folders
```

Copy `dist/Lumen` to the console and start `default.xbe`, or install it as the dashboard (`C:\xboxdash.xbe`, the rest of the
folder beside it). Add `-DLUMEN_OGXBOX_AUTOTEST=ON` for a build that presses a few buttons and saves screenshots (not for a console: it starts a game by itself).

**Patches.** `port/nxdk/build-nxdk.sh` applies `port/nxdk/patches/` to the nxdk in `NXDK_DIR` (each once; it stops if one no
longer fits). They're fixes offered to nxdk and not merged as of 2026-12-30: `fread` and `fwrite` in large pieces, faster
`memcpy`, `memmove` and `memset`, sound that sometimes didn't start, and a `steady_clock` that went backwards. Where each is
from is in `patches/README.md`; drop one once nxdk has it.

**The network.** nxdk's lwIP allows four sockets as shipped, and FTP and Game Share need more, so `port/nxdk/build-nxdk.sh`
builds nxdk's libraries with the limits in `port/nxdk/lwip_defines.txt` (32 sockets and the pools to match), which Lumen is
compiled with too. The socket headers (`sys/socket.h`, `netinet/in.h`, `arpa/inet.h`, `netdb.h`, `poll.h`) are lwIP's, and
`close`, `read`, `write`, `fcntl` and `ioctl` in `posix.c` take both files and sockets. The network comes up on a thread of
its own at start (`nxNetInit` waits for DHCP, up to ten seconds), using the console's own network settings when it has them;
FTP and Game Share wait for the address, as on the 360. FTP shows the drives (`/C`, `/E`, `/G`, ...; a partition that isn't
formatted doesn't show); Game Share shares each game folder holding a `default.xbe`.

**The on-screen keyboard.** The original Xbox has none of its own, so `lm_text_ask` (what the editor, FTP's password and plugins' text fields use) shows Lumen's:
the d-pad or left stick moves over the keys (held, it repeats), A types, B deletes, X is a space, Y goes through lower case, capitals and
symbols, LB and RB move the cursor, START accepts and BACK cancels. Characters are ASCII; text already there in other characters is kept and deleted whole.

**HTTP.** libcurl and Mbed TLS are the same sources as the 360's, built by hand for nxdk: curl's own CMake can't configure
there (its checks don't see nxdk's headers, and the toolchain says WIN32), so `CMakeLists.txt` takes curl's source lists and
`port/curl/curl_config.h` is its configuration (HTTP and HTTPS only, lwIP's `getaddrinfo` in the transfer's own thread).
Mbed TLS takes `configs/config-nxdk.h` (TLS 1.2, no AES-NI) and, with curl, `-U_WIN32 -U_MSC_VER`; its entropy is nxdk's
`rand_s` (the console's EEPROM hashed with the performance counter, not a hardware generator) and its clock the kernel's
(`port/nxdk/mbedtls_entropy.c`). HTTPS needs the console's clock to be right, as on the 360.

**What `port/nxdk` is.** nxdk has no POSIX and a libc (pdclib) with gaps, so `port/nxdk` supplies what the core uses:
`pthread.h` over C11 threads, `dirent`, `stat`, `statvfs` and file descriptors over the Windows-style file API, `strcasecmp`,
`clock_gettime`, the re-entrant time functions (nxdk's own `localtime` gives nonsense), `strtod` and `sscanf` with `%f`
and the `<math.h>` functions pdclib leaves as `assert(0)` (`libc_shims.cpp`), and `printf` with floating point
(`third_party/printf`, as pdclib's prints nothing for `%f`). The link takes them before pdclib's (`-force:multiple`).
`lm_posix.h` is force-included because nxdk's own empty `unistd.h` is found first. `src/ogxbox/` is the platform (what
`lm_platform.h` asks for), the NV2A renderer (`render_pbkit.cpp`, shaders `vs.vs.cg` and `ps.ps.cg`) and the entry point;
`net_stubs.c` stands in for what isn't there yet, the dev server and CD audio. At 480p the page has a layout of its own, `ui/480p.rcss`
(docs/UI.md).

**Speed.** The log's `frames:` line, every 30 s, has a frame's time: the page's update, making the draws (`render`), and the
waits for the GPU and the screen. xemu's speeds aren't the console's: compare one build with another there, no more. nxdk
builds with `-fno-builtin`, so even a 4-byte `memcpy` is a call; in a loop over pixels, use `__builtin_memcpy`. nxdk's own
Makefile builds its libraries, `malloc` and pbkit among them, without optimising: `build-nxdk.sh` passes `-O2`.

**Trying the network in xemu:** `tools/ogxbox/test-net.sh ftp` and `test-net.sh gameshare` boot Lumen with xemu's NAT
networking (a build without the self-test: `cmake -B build/ogxbox-net ... -DLUMEN_OGXBOX_AUTOTEST=OFF`), forward ports to the
guest through xemu's monitor, and run a real FTP session (`ftp_test.py`) or a second node, `lgsd`, from the PC build
(`gameshare_test.py`). `test-net.sh clock` sets the clock and time zone, starts
the console again, has the Clock plugin ask an NTP server on the host, turns the console off, and checks the EEPROM
xemu was left with. `test-net.sh luasocket` and `test-net.sh http` run a plugin that talks to the host
(`socktest/`, `httptest/`), and the host side (`luasocket_test.py`, `http_test.py`).

**Sharing a game to xemu:** `tools/ogxbox/test-share.sh <folder of games>` shares original Xbox games from the PC with `lgsd`,
has the console in xemu download the first to `E:\Games` and start it, and compares every file with the PC's.
`PLAY=1 tools/ogxbox/test-share.sh <folder of games>` leaves the choosing to you, on **On the network**, until xemu is
closed. lgsd runs on Game Share's own ports, so an Xbox 360 on the LAN is offered the same games at the same time; `PEER=<its
address>` has the console in xemu announce to it as well, as xemu's NAT passes no broadcasts.

**Trying it in xemu** (`tools/ogxbox/`): `test-xemu.sh` builds a hard-disk image with Lumen as the dashboard and generated
games on E:, boots it in xemu, and reads `lumen.log` and the screenshots back out. It needs a patched BIOS
(`BIOS=.../Complex_4627.bin`; retail BIOS refuses unsigned XBEs), your own MCPX boot ROM and a blank HDD image
(`~/.local/share/aether-emu/xbox/`), and, on this author's machine, xemu's Vulkan renderer on the real GPU: its OpenGL
renderer failed an assertion and once hung the GPU. `xemu-where.py` says where a stuck guest is, decoding nxdk assertions and kernel stack traces against `build/ogxbox/lumen.map`.

## Builds on GitHub

`.github/workflows/ci.yml` builds and tests Lumen on a PC. `consoles.yml` builds both consoles' on every push to `main`,
every `v*` tag and every pull request, or by hand (Actions > consoles > Run workflow), and keeps `lumen-xbox360` and
`lumen-original-xbox`, each a `Lumen` folder to copy to a console, on the run's page. It only builds: nothing there runs them.

Its steps are `tools/ci/xbox360.sh` (Debian 13) and `tools/ci/ogxbox.sh` (Arch), which name the xsdk and nxdk commits used.
xsdk's GCC is built from source, which takes most of an hour, then kept in GitHub's cache until the script changes or no run
has used it for a week; a run every Monday and Thursday keeps it in use. GitHub stops those after 60 days without activity in
the repository (Actions > consoles > Enable workflow starts them again). A tag can use `main`'s cache but not another tag's, so
after a change to the script let `main`'s run finish before pushing a tag. **Releases.** A version tag's run also makes a draft release with both builds zipped, their checksums, and that version's part
of CHANGELOG.md (`tools/ci/release.sh`). To release: set the version (`LM_VERSION` in `src/core/lm_app.h`, `CMakeLists.txt`,
the docs), write its part of CHANGELOG.md, push `main`, then push the tag (`git tag v1.2.3 && git push origin v1.2.3`). Read
the draft over on the Releases page, try the zips on a console, and publish it. The script stops if the tag and
`LM_VERSION` differ or the changelog has nothing for the version.

To try a script as GitHub runs it:

```bash
git archive -o /tmp/lumen.tar HEAD
docker run --rm -v /tmp/lumen.tar:/src.tar:ro archlinux bash -c \
  'mkdir /lumen && cd /lumen && tar xf /src.tar && for s in deps nxdk build; do tools/ci/ogxbox.sh $s || exit 1; done'
```
