# Lumen

An open-source dashboard for RGH and JTAG Xbox 360 consoles, with Lua plugins. MIT licensed, built with
[xsdk](https://github.com/xenosworks/xsdk), with no Microsoft SDK material. "Lumen" is a working name.

**Status: milestone 1, not yet run on a console.** It boots to a home menu, lists the games in your game folders,
launches them, and loads Lua plugins that can add menu entries and pages, run tasks, and use sockets through LuaSocket.
docs/ROADMAP.md has what comes next. Milestone 2's UI library, RmlUi, has a trial build to run on the console first:
docs/RMLUI_TRIAL.md.

| Part | Where | Docs |
| --- | --- | --- |
| Core: pages, library, plugin host | `src/core/` | this file |
| Plugin API (Lua half) | `src/core/prelude.lua` | [docs/PLUGINS.md](docs/PLUGINS.md) |
| Console: display, controllers, launching | `src/xbox/` | [docs/CONSOLE.md](docs/CONSOLE.md) |
| PC runner for tests and plugin writing | `src/host/` | [docs/BUILDING.md](docs/BUILDING.md) |
| Bundled plugins | `plugins/` | [docs/PLUGINS.md](docs/PLUGINS.md) |
| RmlUi trial: page, font engine, renderers | `trial/`, `src/trial/`, `src/ui/`, `src/*/render_*` | [docs/RMLUI_TRIAL.md](docs/RMLUI_TRIAL.md) |
| Lua 5.4.7, LuaSocket 3.1.0, RmlUi 6.3, stb (unmodified) | `third_party/` | THIRD_PARTY_NOTICES.md |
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

Lumen is its own dashboard. It uses no code, art, skins, names or services from Aurora, Freestyle Dash or
XboxUnity, and doesn't run Aurora's scripts or skins.
