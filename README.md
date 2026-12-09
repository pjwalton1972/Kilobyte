# Kilobyte

An emulator for 8-bit (and later 16-bit) home computers, designed for dual-screen Android handhelds
such as the **Retroid Pocket Duo**, and for any other Android device: one or two screens, portrait or landscape,
foldables, an external monitor, a real keyboard, mouse and game controller. (It was called Kilobyte Duo; its
files still live in the KilobyteDuo folder.)

- **Top screen:** the computer's display, sharp integer scaling (4× on the Duo, border included), optional scanlines.
- **Bottom screen:** a touch keyboard modelled on the real machine (keywords, symbol-shift characters) plus a toolbar. It switches between the 48K rubber keyboard and the 128K/Spectrum+ keyboard (with DELETE, EDIT, BREAK, cursor keys...) to match the model.
- **Built-in controls:** the D-pad, left stick and buttons drive a joystick or any key you choose.

## Version 0.5: ZX Spectrum 48K/128K, Amstrad CPC 464/6128, Commodore 64 with 1541

| Feature | Status |
|---|---|
| Z80 CPU | Complete, passes the ZEXDOC and ZEXALL instruction test suites |
| Display | Per-8-pixel border timing (loading stripes), FLASH, BRIGHT |
| Computers | ZX Spectrum 128K (default), 48K, 16K, grey +2, +2A/+2B, +3 and the Pentagon 128 clone, switchable from the menu; snapshots pick the right one automatically |
| 128K | Memory paging, 128K editor ROM and menu, AY-3-8912 music chip |
| +3 | +2A/+3 paging (four ROMs, all-RAM modes), +3 BASIC and +3DOS, uPD765 with `.DSK` disks (standard and extended, read and write); Loader boots the disk |
| Pentagon 128 | The Russian clone with its Beta 128 disk interface: TR-DOS 5.03 on a WD1793, `.TRD` disks (read and write) and `.SCL` archives; a disk boots its "boot" program |
| Interface 1 | Plugged into the 16K, 48K, 128K and +2 when a Microdrive cartridge goes in: the shadow ROM, Microdrive 1 and 2 with `.MDR` cartridges (FORMAT, SAVE, LOAD, CAT, ERASE; written back to the file); RUN after switching on loads "run"; the menu makes a blank cartridge. Not the network; the RS232 port goes to the WiFi modem |
| Sound | Beeper, AY (3 tone channels, noise, envelopes), plus tape loading noise |
| Files | Tapes `.TAP`, `.TZX` (including CSW and generalized-data blocks), `.PZX`, `.CSW`; snapshots `.SNA`, `.Z80`, `.SZX`; `.RZX` input recordings play back, then you take over; disks `.DSK` (+3), `.TRD`, `.SCL` (Pentagon); Microdrive cartridges `.MDR` (Interface 1); also inside `.ZIP` |
| Tape loading | Instant for standard blocks; real-time with automatic fast-forward for turbo and custom loaders; motor auto start/stop |
| Joysticks | Kempston, Sinclair 1 and 2, Cursor/Protek, QAOP; a Kempston mouse is plugged in too |
| Save states | Quick save/load per game; "Resume last game" in the menu returns to exactly where you left off |
| Physical keyboard | Bluetooth/USB keyboards type straight into the emulated machine |
| Themes | Menu → Themes: the app's look (dark, light, midnight blue, beige, green screen, amber screen), the on-screen keyboard (each computer's own, or one style for all), a monitor colour per computer (green, amber, white, paper white, blue-white phosphor); Display: scanlines, shadow mask, glow and a curved screen, or the "Classic CRT" set in one go |

### WiFi modem

Menu → WiFi modem: off unless switched on. Like the serial-to-WiFi boxes for real retro computers, the computer's serial port talks to a Hayes-style modem that connects over the internet (telnet BBSes and the like).

| Feature | Status |
|---|---|
| Commands | `ATDT host:port` (port 23 if left out), `ATDS n` / `ATD n` (phonebook entry), `A/` redial, `+++` (with a second's pause either side), `ATO`, `ATH`, `ATZ`, `ATE`, `ATV`, `ATQ`, `ATI` (help and the phonebook), `AT$T0/1` telnet negotiation off/on; other common commands are accepted |
| Telnet | Answers the server's option requests (lets it echo, suppresses go-ahead), passes 255 through doubled |
| Phonebook | In the menu: dial, add, remove; starts with a few well-known retro BBSes |
| Computers so far | C64 and C128 (a Swiftlink cartridge at $DE00 with NMI, when no other cartridge is in), Plus/4 (its built-in 6551), Apple II (a Super Serial Card in slot 2; the //c's own modem port), BBC Micro (RS423: the 6850 and serial ULA), Spectrum 128/+2/+2A/+3 (the RS232 port on the AY's I/O port, at the speed FORMAT "p" sets), QL (SER1/SER2: out through the ZX8302, in through the IPC's own firmware), MSX (an RS-232C cartridge with its ROM in slot 1 when no game is in: CALL COMTERM is a terminal), PC/XT and Tandy 1000 (a 16450 UART as COM2 at 2F8h, IRQ 3; the BIOS only finds it if the modem was on when the PC started), Atari ST (the MFP's USART: the modem port), Amiga (Paula's serial port), Macintosh (the modem port, SCC channel A), Apple IIGS (port 2, SCC channel B: DCD stays on so the firmware will send AT commands), Lisa (serial A), DEC Rainbow (the comm port, 7201 channel A), Archimedes (the 6551 serial port), Amstrad CPC (the Amstrad RS232C interface: its ROM as upper ROM 1, a Z80 DART and 8253; |TERMINAL is a terminal. Switch the modem on, then reset, so the ROM signs on), Atari 800XL (an 850 interface's R: device, done in the emulator with no 850 ROM: OPEN #1,13,0,"R:", XIO 40 for concurrent mode, XIO 38 for translation), Dragon 64 (its built-in 6551 at &FF04), Tandy CoCo 2 (a Deluxe RS-232 Pak, 6551 at &FF68, when no cartridge is in; its interrupt on CART/FIRQ), TRS-80 Model I and III (the RS-232-C interface: a UART at ports E8-EB), VIC-20 (a VIC-1011A on the user port, bit-banged by the KERNAL: OPEN 2,2,0,CHR$(8) is 1200 baud), TI-99/4A (the TI RS232 card with its DSR ROM at CRU >1300: OPEN #1:"RS232.BA=1200"), Spectrum 16K/48K/128K/+2 (the Interface 1's RS232 port, plugged in while the modem is on: FORMAT "b";9600: OPEN #4;"b"), Apricot (SIO channel A), Victor 9000 (7201 channel A: serial port A), LOBO MAX-80 (SIO channel A), Plexus P/20 (the second serial port, UART A channel A) |

The serial chips run at the baud rate the program sets; bytes wait for the receiver instead of being lost. Carrier detect follows the connection.

### Saving to disk

Disks are written back to their files as they're used. On the C64, C128, VIC-20 and Plus/4, SAVE "NAME",8 now writes into the .D64 with the fast virtual drive, and with the real 1541 what the drive writes is decoded back into the .D64 (so OPEN/PRINT#, SCRATCH and the rest work too in that mode). Settings → New blank disk makes a ready-to-use disk for the C64/C128/VIC-20/Plus/4 (.D64), +3 and CPC (.DSK), BBC (.SSD), Atom, MSX, PC and Atari ST (formatted FAT), Atari 800 (DOS 2 .ATR), TI-99, and unformatted ones for the Apple II (INIT HELLO), IIGS, Mac, Amiga, Archimedes and Victor 9000 that their own software formats.

### Saving to tape

SAVE to tape works on the Spectrum (the ROM's blocks go on the end of the .TAP or .TZX, or a new .TAP), CPC (the cassette signal is recorded into the .CDT, or a new one), C64/C128, VIC-20 and PET (recorded into the .TAP, or a new one), Plus/4 (.T64), BBC Micro and Electron (.UEF), MSX (.CAS: CSAVE, SAVE "CAS:"), Atari 800 (.CAS: CSAVE, SAVE "C:"), Oric (.TAP), Dragon and CoCo (.CAS, from the sound of the DAC), TRS-80 (.CAS), Atom (.TAP of kernel blocks) and ZX81 (each SAVE makes a .P81). The tape file that's in is updated as you save; with none in (or after Tape and disk → New blank tape), a new "Saved tape N" file is made in the computer's folder. As on a real recorder the tape is left at its end: rewind it to LOAD what you saved.

### Dragon and CoCo disks

Putting a disk in (.VDK or .DSK) plugs in the disk system: DragonDOS 1.0 on the Dragon (WD2797 at &FF40, DRQ on the cartridge FIRQ line, INTRQ on NMI), Disk BASIC 1.0 on the CoCo (WD1793 at &FF48, the CPU halted until each byte as on the real controller). Reading, writing and formatting (DSKINIT / DSKINI0) all work and go back into the image file. New blank disk makes an unformatted one to format.

### Electron Plus 3

Putting an Electron disc in (.ADF/.ADL for ADFS, .SSD/.DSD for DFS) plugs in a Plus 3: a WD1770 at &FCC4 (its NMIs move the bytes), ADFS in ROM 4 and Acorn's 1770 DFS in ROM 5. *ADFS or *DISC picks the filing system; reading, writing and saving go back into the file. New blank disk makes formatted ADFS and DFS discs.

### TRS-80 disks

Putting a disk in (.DSK as JV1 or JV3) fits the disk system: on the Model I the Expansion Interface (FD1771 at 37EC, drive select at 37E0, its 40 Hz clock interrupt), on the Model III its own FD1793 (ports F0-F4, NMI on INTRQ, the WAIT line for the data port). The ROM boots the disk in drive 0 as on the real machine; reads and writes go back into the image. You'll need a DOS disk (TRSDOS, NEWDOS, LDOS...) of your own; New blank disk makes unformatted JV1 and JV3 images for its FORMAT.

### Oric Microdisc

Putting an Oric disk in (.DSK, MFM_DISK or ORICDISK) plugs in a Microdisc: a WD1793 at &310, its control port at &314 (drive, side, density, the EPROM and BASIC ROM switches) and its IRQ and DRQ lines at &314/&318. The Microdisc EPROM boots the disk as on the real machine, so Sedoric (or OricDOS) starts from it; SAVE, DEL and the rest write back into the image, raw MFM tracks included. New blank disk gives an empty Sedoric 4 system disk.

### Mac Plus SCSI hard disk

The Mac Plus has its NCR 5380 SCSI chip with a hard disk at ID 0 (Settings → Hard disk (SCSI), or open an .HDA image, or any image with Apple's partition map). The ROM finds it, loads its driver from the disk and mounts it; a disk with a System Folder starts up on its own, without the System floppy. Make a new 20, 40 or 80 MB disk from the menu: it comes partitioned with Apple's SCSI driver, and the Mac offers to initialise it the first time. Drag the System Folder across and it's a startup disk. Writes go back into the image file. BlueSCSI/RaSCSI .HDA images work as they are.

### Atari ST ACSI hard disk

The ST's DMA port has an ACSI hard disk at device 0 (Settings → Hard disk (ACSI), or open an .HD image). ACSI commands and ICD's extended commands both work, with the data moved by the DMA chip. The new **Atari 1040 STF (EmuTOS)** model runs EmuTOS, the free TOS, which uses the disk as drive C by itself: make a new 32, 128 or 256 MB disk (PC-style partition, FAT16) and it's ready to use. Atari's own TOS needs a hard disk driver on the disk (AHDI, HDDRIVER...), as on the real machine; images set up with one start up from the disk. Writes go back into the image file.

### Apple II hard disk (slot 7)

The ][ plus and //e have a ProDOS hard disk card in slot 7 (Settings → Hard disk (slot 7), or open an .HDV volume, or a .PO/.2MG bigger than 800K). ProDOS finds it as a block device, reads and writes go back into the file, and a volume with ProDOS on it starts up by itself, unless there's a floppy in the Disk II, which then goes first. New volumes (8, 16 or 32 MB) come empty and ready: start ProDOS from a floppy and they're /HARDDISKn.

### On-screen keyboards

Every keyboard is laid on one grid, so keys line up in columns the way they do on the real machine (rows that are shorter make up the difference in a gap or their widest key, not by stretching every key). Legends are sized to each key: one-character legends big, words in a condensed face at one size across the keyboard (narrowed rather than shrunk on the longest), shifted symbols on their own line above the main legend, or in the corner on the Sinclair machines. Every model has its own badge (Spectrum +2/+2A/+3, Pentagon, BBC Master, Apple ][ and //c, 520 ST/STFM, Macintosh 512Ke, Amiga 500 Plus/1200, MSX2, Lisa). tools/keyboard-preview renders all of them to PNGs on a desktop JVM. The Oric-1, TRS-80 Model I, Plus/4 (and C16), QL, Apple //e and Spectrum +2/+2A/+3 keyboards are laid out from photos of the real machines.

### One app for any screen

The layout follows the device: with two screens the game goes on the bigger one and the keyboard and controls on the other (so on the Duo the game is on the top screen, and a phone plugged into a TV or monitor becomes the keyboard); on one screen in portrait the keys sit under the game; on a foldable half open like a laptop the game is above the fold and the keys below it; in landscape the keys are drawn over the game when wanted. It lays itself out again when you turn the device, fold it or plug a screen in. A real keyboard (USB or Bluetooth) hides the on-screen keys while it's connected; a mouse drives the mouse computers; any game controller works, and says so when it connects.

### Typing and pasting text

**Type or paste text…** in the menu types into the computer, key by key, whatever you give it: it opens with the clipboard's text, so a BASIC listing copied from a web page goes straight in. Which key (and shift) makes each character comes from the machine's own keyboard layout, so it works on every computer; it types at full speed and pauses after each RETURN while BASIC takes the line in. Characters the keyboard hasn't got are left out (and counted). **Stop typing** in the menu cancels it.

### What's on the disk

**Tapes, disks and drives → What's on the disk…** lists the files on the disk in the drive; pick one and the command that loads and runs it is typed for you: LOAD"NAME",8,1 and RUN on the Commodores (DLOAD on a BASIC 4 PET), CHAIN or *RUN on the BBC and Electron (by the file's execution address), LOAD/RUN or *RUN on the Atom, RUN/BRUN/-NAME on the Apple II (DOS 3.3 and ProDOS), RUN" on the CPC and LOAD "NAME" on the +3, RUN" or BLOAD",R on the MSX, RUN" or LOAD"…":EXEC on the Dragon (RUN" or LOADM on the CoCo), OLD DSK1. and RUN on the TI-99, and RUN "D:…" for BASIC files on the Atari.

### PC turbo

**PC settings → Turbo** runs the 8088 at 8 or 10 MHz (the Tandy 1000 SX at its own 7.16 MHz, or 10) while the timer, sound and screen keep their real 4.77 MHz timing, like the turbo button on XT clones: business software, compilers and scrolling go faster without the clock running fast. Each model remembers its own setting. (A BASIC loop that takes 34 timer ticks at 4.77 MHz takes 20 at 8 MHz and 16 at 10.)

### BBC sideways ROMs

**BBC settings → Sideways ROMs** adds 8K or 16K ROM images (VIEW, Wordwise, a Toolkit...) to the free sockets, from 13 downwards on the Model B and 3 downwards on the Master. They stay fitted, and the BBC restarts so the OS finds them.

### BBC Winchester (hard disc)

**BBC settings → Winchester** fits Acorn's Winchester interface on the 1 MHz bus (&FC40) with a SASI hard disc behind it, like the 20 MB Winchester sold for the BBC. **Make a new 20, 40 or 60 MB Winchester** creates an empty, formatted ADFS disc in KilobyteDuo/BBC (or open an existing .DAT image). Type `*ADFS` to use it as drive 0: SAVE, LOAD, `*CDIR`, `*CAT`, `*FREE` and the rest work as normal. The Master uses the ADFS in MOS 3.20; on the Model B, ADFS 1.30 is fitted in socket 13 while a Winchester is attached. Changes are written back into the file as you go. It's the same interface Amcom's WFS file server drives, so a BBC with a Winchester can run WFS 6.34B as a sideways ROM.

### Econet (BBC Micro, Master, Archimedes, Atom)

**Settings → Econet** (BBC Micro, Master, Archimedes and Atom) fits an Econet module: the MC6854 ADLC at &FEA0 with its station number (1 by default), and the network ROM, Acorn's DNFS (NFS 3.60) on the Model B in socket 12 or ANFS 4.25 on the Master in socket 8. The app runs a **built-in file server** as station 254 that serves the folder KilobyteDuo/Econet, so the BBC can use a network straight away: type `*NET`, then `*I AM <any name>`, and `*CAT`, LOAD, SAVE, CHAIN, `*DIR`, `*CDIR`, `*DELETE`, `*RENAME`, `*ACCESS`, `*INFO`, `*EXEC`, OPENIN/OPENOUT with BGET#/BPUT#/PTR#/EXT#/EOF# and `*RUN` from the library all work. Files on the phone keep their load and execution addresses in .inf files beside them (the usual convention), so you can copy Acorn files in and out of the folder. Everyone who logs on shares the folder as `$`, and a `Library` folder in it is the library. Anyone can log on with any name; `*PASS <old> <new>` (`""` for none) sets a password, after which that name needs it (passwords are kept in a hidden .passwords file in the folder).

**SJ Research MDFS users:** if the folder holds an SJ MDFS user file, `$.%PASSWORDS`, the server works like an MDFS: only its users can log on, with their passwords; each logs on to their own directory (the URD in the file, or `$.<name>`), with their library and boot option; ordinary users can only change things inside their own directory, and only System-privileged users can read or change `%PASSWORDS`; `*PASS` changes the password in the file (unless it's locked). SJ's own Password File Editor (`SYSPROGS.editpass` from the MDFS system disc) runs on a BBC against it to add and edit users. **Econet → Copy a ZIP of Acorn files into the file server** unpacks a ZIP (such as the MDFS system disc archive from mdfs.net, or anything zipped on RISC OS) into the folder, keeping each file's load and execution addresses. The network is simulated byte by byte through the ADLC with the real four-way handshake, so programs that use Econet directly see a real network.

The **Archimedes** uses RISC OS 3.11's own Econet and NetFS modules (the ADLC at &33A0000 on FIQ bit 2, the station number in CMOS): type `*Net` and `*I am <name>`, or use the Net icon on the icon bar. The **Atom** has Acorn's Econet card (the ADLC at #B400, the station links at #B404, on IRQ) and takes the Atom/System NFS in its utility socket at #A000; that ROM isn't included, so add it as atom-nfs.rom in Atom settings → ROM files.

**Internet link (AUN):** Acorn Universal Networking carries Econet over UDP (port 32768), as RISC OS, BeebEm, b-em and the Pi Econet Bridge do. Turn it on in the Econet menu and list remote stations as "station host[:port]" lines; stations that send to this one are added automatically (their station number is the last part of their IP address). Frames for a remote station go out as AUN packets; packets that come in are delivered with the four-way handshake to this computer, or to the built-in file server for its port (&99), so other machines can use the phone's file server too.

**Amcom E-Net:** the network ROM can also be Amcom's E-Net client (6.14B for the Model B, 6.23M for the Master), which uses Amcom's own protocol on the Econet cable. Its file server runs too: **E-Net file server** starts a second BBC Micro in the background (station 254) with Amcom's WFS 6.34B and its own Winchester, on the same network. **E-Net server Winchester → Make a new…** lays out a disc as WFS does (the root catalogue, and the user table in a subdisc at sector 8) with user 00 as the manager and the password you choose; on the BBC, type `*NET`, give user number 00 and the password, and `*CAT`, SAVE, LOAD and CHAIN work. **Show the E-Net server's screen and keyboard** swaps to the server's console, which starts in `*REPORT`, the network monitor (each station's Load, Save, Run, Logon...). Users are 2-digit hex numbers with 4-character passwords and priorities 01-FF; a user sees areas whose priority isn't above their own.

### SJ Research MDFS file server

**Econet → SJ Research MDFS file server** runs the real thing: SJ Research's MDFS server box, emulated as hardware (a Z80 with 256K of banked RAM, a Z80 SIO running Econet in SDLC mode, a Z80 CTC, a clock chip, an MB8877A floppy controller and SJ's SCSI port), running SJ's own file server software from its system floppy, on the same Econet as the computer on the screen (BBC Micro, Master, Archimedes or Atom). It needs your copies of the MDFS 1.03 boot ROM (8K, from the MDFS64/MDFS128 archives) and the 800K MDFS system floppy image; the app keeps the ROM, and the floppy is written back as the server changes it. The box powers on with SJ's default settings (station 254), skips the 30-second wait for utility mode, loads the server from the floppy and is online after about 20 seconds; then `*NET` and `*I AM <user> <password>` (the MASTER disc has user SYST, password SYST). `*CAT`, `*EX`, `*INFO`, LOAD, SAVE and CHAIN work through SJ's software, with its own messages ("File Server Offline", "Drive read only"...). Its printer port (the server's system messages, such as "Block 0 corrupt") goes to a text file beside the floppy. **Hard disc:** **Hard disc (SCSI) → Make a new 20, 40 or 60 MB hard disc** puts a blank image next to the floppy, on SCSI ID 0 (drive E), and starts the box in utility mode to format it: F, E, Y, Y (another SCSI disc), interleave 1, space, then a disc name; B then boots the file server, which serves both discs (`*DIR :<name>`). **Utility mode** turns the box's key: SJ's own utility program comes up on its serial port, shown in a terminal (format, initialise, list and verify discs, set the station number, alter the configuration, clear the password file, SJ's monitor...); **Restart it as the file server** turns the key back. The clock chip's memory (SJ's settings, such as the station number) is kept in a file beside the floppy, so changes made in utility mode stay.

### ROM files

Every computer's settings menu has **ROM files**: each ROM it uses, and whether it's your own file, built in, a free replacement, or missing. Pick one to use your own file instead (from a ROM set you own, e.g. C64 Forever / Amiga Forever copied from a PC), or to go back. A computer whose ROMs aren't there still starts, and says which files it needs. This is what lets a public build ship without copyrighted ROMs.

Free replacements so far: the C64's BASIC, KERNAL and character set can be the MEGA65 project's Open ROMs (C64 settings → ROMs → Use the free Open ROMs); they're also used automatically when the Commodore ROMs are missing. They load programs, disks (with the fast virtual drive) and tapes, but software that calls undocumented ROM routines may not work, and the real-1541 drive mode still needs a 1541 ROM.

### Amstrad CPC

| Feature | Status |
|---|---|
| Models | CPC 6128 (default; disk drive, 128K) and CPC 464 (tape), chosen from Menu → Computer |
| Video | Gate array with modes 0/1/2, 27-colour palette, 6845 CRTC emulated per character (split screens, scrolling, overscan) |
| Sound | AY-3-8912 at 1 MHz |
| Files | `.DSK` disks (standard and extended), `.CDT` tapes, `.SNA` snapshots, also inside `.ZIP` |
| Disks | uPD765 controller; inserting a disk finds the program on it and types `RUN"name` (or `|CPM`); games that save to disk keep their changes for "Resume" |
| Tapes | Real-time loading, fast-forwarded automatically; the CPC switches the tape motor itself |
| Joystick | The built-in controls drive the CPC joystick port |

### Commodore 64

| Feature | Status |
|---|---|
| CPU | 6510 with the undocumented opcodes; passes Klaus Dormann's 6502 functional test |
| Video | VIC-II: all text/bitmap modes, ECM, smooth scrolling, 8 sprites (expand, multicolour, priority, collisions), raster interrupts, bad lines, top/bottom border opening |
| Sound | SID: 3 voices (triangle, saw, pulse, noise, ring mod, sync), ADSR envelopes, multimode filter, volume-register samples |
| I/O | Two CIAs (timers, time of day, keyboard, both joystick ports, NMI/RESTORE) |
| Files | `.PRG`, `.T64`, `.D64`, `.NIB` and `.G64` (raw GCR disks decoded to sectors; instant loads through a virtual drive, including `LOAD"$",8`), `.TAP` (real tape loading, fast-forwarded) |
| Autostart | PRG/T64 are injected and RUN; D64 types `LOAD"*",8,1` then `RUN`; TAP types `LOAD"",1`, stops the deck when loaded and RUNs, re-pressing PLAY for turbo loaders |
| 1541 drive | Full emulation of the real drive (default; Menu → Disk drive switches to the fast virtual drive): its own 6502, two VIA 6522s, stepper-motor head with half tracks, raw GCR read/write with sync detection and byte-ready on the CPU's SO pin, IEC serial bus with ATN auto-acknowledge, clocked at 1 MHz beside the C64. Loads copy-protected `.NIB`/`.G64` disks and fast loaders. The fast virtual drive loads ordinary disks instantly |
| ROMs | Original Commodore BASIC, KERNAL, character and 1541 DOS ROMs are built in; other ROMs (e.g. JiffyDOS) can be installed from the menu |

Not yet: cartridges; NTSC; writing changed disks back to files.

### Atari ST

| Feature | Status |
|---|---|
| Models | 1040 STF with TOS 1.04 (default), 520 STFM with TOS 1.02, 520 ST with TOS 1.00 (UK ROMs), 1 MB |
| CPU | 68000 at 8 MHz, with address and bus errors; passes the SingleStepTests 68000 suite (tests/sst68000.cpp) |
| Video | Shifter low and medium resolution, palette changes per line, 50 Hz PAL timing, HBL and VBL interrupts |
| I/O | MFP 68901 (all timers and interrupts), IKBD (mouse, joystick, clock), YM2149 sound |
| Disks | WD1772 floppy controller through DMA, `.ST` and `.MSA` images (`.ST` changes are written back) |
| Mouse | Touch the space above the keyboard like a trackpad, or **🖱 Pad** for a full-size trackpad with buttons; **🕹** (or L2) lets the d-pad and left stick drive the mouse, A and B as the buttons; the right stick always moves it; a Bluetooth/USB mouse works too |

Not yet: the mono monitor (high resolution), STE features, hard disks.

### Macintosh

| Feature | Status |
|---|---|
| Models | Macintosh Plus with 4 MB (default, System 6.0.8) and Macintosh 512Ke (System 3.0); both use the Plus ROM |
| Video and sound | 512x342 black and white, both screen buffers; the 22 kHz PWM sound buffer with volume |
| Disks | IWM with two 800K Sony drives. Disks are rebuilt as real GCR tracks, so the Mac's own driver reads and writes them; the bundled System disk goes in the internal drive and the game in the external one. `.DSK`/`.IMG` (400K, 800K) and DiskCopy 4.2 (`.IMAGE`, `.DC42`); changes are written back |
| Input | M0110A keyboard (with keypad and arrows), mouse through the SCC quadrature interrupts, clock and parameter RAM |
| Speed | Runs flat out through the memory test and while a drive is spinning |

Not yet: SCSI hard disks, the Mac 128K/512K with their 64K ROM, serial ports.

### Amiga

| Feature | Status |
|---|---|
| Models | Amiga 500 (default: Kickstart 1.3, 512K chip + 512K slow RAM), Amiga 500+ (Kickstart 2.04, 1 MB chip RAM, ECS Agnus) and Amiga 1200 (68EC020, AGA, 2 MB chip RAM, Kickstart 3.1) |
| 68020 (A1200) | The shared 68000 core in 68020 mode: full extension words (scaled indexes, memory indirection), Bcc.L, MULx.L/DIVx.L (64-bit), bit fields, CAS/CAS2, CHK2/CMP2, PACK/UNPK, TRAPcc, EXTB, LINK.L, MOVEC with CACR, format 2/A frames, data at any alignment; checked with a boot-block test (tests/mk020.py) |
| AGA (A1200) | Up to 8 planes, 256 colours from a 24-bit palette (bank select and LOCT), FMODE 1x/2x/4x bitplane fetches, HAM8, BPLCON4 colour XOR and sprite banks, playfield 2 colour offset, 32/64-pixel wide sprites, super hires, border blank, DIWHIGH; Lisa and Alice ids for Kickstart (tests/mkaga.py draws a 256-colour screen) |
| Gayle IDE (A1200) | One IDE hard disk for scsi.device: `.HDF` images, with a Rigid Disk Block or as a bare partition (a WinUAE hardfile gets a made-up RDB with one bootable DH0); kept in KilobyteDuo/Amiga and written back in place; the menu makes empty FFS hard files of 50/100/250 MB |
| Agnus | Beam counter, copper (WAIT, SKIP, MOVE with DMA slot sharing), blitter (area with shifts, masks and fill; line mode), bitplane and sprite DMA |
| Denise | Lores and hires, 1-6 planes, EHB, HAM, dual playfield, smooth scrolling, interlace, 8 sprites with attach mode, priorities and collisions |
| Paula | Interrupts, 4-channel DMA audio with the A500 filter, disk DMA with word sync reading real MFM tracks built from the ADF (writes are decoded back) |
| CIAs | Timers, TOD, keyboard serial with handshake, disk control, joystick fire buttons |
| Input | Joystick in port 2, mouse in port 1 (trackpad, stick or real mouse), the A500 keyboard |
| Files | `.ADF`, `.ADZ` and `.DMS` (all DiskMasher packing modes, via xDMS); "Swap disk" changes disks for multi-disk games. Changes to DMS disks last for the session (and in saved states) |

Checked against Dirk Hoffmann's vAmigaTS hardware tests (blitter fill and line modes, copper, sprites, CIA).
Not yet: password-protected DMS, extended/copy-protected ADFs, a second drive, accurate CPU/DMA bus contention, fast RAM and the PCMCIA slot on the A1200, an FPU.

### MSX

| Feature | Status |
|---|---|
| Models | MSX1 (international BIOS and MSX BASIC 1.0, 50 Hz), 64K RAM in slot 3; MSX2 (BASIC 2.1, 50 Hz), slot 3 expanded with 128K memory-mapped RAM and the sub-ROM, RP5C01 clock |
| Video | MSX1: TMS9918A: text, Graphics I and II, multicolour; 32 sprites (4 per line, 5th-sprite and collision flags, magnified, 16x16). MSX2: V9938 with 128K VRAM: SCREEN 0-8 (80-column text, 256/512-pixel bitmaps up to 256 colours), 512-colour palette, sprite mode 2 (8 per line, per-line colours), vertical scroll, line interrupts, the command engine (instant) |
| Sound | AY-3-8910 and key click; the Konami SCC wavetable chip in SCC cartridges |
| Cartridges | `.ROM`/`.MX1`/`.MX2` in slot 1: plain 16K/32K/48K and MegaROMs (Konami, Konami SCC, ASCII 8K, ASCII 16K), mapper guessed from the code |
| Disks | Disk BASIC in slot 2 with a WD2793 (Philips interface); `.DSK` 360K/720K, read and write, AUTOEXEC.BAS/MSX-DOS boot |
| Tapes | `.CAS` through the BIOS tape routines (instant); `CLOAD`, `BLOAD"CAS:",R` or `RUN"CAS:"` typed automatically |

Not yet: MSX2+/turboR, V9938 interlace and page blinking, horizontal adjust, mappers needing a database (e.g. some ASCII/Konami variants), writing tapes.

### Acorn Atom

| Feature | Status |
|---|---|
| Model | Fully expanded Atom (RAM #0000-#9FFF) with the floating-point ROM and the disc pack |
| Video | MC6847: 32 x 16 text, semigraphics, all eight graphics modes (CLEAR 0-4 and colour modes) |
| Sound | The speaker on the 8255; a 6522 VIA at #B800 |
| Tapes | `.UEF`, `.ATM` and `.TAP` (ATM archives) load instantly through the kernel's tape routines; LOAD/RUN or *RUN typed automatically |
| Disks | Atom DOS with the 8271 controller (interrupt on NMI); `.DSK`/`.40T` 100K images, read and write; *DOS and the first file run automatically |

Not yet: the utility ROM socket at #A000, real-time tape signals (custom loaders), a second drive.

### Victor 9000 / ACT Sirius 1

| Feature | Status |
|---|---|
| Model | 8088 at 5 MHz, 512K, the "Universal" BIOS |
| Video | HD6845 with character cells drawn from RAM: 80 x 25 in 10 x 16 cells (and 16-dot hi-res cells), reverse, underline, low intensity, secret; brightness and contrast follow the VIA |
| Keyboard | The keyboard's own 8021 microcontroller runs its ROM (new MCS-48 core), sending serially into VIA 2's shift register |
| Floppy | The real controller: three 6522s, the 8048 speed control processor running its ROM (spindle speed from its DAC, tach feedback), the GCR read/write logic with its decode ROM, byte-ready on the 8088's TEST pin; `.IMG` 1.2 MB double-sided images built into variable-speed zoned GCR tracks; writes are decoded back |
| Hard disk | The DMA interface board and a Xebec S1410 SASI controller; boots MS-DOS from hard disk images (e.g. Talking Star Trek) |

Not yet: sound (the CVSD speech codec), the serial ports, IEEE-488 and the printer.

### ACT Apricot PC / Xi

| Feature | Status |
|---|---|
| Model | 8086 at 5 MHz, 768K (the board's 256K and a 512K expansion card), the boot ROM (BIOS Ve009) with its self tests |
| I/O processor | The Intel 8089 (new core): both channels, task programs in memory or I/O space, DMA synchronised on the floppy's DRQ and ended by byte count or the controller's interrupt; the BIOS and MS-DOS drive the floppy through it |
| Video | HD6845 with characters drawn from 10 x 16 bitmaps in RAM: 80 x 25 on an 800 x 400 green screen, highlight, reverse, underline and strike-through; 16-pixel graphics cells (GW-BASIC graphics) |
| Keyboard | The keyboard's serial protocol on the Z80 SIO (make and break codes, reset, time and date from the host clock), and its MicroScreen: a 40 x 2 LCD on the on-screen keyboard, over the six function keys, showing what programs say they do (and the clock, boot messages) |
| Mouse | Through the keyboard, as the Apricot mouse (enabled by the mouse driver) |
| Winchester (Xi) | The ACT controller board: WD1010, 8K buffer, latch; 10 and 20 MB disks (raw `.HDD`, 4 heads, 16 x 512-byte sectors a track). The Computer menu makes one ready formatted (FORMAT A:/S puts MS-DOS on it); ACT's factory formatter (TES 004) runs on it too; the Xi boots from it |
| Floppy | WD2797 with two 3.5-inch drives: APRIDISK `.DSK` images (single- and double-sided, saved back as APRIDISK) and raw 315K/720K images; read, write and format |
| Sound | SN76489 |
| Software | MS-DOS 2.11 with the ACT RAM BIOS 3.1, GW-BASIC 3.10 with graphics |

Not yet: the serial and printer ports, the keyboard's calculator, expansion cards.

### Apple IIGS

| Feature | Status |
|---|---|
| Model | Apple IIGS ROM 3: 65C816 at 2.8 MHz (1 MHz for the Mega II, slow RAM and I/O, and while the 5.25-inch drive runs), 4 MB of fast RAM plus the 128K in banks $E0/$E1; boots GS/OS 6 to the Finder |
| CPU | WDC 65C816 (`core/w65c816`): passes all 512 files of the SingleStepTests 65816 suite (tests/sst816.cpp), emulation and native modes, BCD, block moves |
| Memory | The FPI and Mega II: the IIe's auxiliary memory and language card switches ($C068 state register), shadowing of text, hi-res and super hi-res pages into $E0/$E1 (and in all banks), the I/O and language card inhibit, slot ROM selection, vector pulls from ROM |
| Video | Text (40/80 columns, MouseText, the $C022 colours), lo-res, hi-res and double hi-res with NTSC colour; super hi-res 320 and 640 modes with the 16 palettes, fill mode and scan-line interrupts; the border colour |
| Sound | The Ensoniq DOC 5503 (32 oscillators, free-run, one-shot, sync/AM and swap modes, interrupts) through the Sound GLU with its 64K of sound RAM; the speaker |
| Keyboard and mouse | The ADB microcontroller at the command level: autopoll and SRQ keyboards, the $C024 mouse, modifiers, auto-repeat, Control-Command-Escape for the Desk Manager; Control-Reset and Control-Command-Reset |
| Clock | The clock chip with the 256 bytes of battery RAM (the Control Panel's settings); the time follows the host's |
| Disks | An emulator SmartPort card in slot 7 (trapped with WDM) serves ProDOS-order volumes of any size: `.2MG`, `.PO`, `.HDV`; the disk is unit 1, the hard disk unit 2 (kept in KilobyteDuo/AppleIIGS, written back in place; the menu makes new 8/16/32 MB volumes). 5.25-inch `.DSK`/`.DO`/`.NIB`/`.WOZ` disks go in a Disk II on the IWM in slot 6, so DOS 3.3 and copy-protected disks load |

The hardware model follows the behaviour documented by KEGS/GSplus and MAME (the DOC). Not yet: 3.5-inch drives on the IWM (800K disks use the SmartPort card instead), the serial ports, the battery RAM kept between launches (it's in save states), ROM 01.

### Apple Lisa

| Feature | Status |
|---|---|
| Model | Lisa 2/5: 68000 at 5.09 MHz, 2 MB, boot ROM Rev H; boots the Lisa Office System 3.1 from its ProFile to the desktop, with the tools (LisaWrite, LisaCalc, LisaDraw...) |
| MMU | Four contexts of 128 segments (base, limit, read-only/stack/I-O/special types) with setup mode, physical addresses wrapping round the 2 MB as the loaders expect; bus errors for the Office System's code swapping (a fault at a jump's target is reported as the real 68000 does) |
| Video | 720 x 364 from RAM, timed by the video state PROM (vertical interrupt, status bits); the serial number in the PROM reads back for the boot ROM and the Office System |
| Keyboard, mouse, clock | The COPS at the protocol level: key codes, mouse movement and button, the clock (today's date and time, in a 1987-1995 year with the same calendar; the Clock can set it), keyboard reset, Turn Off (any key powers on again) |
| ProFile | The parallel-port handshake and its block protocol (read, write, the spare table) on DiskCopy 4.2 images with 20-byte tags in LisaEm's interleaved order; kept in KilobyteDuo/Lisa and written back in place. The bundled ProFile has the Office System; the menu makes a fresh copy or a blank 10 MB drive |
| Floppy | The I/O board's 6504 controller at the level of its shared RAM (commands, interrupts, read/write of 400K/800K Lisa disks with tags) |
| Other | The SCC (for the self test), forced parity errors (for the self test), the speaker (VIA shift register with the volume bits) |

The boot ROM runs its whole self test (CPU, MMU, memory, video, parity, I/O board, SCC). It and the Office System start several times faster than a real Lisa: the emulator runs ahead while the ROM tests and while the ProFile is busy. Hardware behaviour follows MAME's Lisa (MMU, video) and LisaEm (COPS, ProFile and floppy protocols); the code is new, except the video PROM walk, which is based on MAME's BSD-licensed lisavideo (see the licences screen). Not yet: floppy-disk booting checked against real disks, the serial ports, MacWorks.

### DEC Rainbow 100

| Feature | Status |
|---|---|
| Model | Rainbow 100-B with 256K or 896K: boot ROM V5.03, boots MS-DOS (3.10b tested) and CP/M-86/80 2.1 from drive A, and the RX50 diagnostics disk |
| CPUs | The 8088 at 4.8 MHz and the Z80 at 4 MHz side by side: the Z80's private 2K and the shared 64K (with the ZFLIP address swap), the mailbox ports and interrupts in both directions, the 8088's prioritised interrupt vectors (with the 8251's DTR bit) |
| Video | DC011/DC012 from the screen RAM's linked lines: 80 and 132 columns, 24 and 48 lines, double-width and double-height lines, reverse, bold, blink, underline, reverse screen, smooth scrolling, DEC's dot stretching, the frame interrupt and its watchdog |
| Keyboard | LK201 at the protocol level on the 8251: key codes, the divisions' down-only, autorepeat and down/up modes, ALL UPS, metronome repeats, LEDs, bell and keyclick (sound), the power-up and ID replies |
| Disks | FD1793 (high level) on the RX50 controller: restore/seek/step, read and write sectors, read address, write track (so FORMAT works), index pulses; `.IMG` (400K RX50, written back), TeleDisk `.TD0` (both compressions) and ImageDisk `.IMD`; the menu makes a blank disk |
| Other | The 7201 serial chip with the power-up test's loopbacks, the NVRAM (Set-Up settings stored for United States), the system parameters |

Loading a disk restarts the computer and picks A at its boot menu. Hardware behaviour follows MAME's Rainbow driver and DEC's technical manual; the code is new, except the DC012 video commands and character drawing, which are based on MAME's BSD-licensed vtvideo (see the licences screen). The power-up test that reads the video signal back through the printer port, and the long timing tests run after power-on, are skipped (as a warm start does). Not yet: drives B to D, the hard disk, the colour graphics option, the serial ports to the outside, the ClikClok.

### Sinclair QL

| Feature | Status |
|---|---|
| Models | QL with 128K and QDOS (JS ROM); QL with 512K more and Toolkit II (for Pointer Environment software); QL with Minerva 1.98, 640K and Toolkit II |
| CPU | 68008 at 7.5 MHz (two bus cycles a word), held off the low 128K while the ZX8301 reads the screen |
| Video | ZX8301: 512x256 in four colours and 256x256 in eight with flashing, either screen |
| IPC | The 8049 runs its own firmware: keyboard scanning and repeat, BEEP (with its pitch sweeps), the link to the ZX8302 bit by bit |
| ZX8302 | Real-time clock (set from the host), frame, gap and transmit interrupts, the serial ports' transmit side |
| Microdrives | Two drives on the tape level: the ROM reads, writes and FORMATs QLAY `.MDV` cartridges itself; changes are written back to the file; the menu makes a blank cartridge |
| Joysticks | CTL2 (cursor keys + SPACE, the usual one) or CTL1 (F1-F5) |

Loading a cartridge restarts the QL, answers the start-up screen's F1 (monitor) and the cartridge's BOOT runs. The tape model follows MAME's Microdrive and ZX8302; the IPC firmware is rebuilt from the annotated listing of version 1.2 (sinclairql.net, via the jscrane/QL project). Not yet: the network, serial input, floppy disk interfaces.

### Commodore PET / CBM

| Feature | Status |
|---|---|
| Models | PET 2001 (BASIC 1, 8K), PET 3032 (BASIC 2), PET 4032 (BASIC 4, 40 columns on the CRTC board), CBM 8032 (80 columns), CBM 8096 and 8296 (the 8096's 64K of banked RAM, with its $FFF0 control register), SuperPET SP9000 (the 6809, the Waterloo ROMs and menu, the bank RAM, the 6702 dongle) |
| CPU, I/O | 6502 at 1 MHz; two 6520 PIAs and the 6522 VIA as wired in the PET (keyboard, IEEE-488, datasette, character set, retrace interrupt) |
| Video | The old boards' fixed 40 x 25 (60 Hz, blanking while PIA 1 CA2 is low); the 6545 CRTC from its registers: 40 or 80 columns, rows, character height, start address, frame timing, the MA12 inverse and MA13 character set |
| Keyboards | Graphics keyboard (digits on the keypad) and business keyboard, SHIFT LOCK; the controls can drive the keypad (8 4 6 2) or a user port joystick |
| Sound | The VIA's CB2: free-running shift register tones and the bell |
| Disks | A disk drive on device 8 at the level of CBM DOS over the IEEE-488 handshake: `.D64` (2040/4040), `.D80` (8050) and `.D82` (8250) images, read and written back (LOAD, SAVE, `$`, DIRECTORY, DLOAD/DSAVE, SEQ files with OPEN/PRINT#/INPUT#, the error channel and DS$, scratch, rename, copy, NEW/HEADER); the menu makes a blank disk |
| Tapes, programs | `.TAP` on datasette #1 (the KERNAL's own loader); `.PRG`, `.P00` and `.T64` go straight into memory and RUN |

Hardware behaviour follows MAME's PET drivers (memory map, PIA/VIA wiring, CRTC rendering, the 8096 expansion, the SuperPET and its dongle); the code is new, except the 6702 dongle, which is based on MAME's BSD-licensed mos6702 (see the licences screen). Not yet: the 8296's own memory control (it works like the 8096 here), a second drive, relative files, the SuperPET's serial port and its disk-loaded languages (the menu runs; the languages need their disks), the 2001's screen snow.

### Texas Instruments TI-99/4A and TI-99/4

| Feature | Status |
|---|---|
| Models | TI-99/4A (1981) and the original TI-99/4 (1979, calculator-style keyboard, no bitmap mode), each with the 32K memory expansion and a disk controller |
| CPU | TMS9900 at 3 MHz: the whole instruction set, workspace registers in memory, 16-bit bus with read-before-write for byte operations, wait states for the 8-bit console bus and the GROMs, interrupts and the CRU |
| Video | TMS9918A (the V9938 core in TMS mode): Graphics I and II, Text, Multicolour, sprites with collisions and the fifth-sprite flag |
| Sound | SN76489: three tones and noise |
| Keyboard, joysticks | The TMS9901's matrix scan, Alpha Lock (on at start), both joysticks; FCTN and SHIFT arrow combinations from the cursor keys |
| Cartridges | `.RPK` (MAME/MESS layout, including paged 378/377/379i and MiniMemory), ZIPs of cartridge files, and loose `.BIN` files named in the usual C/D/G/8/3/9 way (opening one part of a C/D/G set loads the others beside it) |
| Disks | The TI disk controller (FD1771, high level) with its DSR ROM: V9T9 sector-dump `.DSK` images, single or double sided, read and written back |

Hardware behaviour follows MAME's ti99 drivers and the TMS9900 data manual; the code is new. Not yet: the speech synthesiser, cassette, the TI-99/4's handling of the 32K card on real hardware (it's always present here), formatting checked with Disk Manager.

### Acorn Archimedes A3000

| Feature | Status |
|---|---|
| Model | A3000: ARM2 at 8 MHz, 4 MB, RISC OS 3.11 in ROM; boots to the desktop with the mouse, Apps, !Draw, !Paint, BASIC V |
| CPU | ARM2 (26-bit, ARMv2): banked FIQ/IRQ/SVC registers, multiply, data and prefetch aborts; coprocessor instructions trap to the FP emulator |
| MEMC | Logical-to-physical page table (4K-32K pages) with protection levels, the boot ROM overlay, video, cursor and sound DMA |
| IOC | IRQ/FIQ status and masks, four timers, the keyboard link; the PCF8583 clock and CMOS RAM on I2C (the clock follows the host's) |
| VIDC | All 1/2/4/8 bpp modes drawn a line at a time (palette changes mid-frame show), border, the hardware pointer; 8-channel logarithmic sound |
| Keyboard and mouse | The A3000 keyboard protocol in high level (key up/down, mouse, reset handshake); Select / Menu / Adjust on the left, right and middle buttons |
| Disks | WD1772 on FIQ with a realistic turn for read-address (ADFS formats and verifies); ADFS D/E/F/L/M/S and DOS images (`.ADF`, `.ADL`), written back |
| Hard disc | The A310/A440's HD63463 ST506 controller as ADFS :4 (IL3, 256-byte sectors, geometry from ADFS's Specify): `.HDF` images in Arculator's layout, kept in KilobyteDuo/Archimedes and written back in place; the menu makes new 20/40/64 MB discs already laid out (E format, empty root) since !HForm isn't in ROM |

The emulation follows the MAME documentation of the chips (MEMC, IOC, VIDC, the keyboard) and Arculator's behaviour of the ST506 controller. Not yet: the CMOS settings kept between launches (they're in save states), IDE discs (512-byte sectors) and podules, ARM3 / later machines, exact memory timing.

### Plexus P/20

| Feature | Status |
|---|---|
| Model | Plexus P/20: two 68010s at 10 MHz (the DMA processor boots and runs the I/O, the JOB processor runs UNIX), 2 MB |
| CPU | The shared 68000 core in 68010 mode: VBR, MOVEC, MOVES, RTD, format words, restartable bus errors with the 29-word frame, function codes on the bus |
| MMU | 4K pages, 2048 user and 2048 system entries, per-page R/W/X protection, user ids, referenced/altered bits |
| I/O | The CSR block (kills, boot A23, software interrupts, error latches), four MK68564 dual UARTs, the MC146818 clock and its RAM, the Multibus diagnostic loopback, parity-error diagnostics |
| Disk | SCSI port with an OMTI 5200 bridge to the hard disk (`.IMG`, or `.IMG.GZ` straight from the plexus-p20 project); UNIX's writes go back into the file, only the parts that changed |
| Console | UART A channel B drawn as an 80 x 24 VT100-style terminal (cursor addressing, scroll regions, insert/delete, reverse/bold/underline) with a terminal keyboard: SHIFT, CTRL, CAPS LOCK, arrows, PF1-PF4, ^C and ^D keys |

The ROM self-test passes and UNIX System V (Sys5.2r8) boots to single-user mode; `init 2` brings up multi-user with cron and the console login (root, no password). The hardware model follows Sprite_tm's MIT-licensed plexus-p20 emulator (github.com/Spritetm/plexus_20_emu). Not yet: the other serial ports as terminals, Multibus cards, the tape drive.

### LOBO MAX-80

| Feature | Status |
|---|---|
| Model | Z80 at 5.07 MHz, 128K banked in 32K chunks by the PIO, the 4K I/O block movable to any 4K boundary, the 512-byte boot ROM |
| Video | HD46505 CRTC with 2K of video RAM and two programmable 1K font RAMs (loaded by each OS): 80 x 24 in 8 x 9 cells, 40-column double width |
| Keyboard | The TRS-80 style matrix with F1-F4, ESC and CTRL |
| Floppy | MB8876 (WD1791 commands) on both the 5.25-inch and 8-inch connectors, Lost Data timing, read/write/format; `.IMD` images (saved back as IMD) and `.DMK` images; the boot device is picked from the disk |
| Other | 61 Hz tick interrupt, MSM5832 clock chip set from the host clock, the beeper |
| Software | CP/M 2.2, CP/M 3, LDOS 5.3, MAXDOS 6, DOSPLUS IV, MultiDOS all boot |

The device logic follows Fletto's MIT-licensed lobo_max80 emulator (github.com/fletto2/lobo_max80). Not yet: the SASI hard disk, the serial ports and printer, `.HFE` images.

### Commodore 128

| Feature | Status |
|---|---|
| Model | C128 (PAL): 128K in two banks, BASIC 7.0, the C128 KERNAL; C64 mode with GO64 |
| MMU | Configuration and preset registers ($FF00-$FF04), banks, common RAM, VIC RAM bank, mode register |
| Video | VIC-IIe for 40 columns (with the extra keyboard lines and the CHAREN bit for bitmap screens), 8563 VDC for 80 columns: text with attributes, cursor, block fill/copy, bitmap. The 40/80 key picks which screen is shown (and which the C128 starts on) |
| Keyboard | The full C128 keyboard: ESC, TAB, ALT, CAPS LOCK, HELP, LINE FEED, 40/80, NO SCROLL, the top-row cursor keys and the keypad |
| Programs | `.PRG` at $1C01 and `.D64` through the virtual drive 8 (LOAD + RUN typed for you); C64 programs ($0801) switch to C64 mode first |

Not yet: the Z80 and CP/M, 2 MHz timing, a real 1571, the VDC's 64K mode and interlace.

### Commodore 16 / Plus/4

| Feature | Status |
|---|---|
| Models | Plus/4 (64K, 3-plus-1 in ROM bank 1) and C16 (16K), PAL |
| TED | Text, multicolour, extended colour and bitmap modes, 121 colours, hardware cursor and flashing, smooth scrolling, raster interrupts, three timers, single/double clock |
| Sound | The TED's two square-wave voices, noise on voice 2, volume, DA mode |
| Programs | `.PRG`, `.P00`, `.T64` go straight into memory and RUN (or SYS) |
| Disks | `.D64` through a virtual drive 8 (KERNAL LOAD trap): `LOAD"*",8` and RUN typed automatically, `LOAD"$",8` lists the disk |

Not yet: tapes (`.TAP`), a real 1541/1551, cartridges, DIRECTORY and other disk commands, exact TED cycle timing.

### 486 PC

A mid-1990s PC compatible: a 486DX2-66 (or DX4-100, or DX-33 for games that run too fast) with its built-in FPU and 32 MB of RAM, on a PCI board with SeaBIOS as its BIOS. It has SVGA graphics (all the VGA modes plus VESA modes up to 1280x1024 in up to 32-bit colour), a Sound Blaster 16 with OPL3 FM music (BLASTER=A220 I5 D1 H5 T6), an IDE hard disk, an ATAPI CD-ROM drive, a 1.44 MB floppy drive, a PS/2 mouse and a 101-key keyboard. It's a separate computer from the IBM PC/XT (Computer → PC compatible).

- **Tapes, disks and drives → Hard disk (IDE)** makes a new hard disk with FreeDOS on it (64 MB to 500 MB, with CuteMouse, idle power saving and BLASTER set), or a blank one (up to 2 GB) to install an operating system on from a CD. Hard disk images (.IMG, .HDD, .VHD) can also be opened from the browser; the 486 uses the file in place, so big disks cost no memory and every change is saved straight away.
- **CD-ROM drive** takes ISO images and BIN/CUE sets (data and audio tracks; CD audio plays through the Sound Blaster's mixer). With no hard disk the PC starts from the CD; **Start from the CD** chooses it when there is one (handy for installers and boot CDs). From DOS, CDs need a CD-ROM driver and MSCDEX/SHSUCDX on the hard disk (FreeDOS's own LiveCD has them, and Windows 95/98 has its own drivers).
- The processor runs the full 386/486 instruction set in real, protected and virtual-8086 modes, with paging, task switching and the FPU: what DOS extenders, EMM386-style memory managers and protected-mode systems use. It is checked against hardware-recorded 386 test suites (see Desktop tests).
- Save states (quick save and resume) include the whole machine; the hard disk itself lives in its file.
- **Network:** an NE2000 Ethernet card at 300h, IRQ 10, on a private network with a router to the internet (like QEMU's user-mode networking): the PC gets 10.0.2.15 by DHCP, the gateway 10.0.2.2 is also the phone itself, and 10.0.2.3 answers DNS with the phone's resolver. TCP and UDP go out through ordinary sockets, so FTP, telnet, IRC, web browsers and mail work; ping works where Android allows it. Load a packet driver (NE2000.COM 0x60 10 0x300) for DOS programs such as mTCP; Windows 95/98 has its own NE2000 driver (I/O 300, IRQ 10).

### Default controls

| Button | Action |
|---|---|
| D-pad / left stick | Joystick directions |
| A | Fire |
| B | Space |
| X | Enter |
| Y | 1 |
| L1 / R1 | Quick save / quick load |
| R2 (hold) | Fast forward |
| Start | Menu |
| Select | Swap screens (dual) / show keyboard (single screen) |

On the 128K's own menu and BASIC editor, the D-pad and stick work as the cursor
keys and A is ENTER, so you can pick menu options with the controls. As soon as
a game is running they go back to being the joystick.

Every button can be remapped to any action or Spectrum key from **Menu → Button mapping**.

On the touch keyboard, CAPS SHIFT and SYMBOL SHIFT **latch** when tapped (they apply
to the next key), **lock** on a second tap and unlock on a third. Tapping both
gives Extended mode.

## Building

You don't need a PC. The repository builds itself on GitHub:

1. Push this project to a GitHub repository (private is fine).
2. **Actions** runs `Build APK` on every push to `main` (about 5 minutes).
3. On the handheld, open the repo's **Releases** page, download `Kilobyte.apk` from the
   **latest** release, and install it (allow installs from your browser or file manager when asked).

Each build is signed with the same key (`keystore/kilobyteduo.jks`, a throwaway
personal key), so new versions install over old ones and keep your saves.

With Android Studio, open the folder and press Run.

## Project layout

```
app/src/main/cpp/
  core/z80.*            Z80 CPU (shared with future CPC and MSX machines)
  core/tape.*           TAP/TZX pulse player (CPC .CDT files use the same format)
  core/ay8912.*         AY-3-8912 sound chip (shared with future CPC, MSX, Atari ST)
  core/machine.h        Interface every emulated computer implements
  core/fdc765.*         uPD765 disk controller and .DSK images (shared with the Spectrum +3)
  core/m6502.*          6502/6510 CPU (shared with future VIC-20, Atari 800, BBC Micro)
  core/cia6526.*        6526 CIA
  core/sid6581.*        6581 SID
  core/via6522.*        6522 VIA (1541; later VIC-20 / BBC Micro)
  core/gcr.*            1541 GCR: NIB/G64 tracks, D64 <-> GCR
  machines/spectrum/    ZX Spectrum 16K, 48K, 128K, +2, +2A, +3, Pentagon 128 (Beta disk)
  machines/cpc/         Amstrad CPC 464 and 6128
  machines/c64/         Commodore 64 (VIC-II, PLA, virtual disk drive, tape) and the 1541 drive
  machines/vic20/       Commodore VIC-20
  machines/bbc/         BBC Micro Model B (CRTC + video ULA, teletext, SN76489, 1770 DFS, UEF tapes)
  machines/mdfs/        SJ Research MDFS file server box (Z80, SIO in SDLC mode on the Econet, CTC, HD146818, MB8877A, banked RAM)
  machines/apple2/      Apple ][, ][+, //e, enhanced //e, //c (Disk II with DSK/DO/PO/NIB/WOZ)
  machines/zx81/        ZX81, 1K or 16K RAM pack (P/81/P81 programs, loaded via a LOAD trap)
  machines/atari/       Atari 800XL: ANTIC, GTIA, POKEY, PIA; ATR/XEX/CAS/cartridges via an SIO trap
  machines/electron/    Acorn Electron: ULA (modes 0-6, RAM contention, sound, cassette), UEF tapes
  core/uef.*            UEF tape parsing, shared by the BBC Micro and the Electron
  machines/oric/        Oric Atmos / Oric-1: ULA text and HIRES with serial attributes, VIA, AY; TAP via ROM traps
  core/m6809.*          Motorola 6809 CPU (Dragon, Tandy CoCo)
  machines/dragon/      Dragon 32 / 64: SAM, VDG 6847, two PIAs, DAC sound; CAS via ROM traps, cartridges;
                        also the Tandy Color Computer 2 (NTSC timing, CoCo keyboard matrix, PMODE 4 artifact colours)
  machines/trs80/       TRS-80 Model I / III: 64x16 text + block graphics; CAS via ROM traps, CMD programs
  core/i8088.*          Intel 8088 CPU (passes the SingleStepTests 8088 suite: tests/sst8088.cpp)
  machines/pc/          IBM PC/XT and Tandy 1000 SX: PIC, PIT, PPI, DMA, 765 floppy controller, CGA and the
                        Tandy video array, PC speaker and SN76496; hard disks through an option ROM (tools/pchd.asm);
                        pcdisk.* makes FreeDOS hard disks and floppies (FAT12/16); a Microsoft serial mouse
                        on COM1 (8250 UART), with the CuteMouse driver loaded by FreeDOS
  core/m68000.*         Motorola 68000 CPU (passes the SingleStepTests 68000 suite: tests/sst68000.cpp)
  machines/atarist/     Atari ST: Shifter, MFP 68901, IKBD, WD1772 + DMA, YM2149; TOS 1.00/1.02/1.04
  machines/mac/         Macintosh Plus / 512Ke: VIA, SCC mouse, IWM + Sony drives (GCR), RTC/PRAM, M0110A keyboard
  machines/amiga/       Amiga 500 / 500+ / 1200: Agnus/Alice (copper, blitter, DMA), Denise/Lisa (AGA), Paula, two CIAs, Gayle IDE
  core/v9938.*          V9938 video (MSX2; also the TMS9918A of the MSX1)
  machines/victor9k/    Victor 9000: 6845 RAM-character video, six 6522s, GCR floppy with its 8048, SASI hard disk
  machines/apricot/     Apricot PC / Xi: 8089-driven WD2797, RAM-font 6845 video, SIO keyboard, SN76489
  core/i8089.*          Intel 8089 I/O processor
  machines/ql/          Sinclair QL: 68008, ZX8301/ZX8302, 8049 IPC (its firmware), Microdrives at the tape level
  machines/rainbow/     DEC Rainbow 100-B: 8088 + Z80, DC011/DC012 video, LK201, FD1793 (high level), TD0/IMD disk images
  machines/pet/         PET 2001 to 8296 and SuperPET: PIAs, VIA, CRTC, IEEE-488 with a CBM DOS drive (D64/D80/D82)
  machines/ti99/        TI-99/4A and TI-99/4: GROMs, TMS9901, cartridges (RPK), FD1771 disk controller (high level)
  machines/lisa/        Apple Lisa 2: MMU, video state PROM, COPS (keyboard/mouse/clock), ProFile, 6504 floppy (high level), SCC
  machines/apple2gs/    Apple IIGS: FPI/Mega II memory and shadowing, VGC super hi-res, DOC 5503, ADB, clock/BRAM,
                        SmartPort card (WDM traps) and Disk II (core/w65c816: the 65C816)
  machines/archimedes/  Acorn A3000: MEMC, IOC, VIDC, keyboard protocol, PCF8583, WD1772 (core/arm2: the ARM2)
  machines/plexus/      Plexus P/20: two 68010s, paging MMU, CSR, MK68564 UARTs, MC146818, SCSI/OMTI disk, VT100 console
  machines/max80/       LOBO MAX-80: banked RAM, movable I/O block, 6845 text with font RAM, MB8876 with IMD/DMK disks
  core/mcs48.*          Intel MCS-48 (8048/8021) microcontroller core
  machines/c128/        Commodore 128: MMU (inside the C64 core), 8563 VDC, 40/80 switching
  machines/plus4/       Commodore 16 / Plus/4: TED video, sound and timers, ROM banking, virtual drive
  machines/atom/        Acorn Atom: 6847 video, 8255 keyboard, 8271 disc pack, kernel tape traps
  machines/msx/          MSX1/MSX2: slots, memory mapper, RTC, PPI keyboard, AY, cartridge mappers + SCC, WD2793 disk, CAS traps
  third_party/xdms/     DMS decompression (xDMS 1.3.2, public domain) with an in-memory driver (dms_mem.c)
  jni_bridge.cpp        Kotlin <-> C++
app/src/main/java/uk/kilobyteduo/
  MainActivity.kt       Screens, menu, files, save states
  SecondScreen.kt       Puts a view on the second display (Android Presentation API)
  Emulator.kt           Emulation thread, audio-paced timing
  ScreenView.kt         Display scaling and scanlines
  KeyboardView.kt       Multi-touch keyboard drawn from a layout
  KeyboardLayout.kt     Keyboard layouts and joystick mappings per machine
  Input.kt              Buttons, sticks, triggers, remapping, settings
  Machines.kt           One profile per computer family: ROMs, models, keyboards, controls, file types
tests/                  Desktop test harnesses (Z80 exerciser, Spectrum boot/load)
```

Adding a machine means writing a `Machine` subclass in C++ and a `KeyboardLayout` in Kotlin.

### Desktop tests

```
cd tests
g++ -O2 -o zextest zextest.cpp ../app/src/main/cpp/core/z80.cpp
./zextest zexdoc.com            # needs the CP/M zexdoc.com / zexall.com binaries
g++ -O2 -o spectest spectest.cpp ../app/src/main/cpp/machines/spectrum/spectrum.cpp \
    ../app/src/main/cpp/core/z80.cpp ../app/src/main/cpp/core/tape.cpp ../app/src/main/cpp/core/ay8912.cpp
python3 maketap.py test.tap
./spectest ../app/src/main/assets/roms test.tap 1 300 out.ppm 128   # last arg: 48 or 128
g++ -O2 -std=c++17 -o if1test if1test.cpp ../app/src/main/cpp/machines/spectrum/*.cpp ../app/src/main/cpp/core/z80.cpp \
    ../app/src/main/cpp/core/tape.cpp ../app/src/main/cpp/core/ay8912.cpp ../app/src/main/cpp/core/fdc765.cpp -lz
./if1test ../app/src/main/assets/roms blank t.mdr 3000 '10 FORMAT "m";1;"TEST"' '20 SAVE *"m";1;"DATA" CODE 0,100' '30 CAT 1'   # Interface 1 Microdrive
g++ -O2 -o aytest aytest.cpp ../app/src/main/cpp/core/ay8912.cpp && ./aytest   # AY pitch check
python3 makecpc.py                                  # hello.dsk and red.cdt test media
C=../app/src/main/cpp
g++ -O2 -o cpctest cpctest.cpp $C/machines/cpc/cpc.cpp $C/core/z80.cpp $C/core/tape.cpp $C/core/ay8912.cpp $C/core/fdc765.cpp
./cpctest ../app/src/main/assets/roms 6128 hello.dsk 400 out.ppm
g++ -O2 -o klaus klaus.cpp $C/core/m6502.cpp && ./klaus 6502_functional_test.bin   # Klaus Dormann's test binary
python3 c64basic.py hello.prg '10 POKE 53280,2:PRINT "HELLO"'                      # tiny BASIC tokenizer
python3 maked64.py hello.prg && python3 maketap64.py hello.prg hello.tap HELLO     # test.d64 / hello.tap
g++ -O2 -o c64test c64test.cpp $C/machines/c64/c64.cpp $C/core/m6502.cpp $C/core/cia6526.cpp $C/core/sid6581.cpp
R=../app/src/main/assets/roms
./c64test $R/c64-basic.rom $R/c64-kernal.rom $R/c64-chargen.rom test.d64 400 out.ppm
python3 makenib.py test.d64 test.nib test.g64                                     # GCR-encoded test disks
python3 mkdriverom.py                                                             # hand-written test "DOS" ROMs
D="$C/machines/c64/c64.cpp $C/machines/c64/drive1541.cpp $C/core/m6502.cpp $C/core/cia6526.cpp $C/core/sid6581.cpp $C/core/gcr.cpp $C/core/via6522.cpp"
g++ -O2 -o drivetest drivetest.cpp $D && ./drivetest drive_read1.rom test.nib 60  # head stepping + GCR reading
g++ -O2 -o bustest bustest.cpp $D && ./bustest                                    # IEC lines + ATN acknowledge
g++ -O2 -o irqtest irqtest.cpp $D && ./irqtest                                    # VIA interrupts and timing
```

486 PC: the CPU core is checked against hardware-recorded test suites and the machine is booted with SeaBIOS.

```
C=../app/src/main/cpp
g++ -O2 -std=c++17 -I$C/core -o sst386 sst386.cpp $C/core/i386.cpp $C/core/i386_pm.cpp $C/core/i387.cpp -lz
./sst386 path/to/SingleStepTests/80386/v1_ex_real_mode        # 1,758,670 of 1,758,699 pass (the rest are 386EX quirks)
python3 pm386txt.py path/to/SingleStepTests_80386_protected/v1 pm386.txt
g++ -O2 -std=c++17 -I$C/core -o pm386test pm386test.cpp $C/core/i386.cpp $C/core/i386_pm.cpp $C/core/i387.cpp
./pm386test "" 2 pm386.txt                                     # 6,048 of 6,100 (the rest are 86Box quirks)
g++ -O2 -std=c++17 -I$C/machines/pc -o pc486mkhd pc486mkhd.cpp $C/machines/pc/pcdisk.cpp
nasm -f bin pc486/pmtest.asm -o PMTEST.COM && nasm -f bin pc486/gfx.asm -o GFX.COM && nasm -f bin pc486/sbtest.asm -o SBTEST.COM
./pc486mkhd 100 hd.img PMTEST.COM PMTEST.COM GFX.COM GFX.COM SBTEST.COM SBTEST.COM
g++ -O2 -std=c++17 -I$C/machines/pc486 -I$C/core -o pc486test pc486test.cpp $C/machines/pc486/*.cpp $C/core/i386.cpp $C/core/i386_pm.cpp $C/core/i387.cpp $C/core/netstack.cpp -lpthread
TYPE=$'pmtest\nsbtest\n' TYPEFRAME=700 ./pc486test 1100 hd.img       # boots FreeDOS, prints PM test: entry=PPPPPP
g++ -O2 -std=c++17 -I$C/machines/pc486 -I$C/core -o nettest nettest.cpp $C/core/netstack.cpp -lpthread
./nettest                                                      # NE2000 + router: DHCP, ARP, DNS, TCP echo and a 200 KB download
python3 mkiso.py floppy144.img test.iso && ./pc486test 500 "" "" test.iso   # El Torito boot from the CD
g++ -O2 -std=c++17 -o bbctest bbctest.cpp $C/machines/bbc/bbc.cpp $C/core/m6502.cpp $C/core/via6522.cpp $C/core/uef.cpp $C/machines/pc486/ide.cpp $C/core/econet.cpp $C/core/econetfs.cpp $C/core/econetaun.cpp -lz
python3 mkbbchd.py w.dat 20 && ./bbctest model 128 hd w.dat run 150 type "*ADFS|" run 50 type "*CAT|" run 60 screen   # Winchester + ADFS
g++ -O2 -std=c++17 -o aunserve aunserve.cpp $C/core/econet.cpp $C/core/econetfs.cpp $C/core/econetaun.cpp -lpthread
(./aunserve efs 32769 40 1=127.0.0.1:32768 &) && ./bbctest econet 1 aun 32768 1 254=127.0.0.1:32769 run 150 type "*NET|" run 30 type "*I AM PETE|" realtime 150 type "*CAT|" realtime 150 screen   # over AUN (UDP)
g++ -O2 -std=c++17 -o enettest enettest.cpp $C/machines/bbc/bbc.cpp $C/core/m6502.cpp $C/core/via6522.cpp $C/core/uef.cpp $C/machines/pc486/ide.cpp $C/core/econet.cpp -lz
./enettest wfs.dat auto run 300 c "*NET|" run 100 c "00|" run 100 c "PASS|" run 100 c "*CAT|" run 200 ss cs   # E-Net: client + WFS server (disc made by the app)
g++ -O2 -std=c++17 -o mdfstest mdfstest.cpp $C/core/z80.cpp $C/core/econet.cpp
BOOT=util QUIET=1 TAT=1000 TYPE='|~L' ./mdfstest MDFS64.ROM MASTER 1300   # SJ MDFS box alone: utility mode on its serial port, list discs
BOOT=util HD=hd.img HDMB=20 SCSITRACE=1 QUIET=1 TAT=1000 TYPE='|~F~E~Y~Y~1|~ ~~~~~~~~~~~~~~~~~~~~DATA|~~~~' ./mdfstest MDFS64.ROM MASTER 6000   # format a SCSI hard disc
g++ -O2 -std=c++17 -o mdfsnet mdfsnet.cpp $C/machines/bbc/bbc.cpp $C/core/m6502.cpp $C/core/via6522.cpp $C/core/uef.cpp $C/machines/pc486/ide.cpp $C/core/econet.cpp $C/core/z80.cpp -lz
./mdfsnet MDFS64.ROM MASTER hd hd.img run 1200 c "*NET|" c "*I AM SYST SYST|" run 200 c "*CAT|" run 300 cs   # a BBC and the SJ MDFS box (add master, trace)
mkdir -p efs && ./bbctest econet 1 fs efs run 150 type "*NET|" run 30 type "*I AM PETE|" run 150 type "*CAT|" run 150 screen   # Econet + file server
```

## Roadmap

1. ~~Spectrum 128K / +2~~ (done in 0.2); ~~+3 with disk drive~~ (0.42)
2. ~~Amstrad CPC 464/6128~~ (done in 0.3); CPC Plus later
3. ~~Commodore 64~~ (0.4) ~~and 1541 drive~~ (0.5); ~~VIC-20~~ (0.10)
4. ~~Acorn Atom~~ (0.43); ~~BBC Micro Model B~~ (0.13), ~~BBC Master 128~~ (0.39); ~~Apple II family~~ (0.18); ~~ZX81~~ (0.23); ~~Atari 800XL~~ (0.24); ~~Acorn Electron~~ (0.29); ~~Oric Atmos / Oric-1~~ (0.30); ~~Dragon 32/64~~ (0.31); ~~TRS-80 Model I / III~~ (0.32); ~~Tandy CoCo 2~~ (0.33); ~~IBM PC/XT and Tandy 1000~~ (0.34); ~~Atari ST~~ (0.36); ~~Macintosh Plus / 512Ke~~ (0.37); ~~Amiga 500~~ (0.38); ~~MSX1~~ (0.40); ~~MSX2~~ (0.41); ~~Spectrum +3~~ (0.42); ~~Commodore 16 / Plus/4~~ (0.44); ~~Commodore 128~~ (0.45); ~~Victor 9000~~ (0.46); ~~LOBO MAX-80~~ (0.47); ~~Apricot PC~~ (0.48); ~~Plexus P/20~~ (0.50); ~~Acorn Archimedes A3000~~ (0.51); ~~Apple IIGS~~ (0.52); ~~Amiga 1200~~ (0.53); ~~Apple Lisa~~ (0.54); ~~TI-99/4A and TI-99/4~~ (0.55); ~~Commodore PET / CBM~~ (0.56); ~~DEC Rainbow 100~~ (0.57); ~~Spectrum 16K, +2, +2A, Pentagon/TR-DOS, PZX/CSW/SZX/RZX~~ (0.59); ~~Sinclair QL~~ (0.60); ~~Spectrum Interface 1 and Microdrives~~ (0.61); ~~WiFi modem: C64, C128, Plus/4, Apple II~~ (0.62); ~~WiFi modem: BBC, Spectrum 128, QL, MSX~~ (0.63); ~~WiFi modem: PC, Atari ST, Amiga, Mac, IIGS, Lisa, Rainbow, Archimedes~~ (0.64); ~~WiFi modem: Amstrad CPC~~ (0.65); ~~WiFi modem: Atari 800XL, Dragon 64, CoCo, TRS-80, VIC-20, TI-99/4A~~ (0.66); ~~ROM files menu, free Open ROMs for the C64~~ (0.67); ~~WiFi modem: Interface 1 RS232, Apricot, Victor 9000, MAX-80, Plexus~~ (0.68); ~~Commodore disks saved, new blank disks for most computers~~ (0.69); ~~Saving to tape: Spectrum, CPC, C64/C128, VIC-20, PET, Plus/4~~ (0.70); ~~Saving to tape: BBC, Electron, MSX, Atari 800~~ (0.71); ~~Saving to tape: Oric, Dragon, CoCo, TRS-80, ZX81, Atom~~ (0.72); ~~Dragon and CoCo disk drives~~ (0.73); ~~Electron Plus 3 (ADFS and DFS)~~ (0.74); ~~TRS-80 Model I/III disks~~ (0.75); ~~Oric Microdisc (Sedoric)~~ (0.76); ~~Mac Plus SCSI hard disk~~ (0.77); ~~Atari ST ACSI hard disk, EmuTOS~~ (0.78); ~~Apple II ProDOS hard disk~~ (0.79); ~~Readable, aligned on-screen keyboards~~ (0.80); ~~Oric-1, TRS-80, Plus/4 and QL keyboards from photos~~ (0.81); ~~Apple //e keyboard from a photo~~ (0.82); ~~Type/paste text, disk directories, BBC sideways ROMs~~ (0.83); ~~Layouts for any screen: portrait, foldables, external displays, real keyboards~~ (0.84); ~~Renamed Kilobyte~~ (0.85); ~~Spectrum +2/+2A/+3 keyboard from photos~~ (0.87); ~~PC turbo~~ (0.88); ~~486 PC: 486DX2/DX4 with FPU, SeaBIOS, SVGA, Sound Blaster 16 + OPL3, IDE, CD-ROM~~ (0.89); ~~486 PC: NE2000 Ethernet with a built-in router~~ (0.90); ~~BBC Micro and Master Winchester hard disc (ADFS)~~ (0.91); ~~Econet for the BBC Micro and Master, with a built-in file server~~ (0.92); ~~Econet for the Archimedes and Atom, AUN over UDP~~ (0.93); ~~Amcom E-Net file server (WFS on a background BBC)~~ (0.94); ~~Passwords on the built-in file server~~ (0.95); ~~SJ MDFS users (%PASSWORDS) and installing Acorn ZIPs~~ (0.96); ~~SJ Research MDFS server box (Z80, SDLC Econet, SJ's own software)~~ (0.97); ~~MDFS SCSI hard discs, utility mode terminal, saved settings~~ (0.98)
5. Foldable phones: in tabletop mode (half-folded), the display goes on the top half and the keyboard on the bottom half, split at the hinge
6. Game browser with screenshots, per-game settings, on-screen controls for touch-only devices

## Credits

© 2026 Pete Walton. Made using AI from Claude. Licensed under the GNU GPL v3 or later.

## Legal

**Two editions.** The app builds as two product flavours from the same code. **public** (Kilobyte-public.apk, app id uk.kilobyteduo.public) carries only what can be given away: the free replacements (Open ROMs, EmuTOS, Minerva, SeaBIOS, FreeDOS) and the Sinclair and Amstrad ROMs (Spectrum, ZX81, QL, CPC), which Amstrad lets emulators include. **personal** (Kilobyte.apk, app id uk.kilobyteduo, so it installs over earlier builds) adds everything in app/src/personal/assets: the commercial ROMs and disks. The public edition also leaves out the Lisa, Apricot, Victor 9000, Rainbow, Plexus P/20 and LOBO MAX-80 (HIDDEN_MACHINES in app/build.gradle.kts): they're only of interest with their original commercial software, and would suit a desktop version better. In the public edition a computer without its ROMs says which files it needs and where to add them (ROM files); the C64 falls back to the Open ROMs and the Atari ST to EmuTOS. CI builds both and runs tools/checkpublic.sh, which fails if the public APK holds any personal file (by name or content). New commercial ROMs go in app/src/personal/assets/roms. The test programs read ROMs through tests/roms, which links to both folders. **Repositories.** Development happens in the private repository (pjwalton1972/KilobyteDuo), which has app/src/personal and the throwaway personal signing key. The public repository, https://github.com/pjwalton1972/Kilobyte, gets a copy of everything else: tools/export-public.sh copies the tree without app/src/personal, the keystore, compiled test programs and links to personal ROMs, swaps in tools/public/build.yml as its CI (public edition only, signed with the public key from that repository's secrets), and commits it there as one commit per release. Never push this repository's history to the public one: it contains the commercial ROMs.

The app's open-source notices are in app/src/main/assets/licenses/NOTICES.txt, shown by **About → Open-source licences**: the TRS-80 character sets (xtrs, MIT-style; trs80, MIT), the Plexus P/20 model (after plexus_20_emu, MIT), the LOBO MAX-80 model (after lobo_max80, MIT), four small parts based on BSD-licensed MAME files (the PET's 6702 dongle, the Lisa's video PROM walk, the Rainbow's DC012 video, the Victor 9000's floppy motor speed), xDMS (public domain), AndroidX and the Kotlin standard library (Apache 2.0), and the GPL/LGPL programs shipped with it (SeaBIOS, FreeDOS kernel and FreeCOM, CuteMouse, EmuTOS, Minerva, the Open ROMs) with a link to the exact source of each version shipped. The screen also shows the full GNU GPL v2, GPL v3 and LGPL v3 texts. Minerva is GPL v2 only, so its source (minerva-1.98a1-source.zip) is inside the app, and **Save source code** writes it to KilobyteDuo/Sources; the "v2 or later" programs are passed on under GPL v3, which allows the source to be linked. When updating any of these programs, update its version and source link in NOTICES.txt (and replace the Minerva zip if the ROM changes), and keep the sources of old releases available for three years. Kilobyte itself is free software under the GNU GPL, version 3 or (at your option) any later version (LICENSE; each source file says so in its SPDX line). The licence covers the code, not the ROMs or the programs shipped beside it, which keep their own. Keep NOTICES.txt up to date when adding code or libraries from elsewhere.

SeaBIOS and SeaVGABIOS (assets/roms/seabios.bin and vgabios-stdvga.bin, the 486 PC's firmware, from Debian's seabios 1.16.3-2 package) are LGPL v3, with their source at seabios.org; the notices are in app/src/main/assets/licenses (seabios.txt, seabios-copyright.txt). They are free to include in a public release.
The Open ROMs (bin/basic_generic.rom, kernal_generic.rom, chargen_openroms.rom from https://github.com/MEGA65/open-roms, commit ad178dbe) are © Paul Gardner-Stephen and Roman Standzikowski, under the GNU LGPL 3 (some BASIC parts © Microsoft, MIT licence); the licence texts are in app/src/main/assets/licenses. They are free to include in a public release.
EmuTOS (emutos-192uk.img, the 192K UK build from the hatariB emulator, via retrobios) is GPL, with its source at github.com/emutos/emutos; the notice is in app/src/main/assets/licenses/emutos.txt. It is free to include in a public release (replacing it with an official EmuTOS release build would be tidier).

The ZX Spectrum (including the +2 and +3 ROMs) and Amstrad CPC ROMs are © Amstrad plc (CPC BASIC © Locomotive Software).
The MSX RS-232C cartridge ROM comes from retrobios; remove it before a public release.
The Super Serial Card ROM (341-0065-A, © Apple) comes from retrobios; remove it before a public release.
The Amstrad RS232C interface ROM (v1.01, © Amstrad) was supplied by the user; remove it before a public release.
The TI RS232 card's DSR ROM (© Texas Instruments) comes from retrobios; remove it before a public release.
DragonDOS 1.0 (© Dragon Data) and CoCo Disk BASIC 1.0 (© Tandy/Microsoft) come from retrobios; remove them before a public release.
The Electron Plus 3's ADFS and the ACP 1770 DFS (© Acorn) come from retrobios; remove them before a public release.
ADFS 1.30 for the BBC Model B (assets/roms/bbc-adfs130.rom, © Acorn) comes from the BeebEm repository (stardot/beebem-windows); remove it before a public release.
Acorn's DNFS 3.60 and ANFS 4.25 (assets/roms/bbc-dnfs.rom and bbcmaster-anfs425.rom, © Acorn) come from the BeebEm repository; remove them before a public release.
Amcom's E-Net client ROMs 6.14B and 6.23M and WFS 6.34B (assets/roms/amcom-enet614b.rom, amcom-enet623m.rom, amcom-wfs634b.rom, © Amcom 1986) were supplied by the user; remove them before a public release.
SJ Research's MDFS boot ROM and system floppy are not included: the user supplies them (Econet → SJ Research MDFS file server).
The Oric Microdisc EPROM (© Oric International) comes from retrobios, and the blank Sedoric 4 disk (app/src/personal/assets/disks/sedoric4.dsk) from the oric-software/sedoric repository, which states no licence; remove them before a public release.
The Mac SCSI driver (assets/roms/mac-scsi-driver.bin, as installed by Apple HD SC Setup 7.3.5, © Apple) comes from the sfuller/pimpmyplus repository; remove it before a public release (new Mac hard disks would then need a driver written for the app).
The Interface 1 ROM (edition 2, © Sinclair Research, now Amstrad) comes from retrobios; Amstrad's permission for the Spectrum ROMs covers it.
The Pentagon 128 ROMs and TR-DOS 5.03 (© Technology Research) come from retrobios; remove them before a public release.
The Commodore 64 and 1541 ROMs are © Commodore Business Machines (rights now held by Cloanto). They are
included in this private build for personal use; remove them before distributing the app publicly. Amstrad allows it to be distributed for
use with emulators, provided the copyright message is not changed.
The BBC Micro ROMs (MOS 1.20, BASIC II, DFS 2.26) are © Acorn Computers / BBC; they and the SAA5050
teletext font come from the B-em emulator, which ships them "in good faith". Like the Commodore ROMs,
remove them before any public release.
The BBC Master 128 MOS 3.20 ROM image and its default CMOS settings come from the MAME bbcm set (via retrobios);
remove them before a public release too.
The Apple II ROMs (© Apple) come from the AppleWin project; the //c ROM isn't included and is
installed by the user. Remove them before any public release too.
The ZX81 ROM (© Sinclair Research, now Amstrad) is the edition 3 ROM from the EightyOne emulator;
remove it before any public release as well.
The Atari XL OS and BASIC ROMs (© Atari Corp.) are the ones Darek Mihocka distributes with Xformer
under Atari's permission (github.com/softmac/xformer10); check that permission covers any public release.
The Electron OS 1.00 ROM (© Acorn) comes from the ElectronFpga project; remove it before a public release.
The Oric BASIC 1.0 / 1.1 ROMs (© Tangerine) come from the Oric MiSTer core; remove them before a public release too.
The Dragon 32 and Dragon 64 ROMs (© Dragon Data / Microsoft) and the CoCo 2 Color BASIC 1.3 / Extended Color BASIC 1.1
ROMs (© Tandy / Microsoft) come from the MiSTer Dragon/CoCo2 core releases; remove them before a public release.
The TRS-80 Model I Level II and Model III ROMs (© Tandy / Microsoft) come from lkesteloot/trs80; remove them
before a public release. The TRS-80 character sets are from xtrs (Tim Mann), whose notice is kept in trs80_font.h.
The IBM PC/XT BIOS and BASIC (© IBM, 08 Nov 1982), the Tandy 1000 SX BIOS (© Tandy / Phoenix) and the CGA
character set come from the 86Box ROM collection; remove them before a public release. The FreeDOS kernel
and FreeCOM (GPL, github.com/FDOS) make up pc-freedos.img, with the CuteMouse 2.1b4 driver (GPL, github.com/davidebreso/ctmouse); they are separate programs shipped beside the app, which is
fine under the GPL as long as their source is offered (see NOTICES.txt). The boot sectors the app writes on new PC disks (pc_boot.h) are Kilobyte's own (tools/pcboot.asm), so no GPL code is compiled into the app. The Apricot's 8089 I/O processor (core/i8089) was rewritten from Intel's description of the chip in 0.98.3, replacing a version that followed MAME's GPL i8089, and the Rainbow's floppy status bits were redone from the controller's own state.
The Atari TOS 1.00, 1.02 and 1.04 UK ROMs (© Atari Corp.) come from th-otto/tos1x and the retrobios collection;
remove them before a public release.
The Macintosh Plus ROM and the System 6.0.8 and System 3.0 disks (© Apple) come from the retrobios collection;
remove them before a public release.
The Amiga Kickstart 1.3, 2.04 and 3.1 (A1200, 40.68) ROMs (© Commodore-Amiga, now Cloanto) come from the retrobios collection;
remove them before a public release.
The Apricot PC boot ROM (© ACT) comes from the MAME apricot set (BIOS Ve009);
remove it before a public release.
The Apple IIGS ROM 3 and character generator (© Apple) come from the retrobios collection;
remove them before a public release.
The Apple Lisa boot ROM (Rev H) and video state PROM (© Apple) come from the MAME lisa sets, and the ProFile with
the Lisa Office System 3.1 (© Apple) from the LisaOnline project; remove them before a public release.
The QL JS ROM (© Sinclair Research, now Amstrad) comes from the jscrane/QL project; Minerva 1.98 is GPL (from sQLux);
Toolkit II (© Tony Tebby, freely distributed) and the IPC firmware (© Sinclair) are included for personal use: remove the JS ROM,
Toolkit II and the IPC firmware before a public release.
The DEC Rainbow 100-B boot ROM (V5.03), language ROM and character ROM (© Digital Equipment Corporation) match
MAME's rainbow set; remove them before a public release.
The PET BASIC 1, 2 and 4, editor, KERNAL and character ROMs and the SuperPET's Waterloo ROMs (© Commodore,
© Waterloo) come from the retrobios collection (VICE's PET set); remove them before a public release.
The TI-99/4A and TI-99/4 console ROMs and GROMs and the disk controller DSR (© Texas Instruments) come from the
retrobios collection (MAME ti99_4a, ti99_4 and ti99_fdc sets); remove them before a public release.
The RISC OS 3.11 ROM and default CMOS (© Acorn) come from the MAME aa310 set and Arculator's ROM311 (via retrobios);
remove them before a public release.
The Plexus P/20 U15 and U17 boot ROMs (© Plexus Computers) come from the plexus-p20 project (github.com/misterblack1/plexus-p20);
remove them before a public release.
The LOBO MAX-80 boot ROM (© Lobo Systems) comes from the lobo_max80 project's reference folder;
remove it before a public release.
The Victor 9000 BIOS, floppy controller and keyboard ROMs (© Victor Business Products) come from the MAME victor9k sets;
remove them before a public release.
The Commodore 128 BASIC 7.0, KERNAL and character ROMs (© Commodore, now Cloanto) come from the VICE set (via retrobios);
remove them before a public release.
The Commodore 16 / Plus/4 BASIC, KERNAL and 3-plus-1 ROMs (© Commodore, now Cloanto) come from the VICE set (via retrobios);
remove them before a public release.
The Acorn Atom kernel, BASIC, floating-point and DOS ROMs (© Acorn) come from the MAME atom set (via retrobios);
remove them before a public release.
The MSX and MSX2 BIOS/BASIC, MSX2 sub-ROM and Disk BASIC ROMs (© Microsoft / ASCII) come from the retrobios collection;
remove them before a public release.
