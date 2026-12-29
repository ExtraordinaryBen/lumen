# GitHub homebrew candidates for Lumen's download plugin

Curated 2026-12-27 from GitHub search/releases. **Not tested on console; not malware-audited.** Before adding to `plugins/homebrew/list.json` (via `tools/make_homebrew_list.py`), confirm: license allows redistribution, package has no game/BIOS/key files, asset is a versioned direct download (not `latest`), and the XEX/files pass the existing SHA-256/size checks.

Already in `plugins/homebrew/list.json`: harissa64, snes360-enhanced, fce360-enhanced, advanxe360, ioquake360-oa, heretic360, hexen360, strife360, anarch360, 360sweeper, gpu-player-360, 360dvd, multiplex360, jellyfin360, moonx360, tube360, timefixer, xdon, 360health, se7enzip, xelllaunch2.

## Strong candidates (clear license, direct release asset, Xbox 360 build)

| App | Repo | License | Asset (versioned) | Notes |
|---|---|---|---|---|
| HarissaCube | https://github.com/kernel64/HarissaCube | GPL-2.0 | `v0.2.2-beta/HarissaCube-0.2.2-beta.zip` | GC/Wii emulator; large zip; verify contents/FATX paths. |
| HarissaDS | https://github.com/kernel64/HarissaDS | NOASSERTION (verify) | `v0.2.0/HarissaDS-0.2.0.zip` | DS emulator; license needs confirmation before redistribution. |
| HarissaDC | https://github.com/kernel64/HarissaDC | NOASSERTION/custom (verify) | `v0.5.3/HarissaDC-0.5.3.zip` | Dreamcast/NAOMI/Atomiswave; license needs confirmation. |
| SwanStation (xenon) | https://github.com/xenosworks/swanstation-xenon | GPL-3.0 | `xenon-0.1.2.0/SwanStation-Xbox360-0.1.2.0.zip` | PS1 emulator; xenosworks release includes Xbox360 zip. Needs BIOS/user files externally. |
| Starship (xenon) | https://github.com/xenosworks/starship-xenon | CC0-1.0 | `xenon-0.2.1.0/Starship-Xbox360-0.2.1.0.zip` | SF64 PC port build; verify required game assets are not bundled/required illegally. |
| Dusklight (xenon) | https://github.com/xenosworks/dusklight-xenon | CC0-1.0 | `xenon-0.1.2.0/Dusklight-Xbox360-0.1.2.0.zip` | Adventure port; verify package contents. |
| LAIKA 64 | https://github.com/ErickaguirreD/Laika64 | GPL-2.0 | `v3.8/LAIKA.64-3.8.zip` (or `default.xex`) | N64 emulator; active releases; needs user ROMs. |
| LAIKA Launch | https://github.com/ErickaguirreD/LaikaLaunch | GPL-2.0 | `v1.6/LAIKA.Launch-1.6.zip` | Dashboard/homebrew launcher; Spanish-first UI. |
| Witchaven 360 | https://github.com/owl8319-source/witchaven360 | GPL-2.0 | `v0.3.2/witchaven.xex` | Port; needs game data (Witchaven). |
| Silverdash360 | https://github.com/Digiex/Silverdash360 | Other/NOASSERTION (verify) | Release zips (inspect) | Dashboard/media/browser; license must be clarified before bundling/linking as redistributable. |

## Good leads (need license/packaging verification)

| App | Repo | License | Asset | Blocker / check |
|---|---|---|---|---|
| MoonX360 | https://github.com/fransley2/MoonX360 | GPL-3.0 | Releases include `default.xex` (check latest tag) | Confirm current stable asset name/tag; requires PC host setup. |
| 360Central (Xbox dashboard) | https://github.com/lukegoblin/360Central | No license stated | `0.0.18/360Central-Xbox360.zip` | No license; do not redistribute/link as curated install without permission. |
| PCSXR-360 (Ced2911/mLoaDs forks) | https://github.com/mLoaDs/PCSXr360 | No license stated | release zip/rar | No clear license; BIOS required by user. |
| Genesis Plus GX Xenon | https://github.com/mLoaDs/Genesis-Plus-GX-Xenon | No license stated | no recent packaged release found | Packaging/license unclear. |
| XMPlayer | https://github.com/mLoaDs/xmplayer | No license stated | old/no clear XEX release | License/asset unclear. |
| batrider360 | https://github.com/PaulAtreides67/batrider360 | No license stated | versioned zip | No license; also game-content sensitivity check needed. |
| DaytonaUSA2 / Scud Race (wanszai) | https://github.com/wanszai/DaytonaUSA2 | No license stated | versioned zip | No license; likely needs original game data. |
| 360Health (belomaxorka) | https://github.com/belomaxorka/360Health | MIT | already in list | - |
| XellLaunch2 (mitchellwaite) | https://github.com/mitchellwaite/XellLaunch2 | MIT | already in list | - |

## Not suitable for the plugin catalogue (by current rules)

- No clear redistributable license / "All rights reserved" / missing license.
- Requires commercial game ROM/ISO/BIOS data bundled or unclear legal status for redistribution.
- PC-only tools (xenia, x360-native, etc.) — not Xbox 360 homebrew XEX packages.
- "Latest" / moving URLs (plugin generator expects fixed versioned URL).
- Archives containing non-FATX-safe paths or missing launch XEX (must pass `make_homebrew_list.py` checks).
- Homebrew stores/updaters that duplicate Lumen's own function but have unclear provenance/license (evaluate case-by-case).

## Suggested next additions (lowest risk)

1. **SwanStation-Xbox360** (xenosworks, GPL-3.0, versioned zip, clear Xbox360 asset).
2. **LAIKA 64** (GPL-2.0, versioned release, active maintainer).
3. **Witchaven 360** (GPL-2.0, bare `.xex` release, simple package).
4. **Starship/Dusklight Xenon** (CC0-1.0, versioned Xbox360 zips) after confirming no proprietary game data in package.

For each: add an `app(...)` entry in `tools/make_homebrew_list.py`, run `python3 tools/make_homebrew_list.py <id>` to fetch/hash, then sanity-check extracted paths and launch target on host.
