# Console Validation Checklist

Use this checklist before calling a change "verified" for console-facing behavior. Host/PC checks are useful but do not replace console evidence.

## How to report status

For each item record one of:

- `host-ok` - verified on the host build/test harness
- `console-ok` - verified on real hardware/emulator target named below
- `pending-console` - not yet run on console target
- `n/a` - not applicable to the change

Include evidence: test command/output, screenshot/photo, log excerpt, or short note with date and target (`Xbox 360 RGH/JTAG`, `OG Xbox nxdk`, `xemu`, etc.).

## Core checks

- [ ] Build succeeds for affected targets (`host`, and `xbox`/`ogxbox` when relevant).
- [ ] Unit/integration tests pass for touched areas (`ctest --test-dir build/host` or targeted tests).
- [ ] No secrets/credentials added to logs, config defaults, docs, or commits.

## Feature checks (mark touched ones)

- [ ] App launch/install path works on target console.
- [ ] Game scan/library shows expected entries (XEX/GOD/Xbox/XBE/disc as applicable).
- [ ] Cover art/title metadata loads and fallback behavior is acceptable.
- [ ] Launch/title handoff works (or failure is reported clearly).
- [ ] FTP server starts/stops, accepts login with configured creds, and transfers files.
- [ ] Game Share host/client flow works on LAN; failure states are readable.
- [ ] Plugins load/run; plugin errors are surfaced without crashing Lumen.
- [ ] Network features fail cleanly on timeout/offline/invalid response.
- [ ] Settings persist across restart (`lumen.ini` / DB as applicable).
- [ ] UI remains navigable with controller; no blocked focus/regression.

## Bug report bundle

When filing or fixing a console issue, include when possible:

- Lumen version/commit and platform.
- Console target and dashboard/firmware context.
- Exact steps to reproduce.
- Expected vs actual result.
- Relevant log excerpt (`lumen.log`/host output) and config values with secrets removed.
