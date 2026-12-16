# RetroBeeb

A BBC Micro emulator, and an Econet server for Linux and the Raspberry Pi.

## RetroBeeb, the app

The BBC Micro Models A, B, B+ and B+ 128, the BBC Master 128 and Master
Compact, and the Acorn Cambridge Workstation (a 32016 running Panos), with
discs, hard discs, tapes, the 6502, 32016, Z80 and 80186 Second Processors, the Torch
Z80, the Teletext Adapter and Econet,
for Android, iPhone and iPad, Windows, macOS, Linux and the Raspberry Pi.
It's built from Kilobyte's code (which emulates many more computers) as a
BBC-only app in BBC colours:

- Android: `./gradlew -Pproduct=retrobeeb assemblePersonalRelease`
- Desktop: `cmake -S desktop -B build -DKILOBYTE_PRODUCT=retrobeeb -DKILOBYTE_DEV_ROMS=ON && cmake --build build`

The App workflow builds them all and publishes them as the `app-v…` release
(macOS when run by hand with "Build for macOS too").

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

```
sudo apt install ./retrobeeb-server_*.deb
```

Then open `http://<the machine's address>:8080/` in a web browser.

### Level 3

The BBC's ROMs and Acorn's Level 3 software aren't included. Add your own
copies on the Level 3 page: the ROMs (`bbc-os12.rom`, `bbc-basic2.rom`,
`bbc-dfs226.rom`, `bbc-adfs130.rom`, `bbc-dnfs.rom`, `bbc-tube6502.rom`) and
Level 3's files (`FS3-092`, `WFSInit` and the rest). The first time it
starts, the server sets up a new 10 MB hard disc for it with WFSInit and
starts the file server; after that it starts straight away. BBCs log in with
`*I AM SYST` (station 254 unless you choose another).

### MDFS and E-Net

Switch them on in Settings and add your own files on their pages: for the
MDFS, SJ's MDFS 1.03 boot ROM and the 800K system floppy (users log on with
`*I AM 252 SYST SYST` on the MASTER disc); for E-Net, Amcom's WFS 6.34B ROM,
then make a Winchester with the manager's password. The MDFS page has the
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
