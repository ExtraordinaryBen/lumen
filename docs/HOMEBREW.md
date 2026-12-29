# Homebrew

**Menu > Games > Get homebrew** (the bundled `homebrew` plugin, Xbox 360 only) lists emulators, ports, games, media players
and tools from two places: Lumen's own list, which comes with it, and
[xenosworks' homebrew catalogue](https://github.com/xenosworks/homebrew-app-catalogue), fetched each time. A on one shows its picture, what it is, what it needs and its size, with buttons to install, update, start or remove it.

- **Where it goes:** `hdd:\Apps\<id>`, one of Lumen's default game folders, so it's among the games afterwards. If
  `lumen.ini` names other folders, add `hdd:\Apps` in Menu > Games > Game folders, or start the app from its dialog.
- **What it needs:** ports and emulators don't come with games. What to add, and where, is in the app's dialog.
- **Removing** deletes the files that came with the app. What you or the app added, such as games and saves, stays.
- **Covers** for xenosworks' apps come with Lumen (docs/UI.md, "Covers").

## Lumen's list

`plugins\homebrew\list.json` links straight to where each author publishes a version, with its checksums; Lumen hosts none
of them. An app is on it only if its license lets anyone pass it on and its package has no game, BIOS or key files.
**Being listed doesn't mean it was tried on a console or checked for malware.**

A package is a zip, a 7z or a bare `.xex`. For a 7z, the tool below needs the `7z` program.

As the checksums are one version's, a new version needs a new list: change `APPS` in `tools/make_homebrew_list.py` and
run it, which downloads the packages and writes the list again. If an author takes a file away, installing says so. An app
in both lists is shown once, as the catalogue has it.

## What's checked

- The catalogue is signed (ECDSA P-256), and used only when the signature is the key's in `plugins\homebrew\key.pem`.
  One older than the last seen is refused too. Then the last good one, kept in `homebrew\` beside `lumen.xex`, is shown.
- Each package's SHA-256, then the size and SHA-256 of each file in it, must be the catalogue's. Files are written as
  `<name>.part` and put in place only once all are right, so a failed or cancelled update leaves the app as it was.
- Lumen's own list isn't signed: it's part of Lumen. Its packages and files are checked the same way.
- Apps by anyone but xenosworks are asked about before they're installed. The checks say a file is the one that was
  listed, not that it's safe: homebrew has the whole console to itself.

Each app's folder has an `app.json`, the receipt xenosworks' Homebrew App Store writes, so either can update or remove
what the other installed. Where an app's `.xex` isn't called `default.xex`, the receipt is also how Lumen knows the
folder is an app.

## Another catalogue

Put its URL in `plugins\homebrew\source.txt` and its public key in `plugins\homebrew\key.pem`; its signature is at the
same URL with `.sig` added. The format is the one xenosworks' `store_catalogue.py` writes.
`tests/homebrew/catalogue.py` makes a small one, for the tests.
