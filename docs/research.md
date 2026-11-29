# Research

Notes kept for later decisions. Each section says when it was written and from what.

## Porting Lumen to the original Xbox with nxdk (2026-11-29)

**Conclusion:** feasible, and Lumen's layout suits it, but a large job. Four things make it so: nxdk's target defines
`_WIN32`, it has no pthreads or directory listing, Lumen's renderer has to be rewritten for the NV2A, and parts of
nxdk are GPL-2.0. From nxdk's README and wiki, and its source at commit `fafbe41` (12 Nov 2026).

### What nxdk gives

| Need | nxdk | Notes |
|---|---|---|
| Compiler | clang, `-target i386-pc-win32`; `cxbe` turns the PE into an `.xbe` | That target defines `_WIN32` |
| Build | Make, and a CMake toolchain (`share/toolchain-nxdk.cmake`, `bin/nxdk-cmake`) | Lumen's CMake could have an nxdk branch beside the xsdk one |
| C library | PDCLib: stdio, plus `stat`, `_mkdir`, `_rmdir` (`lib/xboxrt/libc_extensions`) | No `opendir`, `pread`, `pwrite` or `statvfs`; WinAPI instead (`FindFirstFile`, `CreateFile`) |
| C++ | LLVM libc++ (`NXDK_CXX = y`), compiled with `-fno-exceptions` (`bin/nxdk-cxx`) | RmlUi can be built without exceptions (`RMLUI_RTTI_AND_EXCEPTIONS`); its bundled robin_hood and itlib throw, to check |
| Threads | WinAPI `CreateThread`, critical sections, condition variables (`lib/winapi`); libc++'s `std::thread` on them (`thread_win32.cpp`) | No pthreads; Lumen's C core uses them in lm_http, lm_resolve, lm_disc and lm_fileops |
| Network | lwIP with DHCP, DNS and BSD sockets (`NXDK_NET = y`, `lib/net/nforceif/include/lwipopts.h`) | LuaSocket and curl need porting to it; curl has an lwIP mode |
| Graphics | pbkit (NV2A push buffers, LGPL-2.1); SDL2 for 2D, input and audio (`NXDK_SDL = y`) | No higher-level 3D API bundled; pbgl and pbkitplusplus exist outside nxdk |
| Video | `XVideoSetMode` / `XVideoListModes`: 480i/p, 720p and 1080i with an HD AV pack (`lib/hal/video.c`) | Most consoles run 640x480, 4:3 |
| Drives, launching | `nxMountDrive` (`lib/nxdk/mount.h`); `XLaunchXBE`, `XLaunchXBEEx` (`lib/hal/xbox.h`) | |
| Temperatures | `HalReadSMBusValue` (`lib/xboxkrnl/xboxkrnl.h`) | Easier than on the 360, which needs the SMC |
| Input | SDL2's game controller; an OHCI USB stack (`lib/usb`, GPL-2.0) | |
| Licences | Mostly MIT, CC0, BSD, zlib; pbkit LGPL-2.1; HAL and `lib/usb` GPL-2.0 | `XVideoSetMode` and `XLaunchXBE` are in the GPL HAL; relicensing efforts: nxdk issues #448, #449, #438 |

### How Lumen maps onto it

**Carries over:** the core (`src/core`, through `lm_platform.h`): pages, settings, Files, the editor, favorites, Lua,
the database. Lua, SQLite on Lumen's own file layer, stb and RmlUi's layout are portable. The cover cache's DXT1
textures suit the NV2A, which samples DXT1, and save the memory there's little of. `.xbe` certificates are already read
(`lm_disc.c`); original Xbox games aren't encrypted, so every game would have its name.

**Needs separating:**
- **Game formats:** `.xex`, STFS packages, the package kinds, Games on Demand and the 360's drive list become a 360
  module; an original Xbox module reads `default.xbe` folders on E:, F: and G:.
- **Typed text:** the original Xbox has no system keyboard, so Lumen needs an on-screen keyboard page of its own in
  the core, which the PC and the 360 could fall back to.
- **The Guide:** the 360 module only.
- **The renderer:** a third. Quickest: `render_sdl.cpp` on nxdk's SDL2, if its fork has `SDL_RenderGeometry` and it's
  fast enough on a 733 MHz Pentium III. Proper: pbkit on the NV2A.

**Friction:**
1. **`_WIN32`:** libraries take their Windows paths: LuaSocket (`select.c`, `timeout.c`), curl and mbedtls pick
   Winsock, which nxdk doesn't have. Each needs configuring or a shim to lwIP.
2. **POSIX gaps:** a `port/nxdk/` of shims (`dirent.h`, `pread`/`pwrite`, `statvfs`, a thin `pthread.h` over WinAPI
   threads), as `port/luasocket/` shims xsdk, so the core stays as it is.
3. **Memory:** 64 MB on a retail console, against the 360's 512 MB. RmlUi, Lua, SQLite, curl, mbedtls and the font
   atlases have to fit; plausible, but Lumen's use on the 360 should be measured first. 128 MB consoles have room.
4. **The screen:** the layout is designed at 1280x720. RmlUi's dp scaling covers 640x480, but 4:3 probably wants a
   layout of its own.
5. **Covers:** XboxUnity's archive is the 360's; original Xbox covers need researching.

### An order, if we go ahead

1. **Groundwork that helps the 360 too:** Lumen's own on-screen keyboard; the 360's game formats split into a
   module; the thread and directory shims or abstractions.
2. **A headless original Xbox build:** the core, Lua and SQLite through nxdk's CMake toolchain, run in xemu, to prove
   the toolchain, the C library and the memory budget.
3. **Pictures:** the SDL2 renderer, then the NV2A's.
4. **Networking:** LuaSocket and curl with mbedtls over lwIP.
5. **The original Xbox's own:** the `.xbe` library, the disc drive, temperatures over SMBus, `XLaunchXBE`.

Settle the licence before step 2: linking nxdk's GPL HAL and USB code makes a distributed original Xbox build GPL as a
whole, where Lumen is MIT. The 360 build isn't affected.

**Sources:** [nxdk README](https://github.com/XboxDev/nxdk), [nxdk wiki](https://github.com/XboxDev/nxdk/wiki),
[Working with CMake](https://github.com/XboxDev/nxdk/wiki/Working-with-CMake),
[nxdk licence information](https://github.com/XboxDev/nxdk/wiki/nxdk-License-Information),
[nxdk-libcxx](https://github.com/XboxDev/nxdk-libcxx), [pbkitplusplus](https://www.github.com/abaire/pbkitplusplus),
[pbgl](https://github.com/Ryzee119/pbgl), and nxdk's source at `fafbe41`.
