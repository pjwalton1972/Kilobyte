# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
# Writes index.html for kilobyte-emu.com from the list of computers below.
# The screenshots in shots/ are the emulator's own pictures (see README.md here).
# Usage: python3 site/make.py
import html, json, os

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = "https://github.com/pjwalton1972/Kilobyte"
LATEST = REPO + "/releases/latest/download/"

# (maker, [(shot, name, year, desktop only)])
MAKERS = [
    ("Sinclair", [("zx81", "ZX81", "1981", False), ("spectrum", "ZX Spectrum 128", "1986", False), ("ql", "Sinclair QL", "1984", False)]),
    ("Amstrad", [("cpc", "Amstrad CPC 6128", "1985", False), ("pcw", "Amstrad PCW8256", "1985", False),
                 ("pc1512", "Amstrad PC1512", "1986", False), ("pc1640", "Amstrad PC1640", "1987", False)]),
    ("Camputers", [("lynx", "Camputers Lynx", "1983", False)]),
    ("Grundy", [("newbrain", "Grundy NewBrain", "1982", False)]),
    ("Research Machines", [("rm380z", "RM 380Z", "1977", False), ("rm480z", "RM LINK 480Z", "1982", False), ("nimbus", "RM Nimbus PC-186", "1985", False)]),
    ("Osborne", [("osborne1", "Osborne 1", "1981", False), ("osbexec", "Osborne Executive", "1982", False)]),
    ("Kaypro", [("kaypro", "Kaypro II", "1982", False)]),
    ("Acorn", [("atom", "Acorn Atom", "1980", False), ("bbc", "BBC Micro", "1981", False), ("electron", "Acorn Electron", "1983", False),
               ("archimedes", "Archimedes A3000", "1989", False)]),
    ("Commodore", [("pet", "PET 4032", "1980", False), ("vic20", "VIC-20", "1980", False), ("c64", "Commodore 64", "1982", False),
                   ("plus4", "Commodore Plus/4", "1984", False), ("c128", "Commodore 128", "1985", False), ("amiga", "Amiga 500", "1987", False)]),
    ("Apple", [("apple2", "Apple //e", "1983", False), ("lisa", "Lisa 2", "1984", False), ("mac", "Macintosh Plus", "1986", False),
               ("apple2gs", "Apple IIGS", "1986", False)]),
    ("Atari", [("atari800", "Atari 800XL", "1983", False), ("atarist", "Atari 1040 STF", "1986", False)]),
    ("IBM and compatibles", [("pc", "IBM PC/XT", "1983", False), ("pc486", "486 PC", "1992", False)]),
    ("Tandy", [("trs80", "TRS-80 Model I", "1977", False), ("coco", "Color Computer 2", "1983", False)]),
    ("Dragon Data", [("dragon", "Dragon 32", "1982", False)]),
    ("Oric", [("oric", "Oric Atmos", "1984", False)]),
    ("MSX", [("msx", "MSX", "1983", False)]),
    ("Texas Instruments", [("ti99", "TI-99/4A", "1981", False)]),
    ("Business computers", [("rainbow", "DEC Rainbow 100", "1982", False), ("apricot", "ACT Apricot PC", "1983", False),
                            ("victor9k", "Victor 9000", "1982", False), ("max80", "LOBO MAX-80", "", False)]),
]
HERO = ["spectrum", "amiga", "c64", "bbc", "pcw", "ti99", "mac", "cpc", "nimbus", "atarist", "archimedes", "pc", "lynx", "lisa", "vic20"]

APP_STORE = "https://apps.apple.com/us/app/kilobyte/id6845287064"
PLAY_STORE = "https://play.google.com/store/apps/details?id=uk.kilobyte"
FILES = [  # (os, label, file or full address, how to start it)
    ("windows", "Windows", "Windows 10 and 11, 64-bit", "Kilobyte-Windows-x64.zip",
     "Unzip it and run Kilobyte.exe from the folder. The first time, Windows may say it protected your PC: choose More info, then Run anyway."),
    ("macos", "Mac", "macOS 11 or later, Apple Silicon and Intel", "Kilobyte-macOS.zip",
     "Unzip it and move Kilobyte to Applications. The first time, right-click it and choose Open (on macOS 15, open it once, then choose Open Anyway in System Settings, Privacy &amp; Security)."),
    ("linux", "Linux", "Linux on a PC, 64-bit", "Kilobyte-Linux-x86_64.AppImage",
     'Make it executable (<code>chmod +x</code>) and run it. On Debian, Ubuntu or Mint, the <a href="' + LATEST + 'Kilobyte-Linux-x86_64.deb">.deb</a> installs it in the menu: <code>sudo apt install ./Kilobyte-Linux-x86_64.deb</code>. Or the <a href="' + LATEST + 'Kilobyte-Linux-x86_64.tar.gz">.tar.gz</a>.'),
    ("pi", "Raspberry Pi", "Raspberry Pi 4 and 5 with 64-bit Raspberry Pi OS, and other 64-bit ARM Linux", "Kilobyte-Linux-arm64.deb",
     'Install it with <code>sudo apt install ./Kilobyte-Linux-arm64.deb</code>, then start it from the menu (Games) or with <code>kilobyte</code>. Or the <a href="' + LATEST + 'Kilobyte-Linux-arm64.AppImage">AppImage</a> or <a href="' + LATEST + 'Kilobyte-Linux-arm64.tar.gz">.tar.gz</a>.'),
    ("haiku", "Haiku", "Haiku R1/beta6, 64-bit", REPO + "/releases/latest#haiku",
     "Double-click the package to install it, then start Kilobyte from Applications in the Deskbar menu."),
    ("android", "Android", "Android 11 or later", "Kilobyte-Android.apk",
     'Open it on your phone or tablet to install it; allow installs from your browser when it asks. '
     'Or get it from <a href="' + PLAY_STORE + '">Google Play</a>, which keeps it up to date for you. '
     'The download here is always the newest version: each update reaches Google Play once Google has approved it.'),
    ("ios", "iPhone and iPad", "iPhone and iPad, iOS 15 or later", APP_STORE,
     "Free on the App Store. It has the same computers as the Android version."),
]

def e(s): return html.escape(s, quote=True)

names = {s: (n, y) for _, ms in MAKERS for s, n, y, _ in ms}
shows = [{"src": "shots/%s.png" % s, "name": names[s][0], "year": names[s][1]} for s in HERO]

# One grid, oldest first; the maker under each name.
tiles = []
order = sorted(((y or "1982", maker, s, n, y, only) for maker, ms in MAKERS for s, n, y, only in ms), key=lambda t: (t[0], t[3]))
for _, maker, s, n, y, only in order:
    who = maker if maker not in ("Business computers", "IBM and compatibles", "Research Machines") else {"rainbow": "DEC", "apricot": "ACT", "victor9k": "Victor", "max80": "Lobo", "pc": "IBM", "pc486": "PC compatible",
                                                                                     "rm380z": "Research Machines", "rm480z": "Research Machines", "nimbus": "Research Machines"}[s]
    tiles.append(
        '      <figure class="machine">\n'
        '        <div class="shot"><img src="shots/%s.png" alt="%s starting up" loading="lazy"></div>\n'
        '        <figcaption><span class="what">%s</span><span class="when">%s%s</span>%s</figcaption>\n'
        '      </figure>' % (s, e(n), e(n), e(who), ", " + y if y else "",
                             '<span class="only">On Windows, Mac and Linux</span>' if only else ""))
gallery = ['    <div class="machines">\n%s\n    </div>' % "\n".join(tiles)]

rows = []
for os_, label, system, f, how in FILES:
    # (Haiku's package has its version in its name: site.js finds the newest; without it, the release page)
    url, text = (f.split("#")[0], "Kilobyte for Haiku (.hpkg)") if os_ == "haiku" else (f, "App Store") if f.startswith("https://") else (LATEST + f, f)
    rows.append('        <tr data-os="%s" data-label="%s"><th scope="row">%s</th><td class="file"><a href="%s">%s</a></td><td class="how">%s</td></tr>'
                % (os_, label, system, url, text, how))

first = shows[0]
page = open(os.path.join(HERE, "template.html")).read()
page = (page.replace("{{SHOWS}}", json.dumps(shows))
            .replace("{{FIRST_SRC}}", first["src"]).replace("{{FIRST_NAME}}", e(first["name"])).replace("{{FIRST_YEAR}}", first["year"])
            .replace("{{GALLERY}}", "\n".join(gallery))
            .replace("{{FILES}}", "\n".join(rows))
            .replace("{{REPO}}", REPO))
open(os.path.join(HERE, "index.html"), "w").write(page)
print("site/index.html: %d computers in the gallery, %d on the monitor" % (len(names), len(shows)))
