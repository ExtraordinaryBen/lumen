# Lumen

An open-source dashboard for RGH and JTAG Xbox 360 consoles, with Lua plugins. MIT licensed, built with
[xsdk](https://github.com/xenosworks/xsdk), with no Microsoft SDK material. "Lumen" is a working name.

**Status: milestone 2 in progress, not yet run on a console.** It boots to your favorite games, lists the games in your
game folders, extracted or as Games on Demand, arcade and original Xbox packages, as a list or as covers, named from
their headers and cached in `lumen.db`, launches them, and loads Lua plugins that can add menu entries and pages, run
tasks, and use sockets through LuaSocket. The screen is drawn with RmlUi: TrueType text, images, and a look set by a
stylesheet. docs/ROADMAP.md has what comes next.

| Part | Where | Docs |
| --- | --- | --- |
| Core: pages, library, plugin host | `src/core/` | this file |
| Plugins: writing one, a walkthrough, the API | `src/core/prelude.lua`, `src/core/lm_lua.c`, `lib/` | [docs/PLUGINS.md](docs/PLUGINS.md) |
| Plugin recipes to copy, and an example plugin | `examples/plugins/` | [docs/PLUGIN_COOKBOOK.md](docs/PLUGIN_COOKBOOK.md) |
| Console: display, controllers, launching | `src/xbox/` | [docs/CONSOLE.md](docs/CONSOLE.md) |
| PC: without a window for tests, in a window for trying it | `src/host/` | [docs/BUILDING.md](docs/BUILDING.md) |
| Bundled plugins | `plugins/` | [docs/PLUGINS.md](docs/PLUGINS.md) |
| Music: albums from the music folders, and the player | `src/core/lm_music.c`, `lm_player.c`, `lm_decoder.c` | [docs/MUSIC.md](docs/MUSIC.md) |
| Game Share: sharing games with the LAN's other consoles running Lumen | `src/gameshare/`, `src/core/lm_gameshare.c` | [docs/GAMESHARE.md](docs/GAMESHARE.md) |
| Photos: pictures from the photo folders, full screen (a gallery and slideshow planned) | `src/core/lm_photos.c`, `lm_exif.c`, `src/ui/ui_photos.cpp` | [docs/PHOTOS.md](docs/PHOTOS.md) |
| FTP server: the console's drives to an FTP client on the LAN | `src/core/lm_ftp.c` | [docs/FTP.md](docs/FTP.md) |
| UI: the page, its look, the shell, font engine, renderers | `ui/`, `src/ui/`, `src/*/render_*` | [docs/UI.md](docs/UI.md) |
| Themes: a first theme, the palette, gradients and bevels, recipes, contributing a look | `ui/` | [docs/THEMES.md](docs/THEMES.md) |
| Lua 5.4.7, LuaSocket 3.1.0, RmlUi 6.3, SQLite 3.54.1, stb (unmodified); curl and Mbed TLS (xenosworks' ports) | `third_party/` | THIRD_PARTY_NOTICES.md |
| LuaSocket and Lua on xsdk | `port/` | [docs/BUILDING.md](docs/BUILDING.md) |

## Quick start

```bash
# PC: build, test, and try a plugin without a console
cmake -S . -B build/host -G Ninja && cmake --build build/host && ctest --test-dir build/host --output-on-failure
cd build/host/dist/Lumen && ../../lumen_host --base . screen down a screen

# Console: needs xsdk and its toolchain (docs/BUILDING.md)
cmake -S . -B build/xbox -G Ninja -DCMAKE_TOOLCHAIN_FILE=$HOME/xsdk/cmake/xsdk.cmake && cmake --build build/xbox
# then copy build/xbox/dist/Lumen to the console (docs/CONSOLE.md)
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

## Not Aurora

Lumen is its own dashboard. It uses no code, skins or names from Aurora, Freestyle Dash or XboxUnity, and doesn't run
Aurora's scripts or skins. The one exception is cover art: the bundled covers plugin and `tools/fetch_covers.py` fetch
XboxUnity's community covers, from their archive.org mirror, into `covers/`. None of that art is in Lumen itself.
