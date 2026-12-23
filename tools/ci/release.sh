#!/bin/bash
# release.sh <tag> <builds>: makes a draft GitHub release for a version tag, for .github/workflows/consoles.yml. A person
# reads it over and publishes it. <builds> has the workflow's downloads: lumen-xbox360/Lumen and lumen-original-xbox/Lumen.
# Run again for the same tag it replaces the draft's files and leaves its text; it won't touch a published release.
# DRY_RUN=1 makes the zips and notes.md in <builds>/release and stops there.
set -euo pipefail
TAG=$1
BUILDS=$(cd "$2" && pwd)
LUMEN=$(cd "$(dirname "$0")/../.." && pwd)
VERSION=${TAG#v}
OUT=$BUILDS/release
SOURCE=https://github.com/ExtraordinaryBen/lumen
cd "$LUMEN"

grep -qF "#define LM_VERSION \"$VERSION\"" src/core/lm_app.h ||
	{ echo "the tag is $TAG, but src/core/lm_app.h says $(grep 'define LM_VERSION' src/core/lm_app.h)" >&2; exit 1; }
# The version's part of CHANGELOG.md, without its heading, and an item a line: a release shows every line break.
CHANGES=$(awk -v version="$VERSION" '/^## / { on = ($2 == version || $2 == version ":"); next } on' CHANGELOG.md |
	awk '/^  +[^ -]/ { sub(/^ +/, ""); line = line " " $0; next } { if (NR > 1) print line; line = $0 } END { print line }')
[ -n "$CHANGES" ] || { echo "CHANGELOG.md has nothing for $VERSION" >&2; exit 1; }
[ -f "$BUILDS/lumen-xbox360/Lumen/lumen.xex" ] && [ -f "$BUILDS/lumen-original-xbox/Lumen/default.xbe" ]

rm -rf "$OUT"
mkdir -p "$OUT"
cat >"$BUILDS/lumen-xbox360/Lumen/README.txt" <<EOF
Lumen $VERSION, a dashboard for RGH and JTAG Xbox 360 consoles.

Copy this whole Lumen folder to your console (a USB drive or the hard drive) and start lumen.xex from your
dashboard or DashLaunch. docs/CONSOLE.md, in the source at $SOURCE, has the steps.

Lumen includes no games, keys or Microsoft SDK material. MIT licensed: LICENSE. THIRD_PARTY_NOTICES.md and the licenses
folder have the licenses of what it's built from.
EOF
cat >"$BUILDS/lumen-original-xbox/Lumen/README.txt" <<EOF
Lumen $VERSION, a dashboard for modded original Xbox consoles. This version is experimental.

Copy this whole Lumen folder to your console's hard drive (by FTP, for example) and start default.xbe from your
dashboard. docs/BUILDING.md, "The original Xbox", in the source at $SOURCE, says what works.

Lumen includes no games, keys or Microsoft SDK material. MIT licensed: LICENSE. THIRD_PARTY_NOTICES.md and the licenses
folder have the licenses of what it's built from.
EOF
(cd "$BUILDS/lumen-xbox360" && zip -qr "$OUT/lumen-$VERSION-xbox360.zip" Lumen)
(cd "$BUILDS/lumen-original-xbox" && zip -qr "$OUT/lumen-$VERSION-original-xbox.zip" Lumen)
(cd "$OUT" && sha256sum ./*.zip | sed 's#\./##' >SHA256SUMS.txt)
cat >"$OUT/notes.md" <<EOF
## Lumen $VERSION

A dashboard for RGH and JTAG Xbox 360 consoles, and (experimental) modded original Xboxes: your games as covers or a list, music, photos, an FTP server, Game Share between consoles, and Lua plugins.

**New in $VERSION**
$CHANGES

**Install**
1. Download the zip for your console and unzip it. It holds one \`Lumen\` folder.
   - Xbox 360 (RGH or JTAG): \`lumen-$VERSION-xbox360.zip\`
   - Original Xbox (modded): \`lumen-$VERSION-original-xbox.zip\`
2. Copy the folder to your console.
3. Start \`lumen.xex\` (360) or \`default.xbe\` (original Xbox) from your dashboard. [docs/CONSOLE.md]($SOURCE/blob/$TAG/docs/CONSOLE.md) has the 360's steps, and [docs/BUILDING.md]($SOURCE/blob/$TAG/docs/BUILDING.md#the-original-xbox) says what works on the original Xbox.

**Good to know**
- Early software: expect rough edges. Bugs go in the issues, with the version (Menu > Settings > System) and the log.
- It includes no games, keys or Microsoft SDK material, and is for homebrew on a console you own.
- Built by GitHub Actions with [xsdk](https://github.com/xenosworks/xsdk) and [nxdk](https://github.com/XboxDev/nxdk). Licenses: \`LICENSE\`, \`THIRD_PARTY_NOTICES.md\` and the \`licenses\` folder in each zip.

Full list of changes: [CHANGELOG.md]($SOURCE/blob/$TAG/CHANGELOG.md). \`SHA256SUMS.txt\` has the zips' checksums.
EOF
ls -l "$OUT"
[ -z "${DRY_RUN:-}" ] || exit 0

FILES=("$OUT/lumen-$VERSION-xbox360.zip" "$OUT/lumen-$VERSION-original-xbox.zip" "$OUT/SHA256SUMS.txt")
if DRAFT=$(gh release view "$TAG" --json isDraft --jq .isDraft 2>/dev/null); then
	[ "$DRAFT" = true ] || { echo "$TAG is published already; not changing it" >&2; exit 1; }
	gh release upload "$TAG" "${FILES[@]}" --clobber
else
	gh release create "$TAG" "${FILES[@]}" --draft --verify-tag --title "Lumen $VERSION" --notes-file "$OUT/notes.md"
fi
