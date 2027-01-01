# Lumen

An open-source dashboard for RGH and JTAG Xbox 360 consoles, and, new and experimental, for modded original Xboxes, with
Lua plugins. MIT licensed, built with [xsdk](https://github.com/xenosworks/xsdk) (the 360) and
[nxdk](https://github.com/XboxDev/nxdk) (the original Xbox), with no Microsoft SDK material.

**Status: 0.5.5, early but running on real Xbox 360s.** The original Xbox build has only run in an emulator (xemu) so far,
and has no disc drive yet (docs/BUILDING.md, "The original Xbox"). It boots to your favorite games, lists the games in your game
folders, extracted or as Games on Demand, arcade and original Xbox packages, as a list or as covers, named from their
headers and cached in `lumen.db`, and launches them. It plays music, shows photos (JPEG, PNG, GIF, APNG and WebP, animated
ones too, BMP, TGA), shares games with other consoles running Lumen, serves the console's drives over FTP, and loads Lua
plugins that can add menu entries and pages, run tasks, and use sockets through LuaSocket. The screen is drawn with
RmlUi: TrueType text, images, and a look set by a stylesheet. Expect rough edges; docs/ROADMAP.md has what comes next.

Lumen is for homebrew on a console you own. It includes no games, keys or Microsoft SDK material.

![The games as covers](docs/images/games-covers.png)

| | | |
| --- | --- | --- |
| ![The games as a list](docs/images/games-list.png) | ![The Menu](docs/images/menu.png) | ![The photo viewer](docs/images/photo-viewer.jpg) |

| Part | Where | Docs |
| --- | --- | --- |
| Core: pages, library, plugin host | `src/core/` | this file |
| Plugins: writing one, a walkthrough, the API | `src/core/prelude.lua`, `src/core/lm_lua.c`, `lib/` | [docs/PLUGINS.md](docs/PLUGINS.md) |
| Plugin recipes to copy, and an example plugin | `examples/plugins/` | [docs/PLUGIN_COOKBOOK.md](docs/PLUGIN_COOKBOOK.md) |
| Console: display, controllers, launching | `src/xbox/` | [docs/CONSOLE.md](docs/CONSOLE.md) |
| The original Xbox: display, controllers, on-screen keyboard | `src/ogxbox/`, `port/nxdk/` | [docs/BUILDING.md](docs/BUILDING.md) |
| PC: without a window for tests, in a window for trying it | `src/host/` | [docs/BUILDING.md](docs/BUILDING.md) |
| Bundled plugins | `plugins/` | [docs/PLUGINS.md](docs/PLUGINS.md) |
| Music: albums from the music folders, and the player | `src/core/lm_music.c`, `lm_player.c`, `lm_decoder.c` | [docs/MUSIC.md](docs/MUSIC.md) |
| Game Share: sharing games with the LAN's other consoles running Lumen | `src/gameshare/`, `src/core/lm_gameshare.c` | [docs/GAMESHARE.md](docs/GAMESHARE.md) |
| Photos: pictures from the photo folders, full screen, with a slideshow (a gallery planned) | `src/core/lm_photos.c`, `lm_exif.c`, `src/ui/ui_photos.cpp` | [docs/PHOTOS.md](docs/PHOTOS.md) |
| FTP server: the console's drives to an FTP client on the LAN | `src/core/lm_ftp.c` | [docs/FTP.md](docs/FTP.md) |
| UI: the page, its look, the shell, font engine, renderers | `ui/`, `src/ui/`, `src/*/render_*` | [docs/UI.md](docs/UI.md) |
| Interface guidelines: buttons, dialogs, words, looks | `src/core/lm_dialog.c`, `ui/` | [docs/HIG.md](docs/HIG.md) |
| Themes: a first theme, the palette, gradients and bevels, recipes, contributing a look | `ui/` | [docs/THEMES.md](docs/THEMES.md) |
| Lua 5.4.7, LuaSocket 3.1.0, RmlUi 6.3, SQLite 3.54.1, miniz 3.1.2, stb (stb_image patched for reduced-size JPEG decode), libwebp 1.5.0 (decoder and demuxer); curl and Mbed TLS (xenosworks' ports) | `third_party/` | THIRD_PARTY_NOTICES.md |
| LuaSocket and Lua on xsdk | `port/` | [docs/BUILDING.md](docs/BUILDING.md) |

## Quick start

```bash
# PC: build, test, and try a plugin without a console
cmake -S . -B build/host -G Ninja && cmake --build build/host && ctest --test-dir build/host --output-on-failure
cd build/host/dist/Lumen && ../../lumen_host --base . screen down a screen

# Console: needs xsdk and its toolchain (docs/BUILDING.md)
cmake -S . -B build/xbox -G Ninja -DCMAKE_TOOLCHAIN_FILE=$HOME/xsdk/cmake/xsdk.cmake && cmake --build build/xbox
# then copy build/xbox/dist/Lumen to the console (docs/CONSOLE.md)

# Original Xbox: needs nxdk (docs/BUILDING.md, "The original Xbox")
```

## A plugin

`plugins/<name>/main.lua`:

```lua
lumen.menu("Hello", function()
	lumen.page({
		title = "Hello",
		items = {
			{ label = "Say hi", action = function() lumen.notify("Hi!") end },
			{ label = "IP address", detail = lumen.address() or "none" },
		},
	})
end)
```

## Legal

Lumen is homebrew for consoles you own, and has nothing to do with Microsoft, which doesn't make or endorse it. It
contains no game, key, firmware, BIOS or Microsoft SDK material, and it won't decrypt anything. Launching a game runs
the files you point it at; Game Share and Net Disc move and serve the game folders on your own network between consoles
you own, for backups of discs you own. Don't use it to copy or share games you don't have the right to. You use it at
your own risk: see LICENSE.

## Cover art

The bundled covers plugin and `tools/fetch_covers.py` fetch covers into `covers/`: XboxUnity's community covers, from
their archive.org mirror, then, for games those lack, the pack in
[xbox360-nxe-boxart](https://github.com/fuwamocoanon/xbox360-nxe-boxart). A console that's never online can have them
copied over: docs/UI.md, "Covers without the internet". None of that art is in Lumen itself; it belongs to the games'
publishers.

## Contributing

CONTRIBUTING.md has how to build, test and send a change. Bugs and ideas go in the issues. CHANGELOG.md has what changed in each version.

## License

MIT, see LICENSE. The libraries in `third_party/` keep their own licenses: THIRD_PARTY_NOTICES.md.
