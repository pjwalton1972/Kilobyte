# Kilobyte

Kilobyte emulates more than 30 classic home and personal computers, from the ZX81 and the ZX Spectrum to the
Amiga, the Archimedes and a 486 PC, in one app for **iPhone and iPad, Android, Windows, macOS, Linux, the Raspberry Pi and Haiku**. Every system runs the
same emulation code, so the computers behave the same everywhere. A Google Play edition is on its way.

On Android it fits any screen: phones, tablets, foldables, an external monitor, and **dual-screen handhelds such
as the Retroid Pocket Duo**, with the computer on one screen and its keyboard on the other. On a computer it's an
ordinary desktop app with a menu bar. Both have on-screen keyboards modelled on each real machine, take a real
keyboard, mouse and game controller, and keep what you save in your disk and tape files.

(It started out as Kilobyte Duo, for the Retroid Pocket Duo; on Android its files still live in the KilobyteDuo folder.)

## Download

The [latest release](https://github.com/pjwalton1972/Kilobyte/releases/latest) has Kilobyte for
**Android** (`Kilobyte-Android.apk`), **Windows 10 and 11** (`Kilobyte-Windows-x64.zip`), **macOS 11 or later**
on Apple Silicon and Intel (`Kilobyte-macOS.zip`, one app for both), **Linux** on PCs (`Kilobyte-Linux-x86_64.AppImage`,
a `.deb` for Debian, Ubuntu and Mint, or the `.tar.gz`) and the **Raspberry Pi 4 and 5** with 64-bit Raspberry Pi OS
(`Kilobyte-Linux-arm64.deb`, also for other 64-bit ARM Linux; an AppImage and `.tar.gz` too). There's a package for **Haiku** R1/beta6, 64-bit, too (`kilobyte-…-x86_64.hpkg`). The desktop versions need no installing; the release notes say how to start each one the first time.

For **iPhone and iPad** (iOS 15 or later), Kilobyte is free on the
[App Store](https://apps.apple.com/us/app/kilobyte/id6845287064), with the same computers as on Android.

ROMs: the Sinclair and Amstrad ROMs are included, with free replacements for the Commodore 64 (Open ROMs), the
Atari ST (EmuTOS) and the QL (Minerva). Other computers need your own copies of their ROMs, added under
**ROM files**; each computer says which files it needs.

## The computers

| Maker | Computers and models |
|---|---|
| Sinclair | ZX81 (1K, 16K RAM pack); ZX Spectrum 16K, 48K, 128K, +2, +2A/+2B, +3; QL (also with 512K, or Minerva) |
| Pentagon | Pentagon 128 (the Russian Spectrum clone, with TR-DOS) |
| Amstrad | CPC 464, CPC 6128; PC1512 (DOS Plus and GEM, MS-DOS 3.2; the 640 x 200 16-colour mode, the Amstrad mouse and joystick); PC1640 (EGA, MS-DOS 3.2 and GEM); PCW8256, PCW8512 and PCW9512 (CP/M Plus, Mallard BASIC, LocoScript; the 9-pin and daisywheel printers) |
| Acorn | System 3 and System 5; Atom; BBC Micro Models A, B, B+ and B+ 128; BBC Master 128 and Master Compact (the B, B+ and Master 128 with an optional 6502, 32016, Z80 or 80186 Second Processor (the Master 512, DOS Plus), or Torch's Z80; Acorn's Teletext Adapter, from .T42 captures or a live packet server; discs also as ImageDisk .IMD); Acorn Cambridge Workstation (32016, 4MB, Panos); Electron (with the Plus 1's printer and joystick ports and the Plus 3's discs); Archimedes A3000; and, under Torch, the CF240 (a BBC Micro with Torch's Z80, running CPN) |
| Commodore | PET 2001, 3032, 4032, CBM 8032, 8096, 8296, SuperPET; VIC-20 (unexpanded to +24K); Commodore 64; Commodore 16 and Plus/4; Commodore 128; Amiga 500, 500+ and 1200 |
| Apple | Apple ][, ][ plus, //e, enhanced //e, //c; Apple IIGS; Macintosh 512Ke and Plus; iMac G3 (233 to 600 MHz, up to 512 MB); Lisa 2/5 |
| Atari | 800XL; 520 ST, 520 STFM, 1040 STF (TOS or EmuTOS) |
| IBM and compatibles | IBM PC/XT; Tandy 1000 SX; a 486 PC (DX-33, DX2-66, DX4-100); a Pentium PC (Pentium MMX, 75 to 233 MHz, up to 256 MB) |
| Tandy | TRS-80 Model I and III; Color Computer 2 |
| Dragon Data | Dragon 32, Dragon 64 |
| Oric | Oric-1, Oric Atmos |
| MSX | MSX1, MSX2 |
| Texas Instruments | TI-99/4, TI-99/4A |
| DEC | Rainbow 100-B |
| ACT | Apricot PC / Xi; Victor 9000 / Sirius 1 |
| Lobo | MAX-80 |
| Plexus | P/20 |
| Research Machines | 380Z, LINK 480Z, Nimbus PC-186 |
| Osborne and Kaypro | Osborne 1, Osborne Executive; Kaypro II |
| Camputers | Lynx 48K, 96K, 128K |
| MITS | Altair 8800, with its front panel |
| IMSAI | IMSAI 8080, with its front panel |
| Processor Technology | Sol-20 (SOLOS or DPMON) |
| Torch | Triple X, a Unix workstation (the CF240 is with the BBC Micros) |
| Commodore | 900: the unreleased Unix-like workstation (graphics or text display), running Coherent |
| Olivetti | M20: PCOS and CP/M-8000 on a Z8001 (black and white, 4 or 8 colours) |
| Exidy | Sorcerer (with the BASIC, Word Processor or Development ROM PAC, or none) |
| Grundy | NewBrain AD (alone, with the Expansion Interface Module, with the EIM and discs, with a Datapack, a MicroPage or the PI box), NewBrain A |

The Android app leaves out the Lisa, Apricot, Victor 9000, Rainbow, Plexus, MAX-80 and the RM machines, which are only of interest
with their original business software and suit a computer better; the desktop versions have them all.

## What it does

- **Games library:** each computer's games shown as their box art, fetched for a whole collection at once (or a drawn tape, disk or cartridge for anything without a cover), in folders, sorted by name or by when you last played them.
- **Files:** tapes, disks, cartridges, snapshots and hard disk images in the usual formats, also inside ZIPs. Open a file and the right computer starts with it; a ZIP with several disks asks which to start with.
- **Saving:** what a program saves goes back into its disk or tape file. New blank disks and tapes for every computer that uses them; second drives (the Amiga's DF1:, the MAX-80's drive B); a real floppy drive for the Amiga through a Greaseweazle (computers only); hard disks for the 486 and Pentium PCs, PC/XT, Mac, Atari ST, Apple II, BBC and more.
- **Keyboards:** on-screen keyboards laid out like each real machine (several drawn from photos), a real keyboard mapped key by key, and text pasted in and typed for you.
- **Controllers and mice:** any game controller, with each computer's buttons set up for it and remappable; a mouse for the mouse-driven computers.
- **Save states:** save and load at any moment, and Resume puts you back where you left off.
- **Look:** six app looks (dark, light, midnight blue, home computer beige, green and amber screen) and keyboard colours; sharp whole-number scaling or fit to the screen; scanlines, shadow mask, glow and a curved CRT; green, amber and white monitors; flicker reduction.
- **What's on the disk:** a disk's directory, where picking a program types the command that loads and runs it.
- **Printing:** an Epson-compatible printer on the printer port of more than 35 of the computers (on the PET's IEEE-488 bus too), plus the ZX Printer for the Spectrum and ZX81; printouts print through the device's own printing or save as PDF or text.
- **Online:** a WiFi modem for telnet BBSes on more than 20 of the computers; Econet for the BBC, Master, Archimedes and Atom, with a built-in file server, AUN over the internet, Amcom's E-Net and SJ Research's MDFS server; Ethernet for the 486 and Pentium PCs.

## Using Kilobyte

### On Android

- **Two screens** (the Retroid Pocket Duo, or a phone plugged into a TV or monitor): the computer on the bigger screen, sharp and with its border, and its keyboard and controls on the other.
- **One screen:** in portrait the keys sit under the picture; in landscape they're drawn over it when wanted; on a foldable half open like a laptop, the picture is above the fold and the keys below.
- It lays itself out again when you turn the device, fold it or plug a screen in. A real keyboard (USB or Bluetooth) hides the on-screen keys while it's connected; a mouse drives the mouse computers; any game controller works.
- **The menu** has the computers, the game library, **Tapes, disks and drives**, each computer's settings (models, ROM files, joysticks and the like), save states, typing text, themes and display effects.

Default controls (every button can be changed in **Menu → Button mapping**, for each computer):

| Button | Action |
|---|---|
| D-pad / left stick | Joystick directions |
| A | Fire |
| B, X, Y | Keys the computer needs most (Space, Enter, 1 on the Spectrum) |
| L1 / R1 | Quick save / quick load |
| R2 (hold) | Fast forward |
| Start | Menu |
| Select | Swap screens (dual screen) / show the keyboard (single screen) |

On the touch keyboard, shift keys **latch** when tapped (they apply to the next key) and **lock** on a second tap.

### On Windows, macOS and Linux

Kilobyte opens in a window with a menu bar (on a Mac, in the menu bar at the top of the screen):

- **File:** Open (or drag a file onto the window, or pass it on the command line: [front-ends](docs/frontends.md) such as LaunchBox and ES-DE can choose the computer, full screen and how to quit), Open Recent, Resume, save and load state, blank disks and tapes, second drives, hard disks and CDs, what's on the disk, and swapping between the disks in a ZIP.
- **Edit:** Paste and Type Text. **Computer:** every computer and model, grouped by maker; reset, pause, fast forward, joysticks, controller buttons, the computer's own settings, the WiFi modem, Econet and ROM files. **View:** full screen, screen size, screen effects, monitor colour and the on-screen keyboard.
- **Keyboard and mouse:** your keyboard types into the computer, mapped as on Android. Click in the picture to capture the mouse for a mouse-driven computer; Ctrl+Option (Ctrl+Alt on Windows and Linux) releases it.
- **Shortcuts:** Cmd+O open, Cmd+R reset, Cmd+P pause, Ctrl+Cmd+F full screen, Cmd+S/L save/load state, Cmd+Q quit (Ctrl+Shift instead of Cmd on Windows and Linux). While the mouse is captured, Cmd combinations go to the emulated computer (for Apple-key games).
- **On-screen keyboards** appear by themselves when no keyboard is connected, for touch-screen PCs, and can be switched on and off in View.

Settings and your own ROMs go in the usual per-user app folder (`~/Library/Application Support/Kilobyte` on a Mac, `%APPDATA%\Kilobyte` on Windows, `~/.local/share/Kilobyte` on Linux). New disks, tapes, hard disks and the Econet file server's files go in `Documents/Kilobyte`, a folder per computer.

## More

- [Features in detail](docs/features.md): the WiFi modem, saving to disk and tape, each disk system and hard disk, the on-screen keyboards, typing text, what's on the disk, PC turbo, BBC sideways ROMs and Winchester, Econet and its file servers, ROM files.
- [The computers in detail](docs/computers.md): every computer's chips, models, disk systems and file types.
- [Development](docs/development.md): building, the project layout, tests and history.

## Building

Every push to `main` is built by GitHub Actions and published on the Releases page. To build it yourself:

- **Android:** `./gradlew assemblePublicRelease`, or open the folder in Android Studio and press Run. Without the project's release key the APK is unsigned; sign it with your own key to install it.
- **Windows, macOS, Linux:** `cmake -S desktop -B build && cmake --build build` (CMake 3.22 or later; it fetches SDL3 and Dear ImGui). For Windows, cross-compile from Linux with MinGW-w64: add `-DCMAKE_TOOLCHAIN_FILE=desktop/cmake/mingw-w64.cmake`.

More in [docs/development.md](docs/development.md): how the desktop app is put together, the project layout, the tests and the history.

## Credits

© 2026 Pete Walton. Made using AI from Claude. Licensed under the GNU GPL v3 or later.

## Legal

### Licence

Kilobyte is © 2026 Pete Walton and is free software under the GNU General Public License, version 3 or (at your option) any later version. The full text is in [LICENSE](LICENSE), and each source file says so in its SPDX line.

The licence covers Kilobyte's own code. The ROMs and the programs shipped beside the app keep their own licences, described below.

### Code from elsewhere

The notices for all of these are in `app/src/main/assets/licenses/NOTICES.txt`, which the app shows under **About → Open-source licences**.

| Part | Based on | Licence |
|---|---|---|
| TRS-80 character sets | xtrs (Tim Mann), via lkesteloot/trs80 | MIT-style, MIT |
| Plexus P/20 hardware model | plexus_20_emu (Sprite_tm and contributors) | MIT |
| Acorn System hardware details | MAME's acrnsys driver and Acorn bus cards (read for reference) | BSD-3-Clause |
| LOBO MAX-80 device logic | lobo_max80 | MIT |
| RM 380Z, 480Z, MQ2 and Nimbus hardware details | MAME's rm380z, rm480z, rm_mq2 and rmnimbus drivers (read for reference) | BSD-3-Clause |
| Amstrad PC1512 and PC1640 hardware details | MAME's pc1512, ams40041 and pc1640_iga drivers (read for reference) | BSD-3-Clause |
| Amstrad PCW hardware details | MAME's pcw driver; John Elliott's PCW hardware and keyboard notes (read for reference) | BSD-3-Clause; documentation |
| Camputers Lynx hardware details | MAME's camplynx driver and formats (read for reference) | BSD-3-Clause |
| Grundy NewBrain and COP420 details | MAME's newbrain driver and cop400 core (read for reference) | BSD-3-Clause |
| NewBrain Datapack and MicroPage paging | Chris Despoinidis' NB-Emulator V.3 (read for reference) | BSD-3-Clause |
| NewBrain PI box ports and paging | The NBUG PI box documentation (N.C.Bane, GFG, 1986-87) | Documentation |
| Altair 88-DCDD and North Star disc controller behaviour | SIMH AltairZ80 (Peter Schorn, Howard Harte, Mike Douglas; read for reference) | MIT-style |
| Altair and IMSAI terminal and panel fonts | Bedstead (Ben Harris) | CC0 |
| Sol-20 hardware details and its .SVT tapes | MAME's ptcsol driver and sol_cas format (read for reference) | BSD-3-Clause |
| Helios II disc formats (.SVH, Catweasel .RAW) and controller behaviour | Jim Battle's Virtual Helios utilities (read for reference) | GPL-2.0-or-later |
| Torch Triple X hardware details | MAME's triplex driver (Nigel Barnes) and 6800 family timings; the Torch Triple X emulator (Kokoboi, Crashedfiesta); all read for reference | BSD-3-Clause; none stated |
| Commodore 900 hardware details | kdedon's C900_MiSTer documents; Michal Pleban's commodore-900-emulator; Coherent's own drivers; all read for reference | GPL-2.0; MIT; BSD-3-Clause |
| Commodore 900 text display font | The VGA BIOS's 8 x 14 font (vgafonts.h) | Public domain |
| Olivetti M20 hardware details | MAME's m20 driver (Christian Groessler); kdedon's M20_MiSTer documents; both read for reference | BSD-3-Clause; none stated |
| Zilog Z8001 behaviour | MAME's Z8000 (Juergen Buchmueller, Ernesto Corvi; read for reference); programs recorded on a real Z8001 (tpaxia's z8000_test, by way of kdedon's K8000), used for testing only and not included | BSD-3-Clause; MIT |
| Exidy Sorcerer hardware details | MAME's sorcerer driver (Kevin Thacker, Robbbert; read for reference) | GPL-2.0-or-later |
| Sorcerer Micropolis disc controller behaviour | pico-sorcerer-2 (Fruit-bat; read for reference) | None stated |
| Osborne 1, Osborne Executive and Kaypro II hardware details | MAME's osborne1, osbexec and kaypro drivers (read for reference) | BSD-3-Clause |
| PET 6702 dongle, Lisa video PROM walk, Rainbow DC012 video, Victor 9000 floppy motor speed | MAME's mos6702, lisavideo, vtvideo and victor9k_fdc files | BSD-3-Clause |
| DMS disk unpacking | xDMS (Andre Rodrigues de la Rocha) | Public domain |
| AndroidX, Kotlin standard library | Google, JetBrains | Apache 2.0 |

No GPL code is compiled into the app. Parts that used to follow GPL code have been rewritten from the hardware documentation:

- the Apricot's 8089 I/O processor (core/i8089, 0.98.3)
- the Rainbow's floppy status bits (0.98.3)
- the boot sectors written on new PC disks (tools/pcboot.asm)

Keep NOTICES.txt up to date when adding code or libraries from elsewhere.

### Programs shipped beside the app

These are separate programs that run inside the emulated computers.

| Program | Used by | Licence | Source |
|---|---|---|---|
| OpenBIOS 1.1 | iMac G3 firmware | GPL v2 | roms/openbios in Ubuntu's source package qemu 1:8.2.2+ds-0ubuntu1.20 |
| QemuMacDrivers | iMac G3 screen driver for Mac OS | GPL v2 | gitlab.com/qemu-project/QemuMacDrivers |
| SeaBIOS and SeaVGABIOS 1.16.3 | 486 PC and Pentium PC firmware | LGPL v3 | Debian package seabios 1.16.3-2 |
| FreeDOS kernel 2043, FreeCOM 0.86 | PC DOS floppy (pc-freedos.img) | GPL v2 or later | FDOS/kernel `ke2043`, FDOS/freecom `com086` |
| CP/M 2.2 | CP/M system discs for the BBC, CPC, PCW, Spectrum +3, Altair/IMSAI, Kaypro II, Osborne 1 and Exidy Sorcerer (cpm22-*) | Free to use, change and distribute, by its owner's permission; our own BIOS GPL v3 or later | tools/cpm |
| CuteMouse 2.1 beta 4 | PC mouse driver | GPL v2 or later | davidebreso/ctmouse at commit `0dd8f324` |
| EmuTOS 1.4 (hatariB's 192K UK build) | Atari ST | GPL v2 or later | bbbradsmith/emutos, branch hatarib-custom-140 |
| Minerva 1.98a1 | Sinclair QL | GPL v2 | Inside the app (minerva-1.98a1-source.zip) |
| Open ROMs | Commodore 64 | LGPL v3 | MEGA65/open-roms at commit `ad178dbe` |

NOTICES.txt has the exact links. The licences screen shows the full GNU GPL v2, GPL v3 and LGPL v3 texts. A few points about the sources:

- **Minerva** is GPL v2 only, so its source has to come with the app. **About → Open-source licences → Save source code** writes it to KilobyteDuo/Sources.
- **The "v2 or later" programs** are passed on under GPL v3, which allows linking to the source instead.
- **When you update one of these programs,** update its version and source link in NOTICES.txt, and replace the Minerva zip if that ROM changes. Keep the sources of old releases available for three years.

### ROMs included

| ROMs | Rights | Why they can be included |
|---|---|---|
| ZX Spectrum 48K, 128K, +2 and +3; Interface 1 (edition 2); ZX81 (edition 3); QL JS ROM and IPC firmware | © Sinclair Research, now Amstrad | Amstrad allows them to be distributed for use with emulators, provided the copyright messages are not changed |
| Amstrad CPC 464 and 6128, AMSDOS, the RS232C interface ROM (v1.01) | © Amstrad (CPC BASIC © Locomotive Software) | The same permission from Amstrad |
| Amstrad PC1512 BIOS (40044/40043, V1) and character ROM (40045) | © Amstrad | The same permission from Amstrad |
| Amstrad PCW8256/8512 printer controller program (40026, the 8041) | © Amstrad | The same permission from Amstrad |
| Amstrad PC1640 BIOS (40044/40043, 88xx) and IGA EGA BIOS (40100) | © Amstrad (the EGA BIOS © Paradise Systems and Amstrad) | The same permission from Amstrad |
| Commodore 900 boot ROM and OpenCoherent 0.9.2 (github.com/MichalPleban/commodore-900-coherent) | © 1977-1995 Robert Swartz, and the OpenCoherent contributors | BSD 3-clause licence |
| Open ROMs, EmuTOS, Minerva, SeaBIOS, FreeDOS | Free software | See *Programs shipped beside the app* |

### ROMs for other computers

Other computers' ROMs aren't included. When a computer needs ROMs it doesn't have, it says which files and where to add them: that computer's settings → **ROM files**. Free replacements are built in for the Commodore 64 (Open ROMs), the Atari ST (EmuTOS) and the Sinclair QL (Minerva), and the Commodore 900 comes complete, with its boot ROM and the OpenCoherent system.

SJ Research's MDFS boot ROM and system floppy aren't included: you supply them (**Econet → SJ Research MDFS file server**).
