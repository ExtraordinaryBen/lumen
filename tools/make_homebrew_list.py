#!/usr/bin/env python3
"""Writes plugins/homebrew/list.json, the homebrew that Lumen lists itself: downloads each package below, and puts down its
size and SHA-256 and each file's. Nothing in them is run or kept.
  python3 tools/make_homebrew_list.py [id ...]
With ids, only those are downloaded again; the others stay as list.json has them.

To add an app or a newer version, change APPS and run it. What belongs here: a direct link to one version's file (not
"latest", as the checksum is that file's), a license that lets anyone pass it on, and no game, BIOS or key files in it.
The serial goes up by one each time the list changes."""
import concurrent.futures
import hashlib
import io
import json
import pathlib
import re
import subprocess
import sys
import tempfile
import urllib.parse
import urllib.request
import zipfile

LIST = pathlib.Path(__file__).resolve().parent.parent / "plugins/homebrew/list.json"
CATEGORIES = [("emulators", "Emulators"), ("ports", "Ports"), ("games", "Games"), ("media", "Media"), ("tools", "Tools")]
GITHUB = "https://github.com/"


def app(id, name, author, category, license, version, url, launch, sentence, needs="", folder="", only=None, source=None):
    """folder is the one in the zip or 7z that's left out of the paths; only, the files wanted, when not all of them are."""
    if not url.startswith("https:"):
        url = f"{GITHUB}{url}"
    return {"id": id, "name": name, "author": author, "category": category, "license": license, "version": version,
            "url": url, "launch": launch, "sentence": sentence, "needs": needs, "folder": folder, "only": only,
            "source": source or "/".join(url.split("/")[:5])}


APPS = [
    app("harissa64", "Harissa64", "kernel64", "emulators", "GPL-2.0", "2.2.2",
        "kernel64/Harissa64/releases/download/v2.2.2/Harissa64-2.2.2.zip", "default.xex",
        "A Nintendo 64 emulator with HD texture packs and cheats.", "Your own games in its roms folder", "Harissa64"),
    app("harissadc", "HarissaDC", "kernel64", "emulators", "GPL-2.0", "0.5.3",
        "kernel64/HarissaDC/releases/download/v0.5.3/HarissaDC-0.5.3.zip", "default.xex",
        "A Dreamcast, NAOMI and Atomiswave emulator. A test version.", "Your own games in its games folder",
        "HarissaDC"),
    app("harissacube", "HarissaCube", "kernel64", "emulators", "GPL-2.0", "0.2.2",
        "kernel64/HarissaCube/releases/download/v0.2.2-beta/HarissaCube-0.2.2-beta.zip", "default.xex",
        "A GameCube and Wii emulator. A test version.", "Your own games in its games folder", "HarissaCube"),
    app("snes360-enhanced", "Snes360 Enhanced", "frankischilling", "emulators", "GPL-3.0", "0.40",
        "frankischilling/snes360-enhanced/releases/download/0.40/snes360-enhanced.v0.40.zip", "Snes360.xex",
        "A Super Nintendo emulator with search, favorites, cheats and achievements.", "Your own games",
        "snes360-enhanced"),
    app("fce360-enhanced", "FCE360 Enhanced", "frankischilling", "emulators", "GPL-3.0", "0.8.11",
        "frankischilling/fce360-enhanced/releases/download/fce360-enhanced0-8-11/FCE360-Enhanced-0.8.11-xex.zip",
        "fceux.xex", "An NES emulator with rewind, search, favorites and Lua scripts.", "Your own games",
        "fce360-enhanced"),
    app("advanxe360", "AdvanXe360", "ZenithUzu", "emulators", "GPL-2.0", "1.0.0",
        "ZenithUzu/AdvanXe360/releases/download/AdvanXe360v1.0.0-pre/AdvanXe360-v1.0.0.zip", "vbam.xex",
        "A Game Boy, Game Boy Color and Game Boy Advance emulator. A test version.",
        "Your own games in a Roms folder on the hard disk or a USB drive"),
    app("ioquake360-oa", "ioQuake360: OpenArena", "Mayo1970", "ports", "GPL-2.0", "1.0",
        "Mayo1970/ioQuake360/releases/download/v1.0/ioquake360_oa.xex", "ioquake360_oa.xex",
        "OpenArena, the free arena shooter made with Quake III's engine.",
        "OpenArena's baseoa folder beside it, from openarena.ws"),
    app("heretic360", "Heretic 360", "owl8319-source", "ports", "GPL-2.0", "0.8.5",
        "owl8319-source/heretic360/releases/download/v0.8.5/heretic.xex", "heretic.xex",
        "Raven's fantasy shooter of 1994.", "Your heretic.wad (version 1.3) beside it"),
    app("hexen360", "Hexen 360", "owl8319-source", "ports", "GPL-2.0", "0.2",
        "owl8319-source/hexen360/releases/download/v0.2/hexen.xex", "hexen.xex",
        "The sequel to Heretic, with three classes to play.",
        "Your hexen.wad (version 1.1) beside it, and hexdd.wad if you have Deathkings"),
    app("strife360", "Strife 360", "owl8319-source", "ports", "GPL-2.0", "0.6.2",
        "owl8319-source/strife360/releases/download/0.6.2/Strife360-v0.6.2.zip", "strife.xex",
        "The shooter of 1996 with towns, talk and quests.", "Your strife1.wad beside it, and voices.wad for speech",
        "Strife360"),
    app("anarch360", "Anarch360", "Fhoughton", "games", "CC0-1.0", "1.0.0",
        "Fhoughton/Anarch360/releases/download/v1.0.0/anarch360.xex", "anarch360.xex",
        "A shooter in the style of Doom, complete and in the public domain."),
    app("360sweeper", "360Sweeper", "XenonWojtan", "games", "MIT", "1.0.1",
        "XenonWojtan/360sweeper/releases/download/v1_0_1/360sweeperv1.0.1.zip", "360sweeper.xex",
        "Minesweeper, with statistics, texture packs and a tutorial.", folder="65656565/00080000"),
    app("gpu-player-360", "GPU Player 360", "HG-ERIK", "media", "GPL-3.0", "1.0",
        "HG-ERIK/gpu-player-360/releases/download/v1.0/GPUPlayer360-1.0.zip", "default.xex",
        "Plays videos from the hard disk, a USB drive or a disc, decoded by the graphics chip.", folder="GPUPlayer360"),
    app("360dvd", "360DVD", "GOffrier-DEV", "media", "GPL-2.0", "1.7.0",
        "GOffrier-DEV/360DVD/releases/download/v1.7.0/360DVD.xex", "360DVD.xex",
        "Plays DVDs, menus and all, and audio CDs."),
    app("multiplex360", "Multiplex360", "HG-ERIK", "media", "GPL-3.0", "0.5",
        "HG-ERIK/multiplex360/releases/download/v0.5/Multiplex360-0.5.zip", "default.xex",
        "Plays what's on your Plex server.", "A Plex server and account", "Multiplex360"),
    app("jellyfin360", "Jellyfin360", "CoolBeanApps", "media", "GPL-2.0", "0.23.0",
        "CoolBeanApps/Jellyfin360/releases/download/v0.23.0/Unofficial-JFin-360-0.23.0-Xbox360.zip", "default.xex",
        "Plays what's on your Jellyfin server.", "A Jellyfin server", "Unofficial JFin 360"),
    app("moonx360", "MoonX360", "fransley2", "media", "GPL-3.0", "0.2.7",
        "fransley2/MoonX360/releases/download/v0.2.7/MoonX360-v0.2.7.zip", "default.xex",
        "Plays your PC's games over the network.", "Sunshine or Apollo on the PC", "MoonX360"),
    app("xenonnow", "XenonNow", "PrincessGhostface", "media", "MIT", "0.1.9",
        "PrincessGhostface/XenonNow/releases/download/v0.1.9/XenonNow-v0.1.9.zip", "default.xex",
        "Plays your PC games from GeForce NOW. Unofficial: NVIDIA's terms don't allow other clients.",
        "A GeForce NOW account", "XenonNow"),
    app("tube360", "Tube360", "PedroHenrique0713", "media", "MIT", "0.4.6",
        "revive360/tube360/releases/download/v0.4.6/tube360-v0.4.6-xbox360.zip", "default.xex",
        "Native YouTube app for the Xbox 360. No PC needed.", "Internet on the console; correct date/time for HTTPS",
        "Tube360"),
    app("timefixer", "TimeFixer", "DerfJagged", "tools", "CC0-1.0", "1",
        "DerfJagged/TimeFixer/releases/download/v1/TimeFixer_by_Derf.zip", "TimeFixer.xex",
        "Sets the console's clock, also past 2025."),
    app("xdon", "XDON", "Eaton", "tools", "MIT", "1.0",
        "https://api.eaton-works.com/download/FATXplorer/XDON/XDON%20for%20Xbox%20360.zip", "XDON.xex",
        "Shares the console's drives with a PC over the network.", "FATXplorer on the PC", "XEX", ["XEX/XDON.xex"],
        GITHUB + "EatonZ/XDON"),
    app("360health", "360Health", "belomaxorka", "tools", "MIT", "0.6.0",
        "belomaxorka/360Health/releases/download/v0.6.0/360Health-0.6.0.zip", "360Health.xex",
        "Shows the state of the hard disk and the hardware. A test version.", folder="360Health"),
    app("360discscan", "360DiscScan", "belomaxorka", "tools", "MIT", "1.0.1",
        "belomaxorka/360DiscScan/releases/download/v1.0.1/360DiscScan-v1.0.1.zip", "360DiskScan.xex",
        "Checks how well a disc reads, and how fast.", "A disc"),
    app("orbit", "Orbit", "noahjrc", "tools", "GPL-3.0", "0.9.7",
        "noahjrc/Orbit/releases/download/v0.9.7/Orbit-v0.9.7.zip", "Orbit.xex",
        "Another dashboard, with games, apps and files. A test version.", folder="Orbit"),
    app("opendash", "OpenDash", "ClementDreptin", "tools", "MIT", "1.1.1",
        "ClementDreptin/OpenDash/releases/download/v1.1.1/OpenDash.zip", "OpenDash.xex",
        "Another dashboard, with games, files and DashLaunch plugins."),
    app("se7enzip", "Se7enZip", "FreshLabs", "tools", "GPL-3.0", "1.0",
        "FreshLabs-Interactive/Se7enZip/releases/download/v1.0/Se7enZip.xex", "Se7enZip.xex",
        "Unpacks 7z, RAR, zip and tar files."),
    app("xelllaunch2", "XellLaunch2", "mitchellwaite", "tools", "MIT", "2.2.0",
        "mitchellwaite/XellLaunch2/releases/download/v2.2.0/XellLaunch2_retail.xex", "XellLaunch2_retail.xex",
        "Starts XeLL, the loader for Linux and recovery."),
]


def sha(data):
    return hashlib.sha256(data).hexdigest()


def number(version):
    """1.2.3 as a number that goes up with it."""
    parts = [int(p) for p in version.split(".")] + [0, 0]
    return parts[0] * 1000000 + parts[1] * 1000 + parts[2]


def check_path(id, path):
    """As lm_package_path_ok has it."""
    if len(path) > 200 or any(not re.fullmatch(r'[ -~]{0,36}[!-~]', name) or name.endswith(".") or
                              re.search(r'[\\:*?"<>|]', name) for name in path.split("/")):
        sys.exit(f"{id}: {path!r} isn't a path a FATX disk takes")


def contents(data):
    """The (name, bytes) of each file in a zip or a 7z (which takes the 7z program)."""
    if data[:6] != b"7z\xbc\xaf\x27\x1c":
        with zipfile.ZipFile(io.BytesIO(data)) as z:
            # orig_filename: the name as the zip has it, which some written on Windows separate with '\'.
            return [(info.orig_filename, z.read(info)) for info in z.infolist()]
    with tempfile.TemporaryDirectory() as folder:
        package, out = pathlib.Path(folder, "package.7z"), pathlib.Path(folder, "out")
        package.write_bytes(data)
        subprocess.run(["7z", "x", "-y", f"-o{out}", str(package)], check=True, stdout=subprocess.DEVNULL)
        return [(path.relative_to(out).as_posix(), path.read_bytes()) for path in sorted(out.rglob("*"))
                if path.is_file() and not path.is_symlink()]


def entry(wanted):
    request = urllib.request.Request(wanted["url"], headers={"User-Agent": "Lumen-list"})
    with urllib.request.urlopen(request, timeout=300) as response:
        data = response.read()
    files = []
    bare = data[:4] == b"XEX2"
    if bare:
        files.append({"path": wanted["launch"], "size": len(data), "sha256": sha(data)})
    else:
        for original, content in contents(data):
            name = original.replace("\\", "/")
            inside = not wanted["folder"] or name.startswith(wanted["folder"] + "/")
            if name.endswith("/") or not inside or (wanted["only"] and name not in wanted["only"]):
                continue
            file = {"path": name[len(wanted["folder"]) + 1:] if wanted["folder"] else name, "size": len(content),
                    "sha256": sha(content)}
            if file["path"] != original:
                file["from"] = original
            files.append(file)
            if file["path"] == wanted["launch"] and content[:4] != b"XEX2":
                sys.exit(f"{wanted['id']}: {name} isn't an Xbox 360 program")
    for file in files:
        check_path(wanted["id"], file["path"])
    if wanted["launch"] not in [file["path"] for file in files]:
        sys.exit(f"{wanted['id']}: no {wanted['launch']} in it")
    package = {"url": wanted["url"], "size": len(data), "sha256": sha(data)}
    if bare:
        package["bare"] = True
    print(f"{wanted['id']}: {len(files)} files, {len(data)} bytes")
    made = {key: wanted[key] for key in ("id", "name", "author", "category", "sentence", "needs", "source", "license",
                                         "version", "launch")}
    return made | {"version_number": number(wanted["version"]), "package": package, "files": files}


def main():
    before = json.loads(LIST.read_text()) if LIST.exists() else {"serial": 0, "apps": []}
    kept = {a["id"]: a for a in before["apps"]}
    ids = sys.argv[1:]
    if unknown := set(ids) - {a["id"] for a in APPS}:
        sys.exit(f"not in APPS: {', '.join(sorted(unknown))}")
    with concurrent.futures.ThreadPoolExecutor(5) as pool:
        apps = list(pool.map(lambda a: kept[a["id"]] if ids and a["id"] not in ids and a["id"] in kept else entry(a),
                             APPS))
    if apps == before["apps"]:
        print("nothing changed")
        return
    made = {"format": 1, "serial": before["serial"] + 1, "url": GITHUB + "ExtraordinaryBen/lumen",
            "categories": [{"id": id, "name": name} for id, name in CATEGORIES], "apps": apps}
    LIST.write_text(json.dumps(made, ensure_ascii=False, separators=(",", ":")).replace('{"id":', '\n{"id":')
                    .replace('{"path":', '\n{"path":') + "\n")
    print(f"{LIST.name}: {len(apps)} apps, serial {made['serial']}, {LIST.stat().st_size} bytes")


main()
