# Draft: an xsdk milestone for plugins' exports and loading one from a title

A draft scope for xsdk, written from Lumen, for its owner to agree, change or turn down; nothing here is built in xsdk.
Lumen's native plugins (include/lumen_native.h) need it on the console: until then `lm_native_open` there says they
aren't available, and they run only on a PC, as shared libraries.

## Why

A plugin is a system DLL (xsdk docs/GUIDE.md, "Plugins"). Two things stand between one and a title that wants to call
it:

- **It exports nothing.** `elf2xex.py --dll` writes no export table, so `XexGetProcedureAddress(module, ordinal, ...)`
  finds nothing in it.
- **Loading one from a title isn't in xsdk.** GUIDE.md records how (`XexLoadImage(path, 8, 0, &module)`, ordinal 0x199
  found with `XexGetProcedureAddress`, with the thread's process type, byte 0x73 of its thread object, 2 for the call;
  xcn:xbox360/loader.c:6-12), but no call does it, and it's unverified on the console.

## Proposed steps

1. **Exports.** A plugin lists its exports in order with a macro in `plugin.h`:
   `XSDK_PLUGIN_EXPORTS(first, second, ...)`, putting their addresses, ordinal 1 onwards, in a section `.xsdk.exports`
   that `src/xsdk_plugin.ld` keeps outside the image, at address 0, as it keeps `.xsdk.imports`. `elf2xex.py --dll`
   writes an export table into the first page after the PE headers and puts its address in the security info's
   `export_table` (0x160). The table, after Xenia's `xex2_export_table` (xenia:src/xenia/kernel/util/xex2_info.h,
   `struct xex2_export_table`): three magic words, two module-number words, three version words, the image base
   shifted right 16, the count, the first ordinal (1), then each export's address less the image base's top half,
   which is how Xenia finds one (xenia:src/xenia/cpu/xex_module.cc, `XexModule::GetProcAddress`). A title with
   exports, or a plugin with none, is left as it is now.
2. **Loading.** `xsdk_plugin_load(path, &module)` and `xsdk_plugin_export(module, ordinal, &address)` in a title's
   libxsdk, doing what GUIDE.md records, the process type set for the call and put back.
3. **A check title,** `plugin_load_check`, and a check plugin exporting two functions: it loads the plugin, finds both
   exports and calls them, checking their results, and finds that ordinal 3 isn't there.

## Evidence to find, or to get from the console

- **The magic words.** Xenia doesn't check them, and no public description was found. The values believed to be in
  retail images, 0x48000000, 0x00485645, 0x48000000, are a guess until the console says: a build with them broken on
  purpose (zeros) shows whether the kernel's `XexGetProcedureAddress` checks them.
- **The module-number and version words:** the same, zeros first.
- **The process type:** where byte 0x73 of the thread object is reached from (the current thread), from xcn or the
  kernel's disassembly, and what happens without it (a break: the type not set).
- **Loading twice:** what `XexLoadImage` gives for a plugin already loaded (Lumen loads each file once per run, but a
  second run of Lumen finds it loaded, as system DLLs stay across titles).
- **Unloading:** a plugin's `plugin_main` returning unloads it, so one that a title loads to call has to wait in
  `plugin_main` until it's told to go; how a title tells it is for this milestone to settle.

## Checks, and breaks on purpose

- The PC side: a check that builds the check plugin and reads its export table back from the `.xex`, each ordinal
  giving its function's address from the ELF's symbols.
- The console: `plugin_load_check` passes; broken on purpose, each of these fails it and nothing else: no export table,
  wrong magic (if the kernel checks it), the process type not set, an ordinal off by one.

## Lumen's side, meanwhile

Lumen's console `lm_native_open` and `lm_native_entry` (src/xbox/platform.c) become calls to `xsdk_plugin_load` and
`xsdk_plugin_export(module, 1, ...)`, and a native plugin's source gains `XSDK_PLUGIN_EXPORTS(lumen_native_get)` and a
`plugin_main` that waits. Everything else is built and tested on a PC already.
