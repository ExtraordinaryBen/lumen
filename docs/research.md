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

## DVD playback (2026-11-29, paused)

What playing video DVDs in Lumen would take, researched and then put aside. Nothing here is built.

### What has to be built

| Part | What it is | How |
| --- | --- | --- |
| Reading the disc | A video DVD is UDF/ISO 9660 with a `VIDEO_TS` folder | Ordinary file reads if the console's kernel mounts it as `dvd:\` (docs/CONSOLE.md, step 14, tells: a DVD that's "isn't a game" mounted); otherwise raw 2048-byte sector reads on `\Device\Cdrom0` and a small UDF reader of our own |
| Titles and chapters | The `.IFO` files say which parts of the `.VOB` files make each title, its chapters, audio and subtitle tracks and aspect | Our own reader: the main title (the longest) and its chapters, no menus |
| Demuxing | A `.VOB` is an MPEG-2 program stream, video, audio and subtitle packets interleaved | FFmpeg's demuxer, or our own; it's simple |
| Decoding | MPEG-2 video at 720×480 or 576; AC-3 audio, sometimes LPCM, MP2 or DTS; bitmap subtitles | FFmpeg with only those decoders. The MPEG-2 and AC-3 patents have expired |
| Video on screen | 25 to 60 YUV pictures a second | A streaming-texture path in the three renderers (render_xsdk, render_soft, render_sdl), a YUV to RGB shader built with the title as xsdk requires, deinterlacing (most DVDs are interlaced), anamorphic 16:9 |
| The player | Sound and picture in step, seeking, chapters, tracks, resume | The audio as the clock; xsdk's audio takes six channels, so 5.1 can stay 5.1 |
| Threads and speed | Decoding keeping up on Xenon | Threads of their own; standard-definition MPEG-2 is expected to be fine in C, unmeasured until a console run |
| FFmpeg on xsdk | No port exists in xsdk or xenosworks | A port as curl-xenon and mbedtls-xenon are: FFmpeg's own `configure`, cross-compiling with xsdk's GCC |

### The order, if it's taken up

1. A video player for ripped DVDs on the PC: `VIDEO_TS` folders and ISOs in a Videos section, the main title and its
   chapters, audio and subtitle tracks, through the PC's FFmpeg; tested with videos FFmpeg makes.
2. FFmpeg ported to xsdk, and the video path in render_xsdk; then a console run for its speed.
3. Unencrypted discs in the drive, first in the games as music CDs are, through `dvd:\` or raw sectors as step 2's run
   says.
4. Later: DVD menus (a virtual machine of their own; libdvdnav is GPL, so ours), and video files (MP4, MKV: H.264 at
   720p is heavy in software on Xenon, standard definition likely fine).

### FFmpeg: XBMC-360's, reviewed

[XBMC-360](https://github.com/brentdc-nz/XBMC-360), XBMC4Xbox ported to the 360 on Microsoft's XDK, carries FFmpeg in
`libraries/ffmpeg`:

- **FFmpeg 1.2.12**, the last of the 2013 1.2 branch (around 2015): ten years and more of upstream security fixes
  behind, which matters for a decoder fed discs and files.
- **LGPL only** (`CONFIG_GPL 0`, `CONFIG_NONFREE 0`), with MPEG-2, H.264, VC-1, AC-3, DTS, DVD subtitles and the
  program-stream demuxer.
- **About 3,800 lines of its own for the console** (`libavcodec/xbox360`, `libavutil/xbox360`): VMX versions of
  H.264, VC-1, float and integer routines, prefetch and byte swaps, all through the XDK (`<xtl.h>`, MSVC's `__dcbt`
  and `__vmaddfp`); small `#ifdef _XBOX` changes in logging, sockets and the float routines; an SMB protocol. Built with
  Visual Studio projects and a Windows pthreads port.
- **Not usable as it is:** Lumen and xsdk take no Microsoft SDK material, and its vector code is adapted from
  upstream's AltiVec code (its float file says so), which current FFmpeg keeps in `libavcodec/ppc` and
  `libavutil/ppc`, written for GCC, which xsdk's GCC (`-mcpu=cell`, the same vector unit) should build; untried on
  Xenon.
- **Worth keeping from it:**
  - which routines it sped up first (H.264, VC-1, floats), a guide to what to profile;
  - its note that the console's vector floats aren't fully IEEE, which put NaNs in audio decoders' maths: to check
    early on hardware;
  - its DVD stack: libdvdread and libdvdnav, both GPL-2, with libdvdcss hooks;
  - `sources/360MilkDrop2`, Milkdrop on the 360's GPU through the XDK's Direct3D: Milkdrop presets can run there,
    though not through projectM (docs/MUSIC.md, "Visualizer").

The way it recommends: a current FFmpeg release (LTS) through its own `configure` for 32-bit PowerPC, the Cell CPU,
no operating system and xsdk's pthreads, with only the DVD decoders (`mpeg2video`, `ac3`, `mp2`, `pcm_dvd`,
`dvdsub`) and the `mpegps` demuxer; C first, upstream's PowerPC vector code once it's measured on a console.

### Encrypted discs (CSS), and keeping libdvdcss out

Almost every retail movie DVD is CSS-encrypted, and playing one takes libdvdcss (GPL-2 or later), and on most drives
a key exchange with the drive.

- **The licence isn't the obstacle.** MIT code combines with GPL code, the combination going under the GPL; Lumen's
  source is open, FFmpeg's LGPL and the MIT-style libraries are compatible, and Mbed TLS's Apache-2.0 is with GPLv3,
  which libdvdcss's "or later" allows.
- **The law is.** Circumventing CSS, and distributing what does, is restricted in some countries, the US among them
  (DMCA §1201); VideoLAN publishes libdvdcss from France. Not a legal opinion: worth getting one before Lumen is
  distributed widely with any of it.

How it could be kept out of what Lumen ships:

| Way | Lumen ships | |
| --- | --- | --- |
| **A generic decryption slot** | A native-plugin interface, "decrypt this disc's sectors": Lumen gives the module sector reads and drive requests; the module gives "open", "the key for the title at this sector", "decrypt these sectors". No CSS code, and no word of where a module comes from | The way recommended. Lumen plays unencrypted discs and rips; a module the user puts in a folder plays the rest. libdvdcss's `dvdcss_open_stream` reads through callbacks, so a short wrapper, built outside Lumen, makes it one |
| Downloading on demand | A button that fetches libdvdcss | Not recommended: a fetch built in arguably makes Lumen the distributor |
| What's installed, on a PC | Nothing: `dlopen` of the system's `libdvdcss.so`, as VLC and mpv do | Fine for lumen_sdl; the console has no system libraries |

On the console the slot waits on two things:

1. **Native plugins loading there**, the xsdk milestone drafted in docs/xsdk-plugin-exports.md and not yet agreed.
2. **The drive.** Through callbacks libdvdcss can't send the key exchange and cracks title keys from encrypted
   sectors instead, slower but enough for most discs; whether the 360's drive returns CSS sectors without the exchange
   is for a console run to show. An xsdk plugin has no `malloc` or files of its own, so a wrapper takes memory and disc
   reads from Lumen's host table, as native plugins already do.

**Sources:** [XBMC-360](https://github.com/brentdc-nz/XBMC-360) at its latest commit (its `libraries/ffmpeg`,
`libraries/libdvdread`, `libraries/libdvdnav`); [libdvdcss](https://www.videolan.org/developers/libdvdcss.html);
[FFmpeg's licence](https://ffmpeg.org/legal.html).
