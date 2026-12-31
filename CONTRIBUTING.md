# Contributing to Lumen

Thanks for looking. Lumen is a dashboard for RGH and JTAG Xbox 360 consoles, built with xsdk. Bug reports, plugins,
themes and fixes are all welcome.

## Build and test

On a PC, no console needed (docs/BUILDING.md has the details):

```bash
cmake -S . -B build/host -G Ninja && cmake --build build/host
ctest --test-dir build/host --output-on-failure -j6
```

The tests run `lumen_host`, the same core and UI without a console. Some (the photo viewer's) need Pillow:
`python3 -m pip install pillow`. A change that adds a feature adds a test for it in `tests/run_host.sh`.

For the console you need xsdk and its toolchain (docs/BUILDING.md). If you can only test on a PC, say so in your
pull request; if you ran it on a console, say which.

## Style

- Read the code beside yours and match it: naming, comments, tabs.
- The core is C (`src/core/`), the UI C++ (`src/ui/`). Keep console-only code in `src/xbox/`.
- Anything on screen follows docs/HIG.md: what the buttons do, when to ask, how to word it.
- Docs live in `docs/` and are part of the change. Update the one for what you touched.
- Don't store the same data in two places.

## Plugins and themes

Plugins are Lua: docs/PLUGINS.md and docs/PLUGIN_COOKBOOK.md. Themes are a stylesheet: docs/THEMES.md.

## Legal

- Don't add code, art or names from other dashboards, or anything with a license that isn't compatible with MIT.
- Don't use the Microsoft SDK or leaked material, and don't include games, keys or console dumps.
- A new third-party library goes in `third_party/` with its license text, and in THIRD_PARTY_NOTICES.md.
- By sending a change you agree it is under the MIT license, as in LICENSE.

## Bugs

Say the version (Menu > Settings > System, or the first line of the log), what you did, what you expected and what happened.
The log (xsdk's `net_log.py` receiver, docs/CONSOLE.md) helps most.
