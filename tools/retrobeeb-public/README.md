# RetroBeeb

A BBC Micro, Electron, Atom and Acorn System emulator, and an Econet server for Linux, the Raspberry Pi, Windows and the Mac.

## RetroBeeb, the app

The BBC Micro Models A, B, B+ and B+ 128, the BBC Master 128 and Master
Compact, the Acorn Electron (with its Plus 1 and Plus 3) and Atom, the Acorn
System 3 and System 5 (the rack computers before them), and the
Acorn Cambridge Workstation (a 32016 running Panos), with
discs, hard discs, tapes, the 6502, 32016, Z80 and 80186 Second Processors, the Torch
Z80, the Teletext Adapter and Econet,
for Android, iPhone and iPad, Windows, macOS, Linux, the Raspberry Pi and Haiku.
It's built from Kilobyte's code (which emulates many more computers) as
an app for Acorn's 8-bit computers, in BBC colours:

- Android: `./gradlew -Pproduct=retrobeeb assemblePublicRelease`
- Desktop: `cmake -S desktop -B build -DKILOBYTE_PRODUCT=retrobeeb && cmake --build build`

The App workflow builds them all and publishes them as the `app-v…` release:
download RetroBeeb for your system from the latest one. On iPhone and iPad,
get it free from the [App Store](https://apps.apple.com/app/retrobeeb/id6848874536),
and on Android from [Google Play](https://play.google.com/store/apps/details?id=uk.retrobeeb).

`RetroBeeb-Switch.zip` is for a Nintendo Switch that already runs homebrew:
unzip it to the top of the SD card and start RetroBeeb from the Homebrew Menu.
**+** opens the menu and **-** the BBC keyboard; the touch screen works too.
Discs go in `switch/RetroBeeb/BBC Micro`, or anywhere on the card.

`RetroBeeb-Vita.vpk` is for a PlayStation Vita that already runs homebrew:
copy it over with VitaShell and install it. **START** opens the menu and
**SELECT** the BBC keyboard; the touch screen works too. Discs go in
`ux0:data/RetroBeeb/BBC Micro`.

RetroBeeb comes with the ROMs every model and expansion needs, as other BBC
emulators do (your own copies, from its ROM files settings, are used in their
place). It also comes with discs, put in an "Included discs" folder in its BBC
games folder the first time it starts: Acorn's Welcome disc, the ARM
Evaluation System's six discs (ARM BASIC, the assemblers, C, Lisp, Prolog,
Fortran 77), the Z80 Second Processor's CP/M discs, the Torch's utilities,
the Master 512's DOS Plus, the Cambridge Workstation's Panos on a Winchester,
a teletext capture, Acorn DOS and BASIC for the System 3 and 5, and the Music 5000's system disc (on a Master: *EXEC
!BOOT, then *EXEC runner for Music Studio) with Hybrid's AMPLE Nucleus ROM.

### Front-ends

LaunchBox, ES-DE, Daijisho, Pegasus and the like can start games in RetroBeeb: see [docs/frontends.md](docs/frontends.md).

## RetroBeeb Server

An Econet server that runs the real file servers on emulated hardware:

- Acorn's Level 3 file server, on a BBC Micro with a 6502 Second Processor and
  a Winchester,
- SJ Research's MDFS, its server box emulated as hardware running SJ's own
  software from its system floppy,
- Amcom's E-Net file server, on a BBC running Amcom's WFS with its Winchester,

and joins them to:

- machines that speak AUN (Econet over UDP): BeebEm, b-em, RISC OS,
  Kilobyte and other bridges, each listed by station number and address,
- a real Econet, through a Pi Econet Bridge HAT on a Raspberry Pi,
- a simpler built-in file server that keeps its files in a folder.

Everything is set up from a web page.

### Installing

Download the package for your machine from the latest release:

| Machine | Package |
| --- | --- |
| Raspberry Pi with 64-bit Raspberry Pi OS (`uname -m` says `aarch64`) | `retrobeeb-server_…_arm64.deb` |
| Raspberry Pi with 32-bit Raspberry Pi OS (`armv7l`) | `retrobeeb-server_…_armhf.deb` |
| A PC or a virtual machine running Debian or Ubuntu | `retrobeeb-server_…_amd64.deb` |

They need Raspberry Pi OS bookworm, Debian 12 or Ubuntu 24.04, or later.

On Windows and the Mac the server is a tray / menu bar app, with a menu to
open the admin page or stop the server:

| Machine | Download |
| --- | --- |
| Windows 10 or 11 (64-bit) | `RetroBeeb-Server-Windows-x64.zip`: unzip it anywhere and run `RetroBeeb Server.exe` |
| A Mac with macOS 11 or later | `RetroBeeb-Server-macOS.zip`: move `RetroBeeb Server` to Applications, and open it with right-click > Open the first time |

Everything works as on Linux apart from the Pi Econet Bridge HAT, which only a
Raspberry Pi can have: a Mac or PC joins the network over AUN.

```
sudo apt install ./retrobeeb-server_*.deb
```

Then open `http://<the machine's address>:8080/` in a web browser.

### Level 3

The server comes with what each file server needs: "Set up all the file
servers" on the Overview page puts it in place and switches them on (or add
your own copies on the Level 3 page: the ROMs `bbc-os12.rom`, `bbc-basic2.rom`,
`bbc-dfs226.rom`, `bbc-adfs130.rom`, `bbc-dnfs.rom`, `bbc-tube6502.rom`, and
Level 3's files, `FS3-092`, `WFSInit` and the rest). The first time it
starts, the server sets up a new 10 MB hard disc for it with WFSInit and
starts the file server; after that it starts straight away. BBCs log in with
`*I AM SYST` (station 254 unless you choose another).

### MDFS and E-Net

The one-click set-up gives the MDFS SJ's MDFS 1.03 boot ROM and its 800K
MASTER system floppy (users log on with `*I AM 252 SYST SYST`), and E-Net
Amcom's WFS 6.34B ROM; E-Net then needs a Winchester, made on its page with
the manager's password. Your own copies can be added on their pages instead. The MDFS page has the
box's serial terminal (SJ's monitor and utility program, in utility mode);
the E-Net page has the server's `*REPORT` console.

E-Net doesn't use Econet's addressing, so over AUN its frames travel whole in
a packet type of RetroBeeb's own: Kilobyte and RetroBeeb with Amcom's E-Net
client reach it; other AUN software doesn't.

### The Pi Econet Bridge HAT

The server drives the HAT through its kernel module, `econet-gpio`, from
Chris Royle's Pi Econet Bridge. Install that first, as its instructions say;
installing this package then stops and disables the Bridge's own programs
(`econet-hpbridge`), which it replaces. On first start the server takes the
AUN stations, the Econet and its clock from the Bridge's settings.

The network clock's period and mark are set from the web page (HATs from
v2 r2a). Termination is set with the HAT's DIP switches.

### AUN

Each station the server runs (and each real station on the Econet) has its
own UDP port on the machine's address: 10000 + its station number, as the
Pi Econet Bridge numbers them. Give that address and port to the machine
that connects; list the machines that connect on the Stations page, or let
the server give unlisted ones a station number of their own.

## Licence

GPL-3.0-or-later. Copyright (C) 2026 Pete Walton.
