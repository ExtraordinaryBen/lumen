# Roadmap

Each milestone is a build tested on a console before the next starts.

1. **Shell** (this one). Boots, home menu, game list from folders, launching, Lua 5.4 plugins with pages, menu
   entries, tasks and timers, LuaSocket. Bitmap font. Tested on a PC; console run pending.
2. **Library and look.**
   - Names and title IDs from `.xex` headers.
   - Games on Demand and arcade packages (STFS/CON headers, with their icons).
   - A cache, so start-up doesn't rescan.
   - Cover art from local files.
   - The UI moves to RmlUi (RML and RCSS, TrueType text, images, controller navigation). First a trial on the console
     (docs/RMLUI_TRIAL.md): the trial is built and passes its checks on a PC, and the console run is pending. If it
     falls short, Dear ImGui (imgui-xenon) is the fallback.
3. **Basics.** Settings saved to `lumen.ini` and editable on screen, a file manager, system information
   (temperatures, free space), screenshots.
4. **Plugin system, part 2.** Native plugins: `.xex` DLLs loaded with `XexLoadImage`, exporting one versioned table of
   C functions, for what Lua can't do fast. More Lua API: games' actions (Y on a game), settings pages,
   images, HTTPS through curl-xenon, permissions per plugin.
5. **Game Share** as a plugin: its node as a native plugin and a system DLL for sharing while a game runs, and its
   UI as a Lua page.
6. **Later.** Themes as RCSS stylesheets and RML layouts, title updates, a web interface, a plugin catalogue.
