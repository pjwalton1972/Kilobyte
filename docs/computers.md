# Kilobyte: the computers in detail

What each emulated computer has: its chips, models, disk systems, file types and quirks.

## ZX Spectrum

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

On the Spectrum 128's own menu and BASIC editor, the D-pad and stick work as the cursor keys and A is ENTER, so you can pick menu options with the controls; as soon as a game is running they go back to being the joystick.

## Amstrad CPC

| Feature | Status |
|---|---|
| Models | CPC 6128 (default; disk drive, 128K) and CPC 464 (tape), chosen from Menu → Computer |
| Video | Gate array with modes 0/1/2, 27-colour palette, 6845 CRTC emulated per character (split screens, scrolling, overscan) |
| Sound | AY-3-8912 at 1 MHz |
| Files | `.DSK` disks (standard and extended), `.CDT` tapes, `.SNA` snapshots, also inside `.ZIP` |
| Disks | uPD765 controller; inserting a disk finds the program on it and types `RUN"name` (or `|CPM`); games that save to disk keep their changes for "Resume" |
| Tapes | Real-time loading, fast-forwarded automatically; the CPC switches the tape motor itself |
| Joystick | The built-in controls drive the CPC joystick port |

## Commodore 64

| Feature | Status |
|---|---|
| CPU | 6510 with the undocumented opcodes; passes Klaus Dormann's 6502 functional test |
| Video | VIC-II: all text/bitmap modes, ECM, smooth scrolling, 8 sprites (expand, multicolour, priority, collisions), raster interrupts, bad lines, top/bottom border opening |
| Sound | SID: 3 voices (triangle, saw, pulse, noise, ring mod, sync), ADSR envelopes, multimode filter, volume-register samples |
| I/O | Two CIAs (timers, time of day, keyboard, both joystick ports, NMI/RESTORE) |
| Files | `.PRG`, `.T64`, `.D64`, `.NIB` and `.G64` (raw GCR disks decoded to sectors; instant loads through a virtual drive, including `LOAD"$",8`), `.TAP` (real tape loading, fast-forwarded) |
| Autostart | PRG/T64 are injected and RUN; D64 types `LOAD"*",8,1` then `RUN`; TAP types `LOAD"",1`, stops the deck when loaded and RUNs, re-pressing PLAY for turbo loaders |
| 1541 drive | Full emulation of the real drive (default; Menu → Disk drive switches to the fast virtual drive): its own 6502, two VIA 6522s, stepper-motor head with half tracks, raw GCR read/write with sync detection and byte-ready on the CPU's SO pin, IEC serial bus with ATN auto-acknowledge, clocked at 1 MHz beside the C64. Loads copy-protected `.NIB`/`.G64` disks and fast loaders. The fast virtual drive loads ordinary disks instantly |
| ROMs | The original Commodore BASIC, KERNAL, character and 1541 DOS ROMs when you add them (ROM files), otherwise the free Open ROMs; other ROMs (e.g. JiffyDOS) can be installed from the menu |

Not yet: cartridges; NTSC; writing changed disks back to files.

## Atari ST

| Feature | Status |
|---|---|
| Models | 1040 STF with TOS 1.04 (default), 520 STFM with TOS 1.02, 520 ST with TOS 1.00 (UK ROMs), 1 MB |
| CPU | 68000 at 8 MHz, with address and bus errors; passes the SingleStepTests 68000 suite (tests/sst68000.cpp) |
| Video | Shifter low and medium resolution, palette changes per line, 50 Hz PAL timing, HBL and VBL interrupts |
| I/O | MFP 68901 (all timers and interrupts), IKBD (mouse, joystick, clock), YM2149 sound |
| Disks | WD1772 floppy controller through DMA, `.ST` and `.MSA` images (`.ST` changes are written back) |
| Mouse | Touch the space above the keyboard like a trackpad, or **🖱 Pad** for a full-size trackpad with buttons; **🕹** (or L2) lets the d-pad and left stick drive the mouse, A and B as the buttons; the right stick always moves it; a Bluetooth/USB mouse works too |

Not yet: the mono monitor (high resolution), STE features, hard disks.

## Macintosh

| Feature | Status |
|---|---|
| Models | Macintosh Plus with 4 MB (default, System 6.0.8) and Macintosh 512Ke (System 3.0); both use the Plus ROM |
| Video and sound | 512x342 black and white, both screen buffers; the 22 kHz PWM sound buffer with volume |
| Disks | IWM with two 800K Sony drives. Disks are rebuilt as real GCR tracks, so the Mac's own driver reads and writes them; the bundled System disk goes in the internal drive and the game in the external one. `.DSK`/`.IMG` (400K, 800K) and DiskCopy 4.2 (`.IMAGE`, `.DC42`); changes are written back |
| Input | M0110A keyboard (with keypad and arrows), mouse through the SCC quadrature interrupts, clock and parameter RAM |
| Speed | Runs flat out through the memory test and while a drive is spinning |

Not yet: SCSI hard disks, the Mac 128K/512K with their 64K ROM, serial ports.

## Amiga

| Feature | Status |
|---|---|
| Models | Amiga 500 (default: Kickstart 1.3, 512K chip + 512K slow RAM), Amiga 500+ (Kickstart 2.04, 1 MB chip RAM, ECS Agnus) and Amiga 1200 (68EC020, AGA, 2 MB chip RAM, Kickstart 3.1) |
| 68020 (A1200) | The shared 68000 core in 68020 mode: full extension words (scaled indexes, memory indirection), Bcc.L, MULx.L/DIVx.L (64-bit), bit fields, CAS/CAS2, CHK2/CMP2, PACK/UNPK, TRAPcc, EXTB, LINK.L, MOVEC with CACR, format 2/A frames, data at any alignment; checked with a boot-block test (tests/mk020.py) |
| AGA (A1200) | Up to 8 planes, 256 colours from a 24-bit palette (bank select and LOCT), FMODE 1x/2x/4x bitplane fetches, HAM8, BPLCON4 colour XOR and sprite banks, playfield 2 colour offset, 32/64-pixel wide sprites, super hires, border blank, DIWHIGH; Lisa and Alice ids for Kickstart (tests/mkaga.py draws a 256-colour screen) |
| Gayle IDE (A1200) | One IDE hard disk for scsi.device: `.HDF` images, with a Rigid Disk Block or as a bare partition (a WinUAE hardfile gets a made-up RDB with one bootable DH0); kept in KilobyteDuo/Amiga and written back in place; the menu makes empty FFS hard files of 50/100/250 MB |
| Agnus | Beam counter, copper (WAIT, SKIP, MOVE with DMA slot sharing), blitter (area with shifts, masks and fill; line mode), bitplane and sprite DMA |
| Denise | Lores and hires, 1-6 planes, EHB, HAM, dual playfield, smooth scrolling, interlace, 8 sprites with attach mode, priorities and collisions |
| Paula | Interrupts, 4-channel DMA audio with the A500 filter, disk DMA with word sync reading real MFM tracks built from the ADF (writes are decoded back); an external DF1: on SEL1 that Kickstart finds as a 3.5" drive (OPT_SECOND_DRIVE: plugged in unless you unplug it under Tapes, disks and drives → External drive DF1:; Drive DF1: takes a disk or a new blank one, written back as it changes) |
| CIAs | Timers, TOD, keyboard serial with handshake, disk control, joystick fire buttons |
| Input | Joystick in port 2, mouse in port 1 (trackpad, stick or real mouse), the A500 keyboard |
| Files | `.ADF`, `.ADZ` and `.DMS` (all DiskMasher packing modes, via xDMS); "Swap disk" changes disks for multi-disk games. Changes to DMS disks last for the session (and in saved states) |

Checked against Dirk Hoffmann's vAmigaTS hardware tests (blitter fill and line modes, copper, sprites, CIA).
Not yet: password-protected DMS, extended/copy-protected ADFs, a second drive, accurate CPU/DMA bus contention, fast RAM and the PCMCIA slot on the A1200, an FPU.

## MSX

| Feature | Status |
|---|---|
| Models | MSX1 (international BIOS and MSX BASIC 1.0, 50 Hz), 64K RAM in slot 3; MSX2 (BASIC 2.1, 50 Hz), slot 3 expanded with 128K memory-mapped RAM and the sub-ROM, RP5C01 clock |
| Video | MSX1: TMS9918A: text, Graphics I and II, multicolour; 32 sprites (4 per line, 5th-sprite and collision flags, magnified, 16x16). MSX2: V9938 with 128K VRAM: SCREEN 0-8 (80-column text, 256/512-pixel bitmaps up to 256 colours), 512-colour palette, sprite mode 2 (8 per line, per-line colours), vertical scroll, line interrupts, the command engine (instant) |
| Sound | AY-3-8910 and key click; the Konami SCC wavetable chip in SCC cartridges |
| Cartridges | `.ROM`/`.MX1`/`.MX2` in slot 1: plain 16K/32K/48K and MegaROMs (Konami, Konami SCC, ASCII 8K, ASCII 16K), mapper guessed from the code |
| Disks | Disk BASIC in slot 2 with a WD2793 (Philips interface); `.DSK` 360K/720K, read and write, AUTOEXEC.BAS/MSX-DOS boot |
| Tapes | `.CAS` through the BIOS tape routines (instant); `CLOAD`, `BLOAD"CAS:",R` or `RUN"CAS:"` typed automatically |

Not yet: MSX2+/turboR, V9938 interlace and page blinking, horizontal adjust, mappers needing a database (e.g. some ASCII/Konami variants), writing tapes.

## Acorn Atom

| Feature | Status |
|---|---|
| Model | Fully expanded Atom (RAM #0000-#9FFF) with the floating-point ROM and the disc pack |
| Video | MC6847: 32 x 16 text, semigraphics, all eight graphics modes (CLEAR 0-4 and colour modes) |
| Sound | The speaker on the 8255; a 6522 VIA at #B800 |
| Tapes | `.UEF`, `.ATM` and `.TAP` (ATM archives) load instantly through the kernel's tape routines; LOAD/RUN or *RUN typed automatically |
| Disks | Atom DOS with the 8271 controller (interrupt on NMI); `.DSK`/`.40T` 100K images, read and write; *DOS and the first file run automatically |

Not yet: the utility ROM socket at #A000, real-time tape signals (custom loaders), a second drive.

## Victor 9000 / ACT Sirius 1

| Feature | Status |
|---|---|
| Model | 8088 at 5 MHz, 512K, the "Universal" BIOS |
| Video | HD6845 with character cells drawn from RAM: 80 x 25 in 10 x 16 cells (and 16-dot hi-res cells), reverse, underline, low intensity, secret; brightness and contrast follow the VIA |
| Keyboard | The keyboard's own 8021 microcontroller runs its ROM (new MCS-48 core), sending serially into VIA 2's shift register |
| Floppy | The real controller: three 6522s, the 8048 speed control processor running its ROM (spindle speed from its DAC, tach feedback), the GCR read/write logic with its decode ROM, byte-ready on the 8088's TEST pin; `.IMG` 1.2 MB double-sided images built into variable-speed zoned GCR tracks; writes are decoded back |
| Hard disk | The DMA interface board and a Xebec S1410 SASI controller; boots MS-DOS from hard disk images (e.g. Talking Star Trek) |

Not yet: sound (the CVSD speech codec), the serial ports, IEEE-488 and the printer.

## ACT Apricot PC / Xi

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

## Apple IIGS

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

## Apple Lisa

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

## DEC Rainbow 100

| Feature | Status |
|---|---|
| Model | Rainbow 100-B with 256K or 896K: boot ROM V5.03, boots MS-DOS (3.10b tested) and CP/M-86/80 2.1 from drive A, and the RX50 diagnostics disk |
| CPUs | The 8088 at 4.8 MHz and the Z80 at 4 MHz side by side: the Z80's private 2K and the shared 64K (with the ZFLIP address swap), the mailbox ports and interrupts in both directions, the 8088's prioritised interrupt vectors (with the 8251's DTR bit) |
| Video | DC011/DC012 from the screen RAM's linked lines: 80 and 132 columns, 24 and 48 lines, double-width and double-height lines, reverse, bold, blink, underline, reverse screen, smooth scrolling, DEC's dot stretching, the frame interrupt and its watchdog |
| Keyboard | LK201 at the protocol level on the 8251: key codes, the divisions' down-only, autorepeat and down/up modes, ALL UPS, metronome repeats, LEDs, bell and keyclick (sound), the power-up and ID replies |
| Disks | FD1793 (high level) on the RX50 controller: restore/seek/step, read and write sectors, read address, write track (so FORMAT works), index pulses; `.IMG` (400K RX50, written back), TeleDisk `.TD0` (both compressions) and ImageDisk `.IMD`; the menu makes a blank disk |
| Other | The 7201 serial chip with the power-up test's loopbacks, the NVRAM (Set-Up settings stored for United States), the system parameters |

Loading a disk restarts the computer and picks A at its boot menu. Hardware behaviour follows MAME's Rainbow driver and DEC's technical manual; the code is new, except the DC012 video commands and character drawing, which are based on MAME's BSD-licensed vtvideo (see the licences screen). The power-up test that reads the video signal back through the printer port, and the long timing tests run after power-on, are skipped (as a warm start does). Not yet: drives B to D, the hard disk, the colour graphics option, the serial ports to the outside, the ClikClok.

## Sinclair QL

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

## Commodore PET / CBM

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

## Texas Instruments TI-99/4A and TI-99/4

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

## Acorn Archimedes A3000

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

## Plexus P/20

| Feature | Status |
|---|---|
| Model | Plexus P/20: two 68010s at 10 MHz (the DMA processor boots and runs the I/O, the JOB processor runs UNIX), 2 MB |
| CPU | The shared 68000 core in 68010 mode: VBR, MOVEC, MOVES, RTD, format words, restartable bus errors with the 29-word frame, function codes on the bus |
| MMU | 4K pages, 2048 user and 2048 system entries, per-page R/W/X protection, user ids, referenced/altered bits |
| I/O | The CSR block (kills, boot A23, software interrupts, error latches), four MK68564 dual UARTs, the MC146818 clock and its RAM, the Multibus diagnostic loopback, parity-error diagnostics |
| Disk | SCSI port with an OMTI 5200 bridge to the hard disk (`.IMG`, or `.IMG.GZ` straight from the plexus-p20 project); UNIX's writes go back into the file, only the parts that changed |
| Console | UART A channel B drawn as an 80 x 24 VT100-style terminal (cursor addressing, scroll regions, insert/delete, reverse/bold/underline) with a terminal keyboard: SHIFT, CTRL, CAPS LOCK, arrows, PF1-PF4, ^C and ^D keys |

The ROM self-test passes and UNIX System V (Sys5.2r8) boots to single-user mode; `init 2` brings up multi-user with cron and the console login (root, no password). The hardware model follows Sprite_tm's MIT-licensed plexus-p20 emulator (github.com/Spritetm/plexus_20_emu). Not yet: the other serial ports as terminals, Multibus cards, the tape drive.

## LOBO MAX-80

| Feature | Status |
|---|---|
| Model | Z80 at 5.07 MHz, 128K banked in 32K chunks by the PIO, the 4K I/O block movable to any 4K boundary, the 512-byte boot ROM |
| Video | HD46505 CRTC with 2K of video RAM and two programmable 1K font RAMs (loaded by each OS): 80 x 24 in 8 x 9 cells, 40-column double width |
| Keyboard | The TRS-80 style matrix with F1-F4, ESC and CTRL |
| Floppy | MB8876 (WD1791 commands) on both the 5.25-inch and 8-inch connectors, Lost Data timing, read/write/format; `.IMD` images (saved back as IMD) and `.DMK` images; the boot device is picked from the disk |
| Other | 61 Hz tick interrupt, MSM5832 clock chip set from the host clock, the beeper |
| Software | CP/M 2.2, CP/M 3, LDOS 5.3, MAXDOS 6, DOSPLUS IV, MultiDOS all boot |
| Blank disks | An empty `.IMD` is an unformatted disk: Drive B → New blank disk (File → Drive B on the desktop), then FORMAT :1 under LDOS |

The device logic follows Fletto's MIT-licensed lobo_max80 emulator (github.com/fletto2/lobo_max80). Not yet: the SASI hard disk, the serial ports and printer, `.HFE` images.

## Commodore 128

| Feature | Status |
|---|---|
| Model | C128 (PAL): 128K in two banks, BASIC 7.0, the C128 KERNAL; C64 mode with GO64 |
| MMU | Configuration and preset registers ($FF00-$FF04), banks, common RAM, VIC RAM bank, mode register |
| Video | VIC-IIe for 40 columns (with the extra keyboard lines and the CHAREN bit for bitmap screens), 8563 VDC for 80 columns: text with attributes, cursor, block fill/copy, bitmap. The 40/80 key picks which screen is shown (and which the C128 starts on) |
| Keyboard | The full C128 keyboard: ESC, TAB, ALT, CAPS LOCK, HELP, LINE FEED, 40/80, NO SCROLL, the top-row cursor keys and the keypad |
| Programs | `.PRG` at $1C01 and `.D64` through the virtual drive 8 (LOAD + RUN typed for you); C64 programs ($0801) switch to C64 mode first |

Not yet: the Z80 and CP/M, 2 MHz timing, a real 1571, the VDC's 64K mode and interlace.

## Commodore 16 / Plus/4

| Feature | Status |
|---|---|
| Models | Plus/4 (64K, 3-plus-1 in ROM bank 1) and C16 (16K), PAL |
| TED | Text, multicolour, extended colour and bitmap modes, 121 colours, hardware cursor and flashing, smooth scrolling, raster interrupts, three timers, single/double clock |
| Sound | The TED's two square-wave voices, noise on voice 2, volume, DA mode |
| Programs | `.PRG`, `.P00`, `.T64` go straight into memory and RUN (or SYS) |
| Disks | `.D64` through a virtual drive 8 (KERNAL LOAD trap): `LOAD"*",8` and RUN typed automatically, `LOAD"$",8` lists the disk |

Not yet: tapes (`.TAP`), a real 1541/1551, cartridges, DIRECTORY and other disk commands, exact TED cycle timing.

## 486 PC

A mid-1990s PC compatible: a 486DX2-66 (or DX4-100, or DX-33 for games that run too fast) with its built-in FPU and 32 MB of RAM, on a PCI board with SeaBIOS as its BIOS. It has SVGA graphics (all the VGA modes plus VESA modes up to 1280x1024 in up to 32-bit colour), a Sound Blaster 16 with OPL3 FM music (BLASTER=A220 I5 D1 H5 T6), an IDE hard disk, an ATAPI CD-ROM drive, a 1.44 MB floppy drive, a PS/2 mouse and a 101-key keyboard. It's a separate computer from the IBM PC/XT (Computer → PC compatible).

- **Tapes, disks and drives → Hard disk (IDE)** makes a new hard disk with FreeDOS on it (64 MB to 500 MB, with CuteMouse, idle power saving and BLASTER set), or a blank one (up to 2 GB) to install an operating system on from a CD. Hard disk images (.IMG, .HDD, .VHD) can also be opened from the browser; the 486 uses the file in place, so big disks cost no memory and every change is saved straight away.
- **CD-ROM drive** takes ISO images and BIN/CUE sets (data and audio tracks; CD audio plays through the Sound Blaster's mixer). With no hard disk the PC starts from the CD; **Start from the CD** chooses it when there is one (handy for installers and boot CDs). From DOS, CDs need a CD-ROM driver and MSCDEX/SHSUCDX on the hard disk (FreeDOS's own LiveCD has them, and Windows 95/98 has its own drivers).
- The processor runs the full 386/486 instruction set in real, protected and virtual-8086 modes, with paging, task switching and the FPU: what DOS extenders, EMM386-style memory managers and protected-mode systems use. It is checked against hardware-recorded 386 test suites (see [Tests](development.md#tests)).
- Save states (quick save and resume) include the whole machine; the hard disk itself lives in its file.
- **Network:** an NE2000 Ethernet card at 300h, IRQ 10, on a private network with a router to the internet (like QEMU's user-mode networking): the PC gets 10.0.2.15 by DHCP, the gateway 10.0.2.2 is also the phone itself, and 10.0.2.3 answers DNS with the phone's resolver. TCP and UDP go out through ordinary sockets, so FTP, telnet, IRC, web browsers and mail work; ping works where Android allows it. Load a packet driver (NE2000.COM 0x60 10 0x300) for DOS programs such as mTCP; Windows 95/98 has its own NE2000 driver (I/O 300, IRQ 10).

[Back to the README](../README.md)
