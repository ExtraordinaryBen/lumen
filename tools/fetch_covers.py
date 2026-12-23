#!/usr/bin/env python3
"""Fetches covers for Lumen's games from XboxUnity's community covers, as archived on archive.org in November 2023
(ITEM below), or for a title those have none for from the pack in github.com/fuwamocoanon/xbox360-nxe-boxart (PACK;
more titles, but 219x300), into a covers folder as <title ID>.jpg or .png, which Lumen looks for (docs/UI.md, "Covers"). Run on a
PC, then copy the folder to the console beside lumen.xex. Only the standard library.

  fetch_covers.py <covers folder> --db <lumen.db> [<title ID> ...] [--force]

The title IDs come from a lumen.db's games (copy it off the console after Lumen has run there) and from the command
line. Titles that already have a cover in the folder are left alone unless --force is given. For each title the
cover marked official is taken, else the best rated, else the newest; the front of the box, 440x600 or so."""
import argparse
import json
import os
import sqlite3
import sys
import time
import urllib.error
import urllib.request

ITEM = "https://archive.org/download/xboxunity-covers-fulldump_202311/xboxunity-covers-fulldump"
# At one commit, so what's there can't change.
PACK = ("https://raw.githubusercontent.com/fuwamocoanon/xbox360-nxe-boxart/"
        "d66f3251189a768116e72b55324f13242c02de02/packs/OGArt")
USER_AGENT = "Lumen fetch_covers.py"
# Between requests, to be gentle with archive.org.
PAUSE_S = 0.25


def fetch(url):
    """The bytes at url, or None when it isn't there."""
    request = urllib.request.Request(url, headers={"User-Agent": USER_AGENT})
    try:
        with urllib.request.urlopen(request, timeout=60) as response:
            return response.read()
    except urllib.error.HTTPError as error:
        if error.code == 404:
            return None
        raise


def title_ids_from_db(path):
    with sqlite3.connect(f"file:{path}?mode=ro", uri=True) as db:
        rows = db.execute("SELECT DISTINCT title_id FROM games WHERE title_id <> 0").fetchall()
    return [f"{row[0]:08X}" for row in rows]


def best_cover(covers):
    """The cover's ID: official first, then the best rated, then the newest."""
    def key(cover):
        return (bool(cover.get("official")), float(cover.get("rating") or 0), cover.get("uploaddate") or "")
    best = max(covers, key=key)
    # The ID is the last part of its URL ("http://XboxUnity.net/api/boxart/76").
    return best["url"].rstrip("/").rsplit("/", 1)[-1]


def extension(data):
    if data.startswith(b"\xff\xd8\xff"):
        return ".jpg"
    if data.startswith(b"\x89PNG\r\n\x1a\n"):
        return ".png"
    return None


def from_archive(title_id):
    """The title's best cover in the archive and what to call it, or None and why."""
    listing = fetch(f"{ITEM}/{title_id}.json")
    time.sleep(PAUSE_S)
    covers = json.loads(listing) if listing else []
    if not covers:
        return None, "no covers"
    cover_id = best_cover(covers)
    data = fetch(f"{ITEM}/{title_id}/{cover_id}/front.png")
    time.sleep(PAUSE_S)
    if not data or not extension(data):
        return None, f"cover {cover_id} isn't there or isn't an image"
    return data, f"{covers[0].get('name', '')}, cover {cover_id}"


def from_pack(title_id):
    """The title's cover in the pack, or None: 360 games and original Xbox games are in folders of their own."""
    for path in (f"x360/{title_id[:4]}/{title_id}.jpg", f"xdb/{title_id}.jpg"):
        data = fetch(f"{PACK}/{path}")
        time.sleep(PAUSE_S)
        if data and extension(data):
            return data
    return None


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("covers")
    parser.add_argument("title_ids", nargs="*", metavar="title_id")
    parser.add_argument("--db", help="a lumen.db, for its games' title IDs")
    parser.add_argument("--force", action="store_true", help="fetch covers the folder has already")
    args = parser.parse_args()

    title_ids = [t.upper() for t in args.title_ids]
    if args.db:
        title_ids += title_ids_from_db(args.db)
    title_ids = sorted(set(title_ids))
    for title_id in title_ids:
        if len(title_id) != 8 or any(c not in "0123456789ABCDEF" for c in title_id):
            sys.exit(f"{title_id}: not a title ID (eight hex digits)")
    if not title_ids:
        sys.exit("no titles: give --db or title IDs")
    os.makedirs(args.covers, exist_ok=True)

    fetched = kept = missing = 0
    for title_id in title_ids:
        have = [f"{title_id}{ext}" for ext in (".jpg", ".png") if os.path.exists(os.path.join(args.covers, f"{title_id}{ext}"))]
        if have and not args.force:
            print(f"{title_id}: has {have[0]}")
            kept += 1
            continue
        data, what = from_archive(title_id)
        if data is None:
            data = from_pack(title_id)
            if data is None:
                print(f"{title_id}: {what}")
                missing += 1
                continue
            what = "from the pack"
        ext = extension(data)
        for old in have:
            os.remove(os.path.join(args.covers, old))
        with open(os.path.join(args.covers, f"{title_id}{ext}"), "wb") as out:
            out.write(data)
        print(f"{title_id}: {what} ({len(data) // 1024} KB)")
        fetched += 1
    print(f"{fetched} fetched, {kept} already there, {missing} without one")


if __name__ == "__main__":
    main()
