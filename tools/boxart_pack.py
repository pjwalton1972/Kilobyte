#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
"""Make a Kilobyte Duo box art pack from archives of cover pictures.

    python3 boxart_pack.py [--folder NAME] OUTPUT.zip INPUT [INPUT ...]

--folder NAME uses only the pictures inside folders called NAME.

Each INPUT is a zip file or a folder of pictures (any layout: A-Z folders are
fine). From LaunchBox-style archives (folders such as "Box - Front",
"Box - Back", "Clear Logo", "Screenshot - Gameplay") only the front covers are
used, then cartridge labels for games with no box. The pack is one zip with every cover in a single folder:

  * names are the game title in plain words: "ManicMiner" becomes
    "Manic Miner", "Sands of Egypt, The" becomes "The Sands of Egypt",
    underscores become spaces; tags in brackets such as "(1983)(Bug-Byte)" stay;
  * media codes at the end ("_d7", "_k7", "_cart") are dropped, all-lower-case
    names get capitals;
  * "_" standing for "'" or ":" becomes "'" or " - ";
  * variant numbers ("Elite-01", "Elite-02", "Elite (2)") are dropped and any
    extra covers for the same game are kept as "Elite [alt].jpg",
    "Elite [alt 2].jpg"; the first is the one with the lowest number;
  * pictures are JPEG, quality 85, at most 600 pixels tall;
  * byte-identical duplicates are dropped.
"""
import hashlib
import io
import os
import re
import sys
import zipfile

from PIL import Image, ImageFile

ImageFile.LOAD_TRUNCATED_IMAGES = True   # keep what can be read of damaged pictures

IMAGE_EXT = {".png", ".jpg", ".jpeg", ".gif", ".bmp", ".webp", ".tif", ".tiff"}
MAX_HEIGHT = 600
# Codes some archives add after the title.
REGIONS = ["uk", "us", "usa", "eu", "europe", "de", "fr", "es", "it", "nl", "pl", "jp"]
PUBLISHERS = [
    "us[_ ]gold", "usg", "kixx", "accolade", "infocom", "ea", "synapse", "databyte", "ai", "datasoft",
    "bb", "synsoft", "lindasoft", "datamost", "americana", "broderbund", "avalon", "jv", "mastertronic",
    "firebird", "activision", "sierra", "epyx", "microprose", "ocean", "english", "atarisoft", "thorn",
    "tynesoft", "red[_ ]rat", "zeppelin", "codemasters", "ariolasoft", "rino", "mirage", "players",
]


# LaunchBox-style archives keep each kind of picture in its own folder: only
# these are used, in this order of preference.
FRONT_FOLDERS = ["box - front", "box - front - reconstructed", "fanart - box - front", "cart - front"]


ONLY_FOLDER = None   # --folder NAME: only pictures inside a folder of this name


def pick(path):
    """For a path inside an archive: (preference, region) or None to skip it.
    Folders not named like LaunchBox's are all used, with preference 0."""
    parts = [x.lower() for x in path.replace("\\", "/").split("/")[:-1]]
    if ONLY_FOLDER is not None:
        return (0, "") if ONLY_FOLDER in parts else None
    for i, part in enumerate(parts):
        if part in FRONT_FOLDERS:
            region = path.replace("\\", "/").split("/")[i + 1: -1]
            return FRONT_FOLDERS.index(part), (region[0] if region else "")
    return None


def inputs(paths):
    """Yields (name, bytes, preference, region) for every picture to use."""
    for p in paths:
        if os.path.isdir(p):
            files = []
            for root, _, fs in os.walk(p):
                files += [os.path.join(root, f) for f in sorted(fs)]
            launchbox = ONLY_FOLDER is not None or any(pick(os.path.relpath(f, p)) for f in files)
            for f in files:
                if os.path.splitext(f)[1].lower() not in IMAGE_EXT:
                    continue
                k = pick(os.path.relpath(f, p)) if launchbox else (0, "")
                if k is None:
                    continue
                with open(f, "rb") as fh:
                    yield os.path.basename(f), fh.read(), k[0], k[1]
        else:
            with zipfile.ZipFile(p) as z:
                infos = [i for i in z.infolist() if not i.is_dir()]
                launchbox = ONLY_FOLDER is not None or any(pick(i.filename) for i in infos)
                for info in infos:
                    base = os.path.basename(info.filename)
                    if base.startswith("._") or "__MACOSX" in info.filename:
                        continue
                    if os.path.splitext(base)[1].lower() not in IMAGE_EXT:
                        continue
                    k = pick(info.filename) if launchbox else (0, "")
                    if k is None:
                        continue
                    yield base, z.read(info), k[0], k[1]


# "Title_-Publisher-_kind" names (MSX Resources): what each kind of picture is worth.
KIND_RANK = [("front", 0), ("box", 1), ("cart", 2), ("tape", 2), ("frontback", 3), ("photo", 4)]
KIND_SKIP = ("back", "top", "side", "manual", "inlay", "label", "disk", "rear", "inside")


def title_of(filename):
    """(clean title, tags, variant number) for a picture's file name, or None to skip it."""
    name = os.path.splitext(filename)[0]
    m = re.match(r"^(.*?)_-(.+?)-(?:_(.*))?$", name)
    if m:
        kind = (m.group(3) or "front").lower()
        if any(k in kind for k in KIND_SKIP) and "frontback" not in kind:
            return None
        rank = next((r for k, r in KIND_RANK if k in kind), 5)
        name = m.group(1) + " (" + m.group(2).replace("_", " ") + ")"
        t = title_of(name + ".jpg")
        return (t[0], t[1], t[2] + rank * 10) if t else None
    tags = "".join(re.findall(r"\s*[\(\[][^\)\]]*[\)\]]", name))
    name = re.sub(r"\s*[\(\[][^\)\]]*[\)\]]", "", name)
    name = re.sub(r"_v\d+(\.\d+)*(_\d+)?$", "", name)     # "1943_v1.2", "3DPool_v1.2_0621"
    variant = 0
    m = re.search(r"[-_]0(\d)$", name)                 # "Elite-01", "Elite_02" (not "B-24", "Vol 2")
    if m:
        variant = int(m.group(1))
        name = name[: m.start()]
    m = re.search(r"\s*\((\d{1,2})\)$", tags)           # "Elite (2)"
    if m:
        variant = int(m.group(1))
        tags = tags[: m.start()]
    # Characters that can't be in file names were saved as "_":
    # "Dragon_s Eye" -> "Dragon's Eye", "Akalabeth_ World of Doom" -> "Akalabeth - World of Doom".
    name = re.sub(r"(?<=[A-Za-z])_(?=[st]\b)", "'", name)
    name = re.sub(r"_\s+", " - ", name)
    name = name.replace("_", " ")
    if " " not in name.strip():
        # CamelCase: "ManicMiner" -> "Manic Miner", "GalacticGames" -> "Galactic Games"
        name = re.sub(r"(?<=[a-z])(?=[A-Z0-9])|(?<=[0-9])(?=[A-Z][a-z])", " ", name)
        name = re.sub(r"\s*&\s*", " & ", name)
        name = re.sub(r"(?<=[A-Z])(?=[A-Z][a-z])", " ", name)
    m = re.match(r"^(.*),\s*(The|A|An|El|La|Le|Die|Der)$", name.strip(), re.I)
    if m:
        name = m.group(2) + " " + m.group(1)
    # Media codes at the end ("_d7" disk, "_k7" cassette, "_cart"): one cover per game,
    # disk first, the others as alternatives.
    m = re.search(r"[\s_-]+(d7|k7|cart|cartridge|disk|disc|tape|cass|cassette|rom)(?:[\s_-]+(\d))?$", name, re.I)
    if m:
        variant = max(variant, {"d7": 0, "disk": 0, "disc": 0, "cart": 1, "cartridge": 1, "rom": 1}.get(m.group(1).lower(), 2) * 10
                      + int(m.group(2) or 0))
        name = name[: m.start()]
    # Then country and publisher codes after the title ("adventureland_ai_uk"): kept as tags.
    while True:
        m = re.search(r"[\s_-]+(%s)$" % "|".join(REGIONS + PUBLISHERS), name, re.I)
        if not m or not re.search(r"[A-Za-z0-9]", name[: m.start()]):
            break
        code = m.group(1).replace("_", " ")
        tags = " (" + (code.upper() if len(code) <= 3 else code.title()) + ")" + tags
        name = name[: m.start()]
    name = re.sub(r"\s+", " ", name).strip(" -_.")
    if name and not re.search(r"[A-Z]", name):
        # all lower case: "ace of aces" -> "Ace of Aces"
        small = {"a", "an", "and", "at", "by", "for", "in", "of", "on", "or", "the", "to", "im", "der", "die", "das", "und"}
        ws = name.split(" ")
        name = " ".join(w if (i and w in small) else w[:1].upper() + w[1:] for i, w in enumerate(ws))
    name = re.sub(r'[\\/:*?"<>|]', "_", name)
    tags = re.sub(r"\s*([\(\[])", r" \1", tags).rstrip()
    # TOSEC-style extras: later disks or sides, and alternative / hacked dumps,
    # are only used when nothing better exists for the game.
    later = re.search(r"\((disk|disc|tape|side)\s*([2-9]|[b-z])\b|\((disk|tape)\s+[2-9]\s+of", tags, re.I)
    dump = re.search(r"\[(a|h|b|t|f|o|cr|tr|m|p)\d*\b", tags, re.I)
    if later or dump:
        variant += 1000
    return name, tags, variant


def to_jpeg(data):
    img = Image.open(io.BytesIO(data))
    img.load()
    if img.mode in ("RGBA", "LA", "P"):
        img = img.convert("RGBA")
        bg = Image.new("RGB", img.size, (0, 0, 0))
        bg.paste(img, mask=img.split()[-1])
        img = bg
    else:
        img = img.convert("RGB")
    if img.height > MAX_HEIGHT:
        img = img.resize((max(1, img.width * MAX_HEIGHT // img.height), MAX_HEIGHT), Image.LANCZOS)
    out = io.BytesIO()
    img.save(out, "JPEG", quality=85, optimize=True)
    return out.getvalue()


def main():
    if len(sys.argv) < 3:
        print(__doc__)
        sys.exit(1)
    args = sys.argv[1:]
    global ONLY_FOLDER
    if "--folder" in args:
        i = args.index("--folder")
        ONLY_FOLDER = args[i + 1].lower()
        del args[i:i + 2]
    out_path, paths = args[0], args[1:]
    found = {}           # title -> list of (variant, original name, bytes)
    seen = set()
    dupes = bad = 0
    for name, data, pref, region in inputs(paths):
        h = hashlib.sha1(data).hexdigest()
        if h in seen:
            dupes += 1
            continue
        seen.add(h)
        t = title_of(name)
        if t is None:
            continue
        title, tags, variant = t
        variant += pref * 100
        if region and region.lower() not in tags.lower():
            tags = tags + " (" + region + ")"
        if not title:
            bad += 1
            continue
        # One entry per title: releases with other tags become alternatives.
        found.setdefault(title.lower(), []).append((variant, title, tags, name, data))
    written = alts = 0
    with zipfile.ZipFile(out_path, "w", zipfile.ZIP_STORED) as z:
        for key in sorted(found):
            covers = sorted(found[key], key=lambda c: (c[0], len(c[2]), c[3]))
            for i, (variant, title, tags, name, data) in enumerate(covers):
                if i > 0 and variant >= 1000:
                    continue                      # another disk / dump of a game that has a cover already
                try:
                    jpg = to_jpeg(data)
                except Exception as e:
                    print(f"  skipped {name}: {e}")
                    bad += 1
                    continue
                suffix = "" if i == 0 else (" [alt]" if i == 1 else f" [alt {i}]")
                z.writestr(title + tags + suffix + ".jpg", jpg)
                written += 1
                alts += i > 0
    size = os.path.getsize(out_path) / 1e6
    print(f"{out_path}: {written} covers ({len(found)} games, {alts} alternatives), "
          f"{dupes} duplicates dropped, {bad} unreadable, {size:.0f} MB")


if __name__ == "__main__":
    main()
