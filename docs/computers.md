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

## Amstrad PC1512

| Feature | Status |
|---|---|
| Hardware | 8086 at 8 MHz with 512K; the 16K BIOS (V1); the MC146818 clock with its battery-backed NVR (the BIOS's settings, a 64K RAM disk as standard so GEM's start-up files find their C: drive); the 8259, 8253, 8237 and uPD765 shared with the IBM PC |
| Video | The AMS40041: CGA's text and graphics modes, and 640 x 200 in 16 colours from four planes (plane write mask, read select, border) |
| Keyboard and mouse | The Amstrad keyboard's codes, the joystick socket on the keyboard (Fire 77h-78h, directions 79h-7Ch) and the mouse buttons (7Dh, 7Eh); the mouse's counters at 78h and 7Ah |
| Discs | Two 360K drives (`.IMG`); a hard disk (the HD10 or HD20 geometry, set up with FDISK and FORMAT C:/S) from Menu → Hard disk |
| Tested | MS-DOS 3.2 (Amstrad's and Microsoft's), DOS Plus 1.2, GEM (the desktop, Calculator and the mouse) from Amstrad's discs, booting from a 20 MB hard disk |

Hardware details follow MAME's BSD-licensed pc1512 and ams40041 drivers, read for reference; the code is new. ROM: `pc1512.rom` = 40044 and 40043 interleaved (16K) + the 40045 character ROM (8K), included with Amstrad's permission. Not yet: the 640K upgrade, the 8087, the serial and printer ports.

## Amstrad PC1640

| Feature | Status |
|---|---|
| Hardware | 8086 at 8 MHz with 640K; the 16K BIOS (V3.1, 1988); the same clock, NVR, keyboard, mouse, joystick and discs as the PC1512 |
| Video | The IGA, Paradise's EGA chip, with its own BIOS at C0000h: EGA text and graphics in 640 x 350 from 64 colours, and the 200-line CGA-style modes; the switch settings read through 3C2h (an enhanced colour display) |
| Option bits | The OPT bit and SW6-SW7 at 37Ah, which the BIOS uses to find its option switches |
| Tested | MS-DOS 3.2 and GEM (the startup and desktop discs, in EGA colour) from Amstrad's PC1640 discs (47001-47004) |

The IGA is the 486 PC's VGA in an EGA mode. Hardware details follow MAME's BSD-licensed pc1512 and pc1640_iga drivers, read for reference. ROM: `pc1640.rom` = 40044 and 40043 (the 88xx revision) interleaved (16K) + the IGA's 40100 BIOS (32K, © Paradise Systems and Amstrad). Not yet: the Hercules and CGA monitor switch settings, the 8087.

## Amstrad PCW8256, PCW8512 and PCW9512

| Feature | Status |
|---|---|
| Hardware | Z80 at about 3.4 MHz; 256K (8256) or 512K (8512, 9512) in 16K banks, in either paging mode; the 300 Hz timer; the beeper |
| Video | 720 x 256 in green, each line found through the roller RAM, with scrolling, reverse video and the screen blanking |
| Keyboard | The keyboard's state at 3FF0h-3FFFh of bank 3, sent every 10 ms with its ticker and the summary bytes games use; a Kempston joystick (port 9Fh) |
| Discs | The uPD765 with its interrupt on INT or NMI, terminal count, and seeks and sector searches that take time; drive A 180K, and on the 8512 drive B (720K, 80 tracks, reading 180K discs by double-stepping); on the 9512 a 720K drive A, whose drives only report ready while the motor turns; `.DSK`, `.TD0` and `.IMD` images |
| Start-up | No ROM: the loader the printer controller feeds the Z80 (track 0 sector 1 to F000h, checked, run from F010h) is done by the emulator; the 9512's wants a start-up sector that adds up to 01h, so it starts 9512 discs |
| Printers | The 8256/8512's 9-pin printer run by its controller's own program (40026); the 9512's daisywheel followed at the level of its controller's commands (carriage, paper, which petal and how hard), with the standard wheel's characters; its PAR port to the printer as well |
| Tested | CP/M Plus 1.5 (its start-up script, DIR, PIP to M:, Mallard BASIC 1.29, `PIP LST:` to the 9-pin printer), on the 9512 CP/M Plus 2.15 (`PIP LST:` to the daisywheel, every ASCII character) and LocoScript 4.11's Disc Management, LocoScript 1 (Disc Management, creating and editing a document), LocoScript 2 with its second disc in drive B, PAW, and 180K and CPC-format discs read from drive B |

Hardware details follow MAME's BSD-licensed pcw driver, John Elliott's PCW hardware notes and his keyboard map, read for reference; the code is new. Not yet: the 9512's automatic sheet feeder (a start-up script that turns it on, `DAISY ... SF`, leaves printing waiting: `DAISY C` sets continuous paper), the serial and parallel interfaces.

## Camputers Lynx 48K, 96K and 128K

| Feature | Status |
|---|---|
| Hardware | Z80 at 4 MHz (6 MHz on the 128K); the banked RAM that writes go to several banks of at once; the 6845, its VSYNC the interrupt; the 6-bit DAC; ESC (BREAK) on the interrupt line |
| Video | 256 x 248 in eight colours from the red, blue and green planes (and the alternate green), 512 x 248 on the 128K |
| Tapes | `.TAP` (Pale and Jynx) turned back into the tape signal at the 48K's or the 128K's speed; LOAD or MLOAD typed for you |
| Discs | The 96K and 128K: the FD1793 and the disc ROM (XROM, then EXT DIR, EXT LOAD or EXT BOOT); `.LDF` images of 200K or 800K |
| Tested | BASIC on all three; Sketch Pad from tape; Lynx DOS 1.0 listing a disc on the 96K; CP/M 2.2 on the 128K (DIR) |

Hardware details follow MAME's BSD-licensed camplynx driver and its tape and disc formats, read for reference; the code is new. ROM: `lynx.rom` = the 48K pair (lynx48-1, lynx48-2), the 96K's three (9646, 9645, 9644 padded), the 128K's three, and the disc ROM; Camputers no longer trades, so it is in personal builds only. Not yet: the printer, joysticks, writing tapes.

## MITS Altair 8800 and IMSAI 8080

| Feature | Status |
|---|---|
| Hardware | An 8080 at 2 MHz (core/i8080.cpp: every opcode, undocumented ones included, passing TST8080, 8080PRE, CPUTEST and the full 8080 exerciser) with 64K of RAM |
| Front panel | Drawn above the terminal with its lights (address, data, status; the IMSAI's programmed output lights at port FFh) and switches: the 16 address switches (the top 8 are the sense switches, port FFh), RUN, STOP, SINGLE STEP, EXAMINE (NEXT), DEPOSIT (NEXT) and RESET. On the keyboard, "Classic" is the front panel's switches and "Large" the terminal's keys |
| Terminal | An 80 x 24 terminal on the 88-2SIO's first port (10h-11h) and the 88-SIO's (00h-01h): the ADM-3A's control codes, VT52's and the common VT100 ones. The 2SIO's second port (12h-13h) is the WiFi modem, or with that off a printer |
| Discs | The 88-DCDD controller (08h-0Ah) with four drives (two in the menus): SIMH-style .DSK images of 8-inch discs (77 tracks of 32 sectors of 137 bytes) and minidisks (35 of 16), read and written. A disc boot loader of our own at FF00h does what MITS's did; opening a disc starts it. New Blank Disk makes a formatted disc, or our own CP/M 2.2 system disc |
| North Star discs | North Star's controller at E800h, as on the Sol-20 (below): .NSI discs, booted from it when opened. North Star DOS uses the terminal through the boot PROM; CP/M discs set up for the Horizon use a Horizon-style serial port at 02h-03h, also on the terminal |
| Programs | Intel HEX (.hex, .ihx) loaded where it says and started; binaries (.bin) loaded at 0000h and started |
| Tapes | MITS tapes (.TAP: the 4K and 8K BASIC tapes and their kind) load straight in, past the bootstrap and checksum loader, and start; any tape also sits in the 88-ACR cassette interface (ports 06h-07h) for programs that read it, and what's written there is saved as a tape |
| Interrupts | The 2SIO's receive interrupts (and the 88-SIO's) as RST 7 |
| Display cards | Processor Technology's VDM-1 (an option in the settings: 64 x 16 from CC00h, inverse in bit 7, the first row from port FEh) and Cromemco's Dazzler (ports 0Eh-0Fh: 32 x 32 or 64 x 64 in colour or grey, X4's 64 x 64 and 128 x 128; its frame status), each shown in place of the terminal; Kaleidoscope runs |
| Tested | Burcon CP/M 2.2 (DIR, STAT, PIP copying a file, MBASIC), CP/M 3, Altair Disk Extended BASIC, Altair minidisk BASIC, 4K BASIC 3.2 from its tape; North Star DOS 5.2S, 5.1DQ and 5.0 (LI, BASIC, a program SAVEd and loaded back); North Star CP/M 2.2 for the Horizon (32K and 56K, DIR, PIP) and Lifeboat's 48K CP/M 2.21A; Cromemco's Kaleidoscope on the Dazzler; a program toggled in on the IMSAI's switches |

The 88-DCDD's and the North Star controllers' behaviour follows SIMH's AltairZ80 (MIT-style licence), read for reference; the code is new. The terminal and panel fonts are drawn from Bedstead (CC0). No ROMs are needed. The Dazzler's D+7A joystick board (ports 18h-1Ch) takes the first joystick when the joystick is set to "Analogue joystick". Not yet: the teletype's paper tape reader (paper tapes load straight in instead).

## Processor Technology Sol-20

| Feature | Status |
|---|---|
| Hardware | The 8080 at 2.045 MHz, 48K of RAM, the 2K personality module at C000h (SOLOS, or DPMON as the second model; also seen at 0000h until the first jump into it), 1K of system RAM |
| Video | 64 x 16 characters from CC00h through the 6574 character ROM, 7 x 9 in a 9 x 13 cell (descenders dropped as on the real board), the blinking cursor in bit 7, the scroll register (port FEh) |
| Keyboard | ASCII and the Sol's own keys (MODE SELECT, CLEAR, HOME CURSOR, the cursor keys), UPPER CASE lock; the d-pad sends 8, 2, 4 and 6 for the games |
| Tapes | Solace's .SVT tapes (the C, H and D lines, and F lines naming ENT files when the tape comes in a ZIP with them) turned into the bytes the tape UART receives; fast loading by default. Opening a tape types XE, so the first program loads and runs. What SOLOS SAVEs is kept and saved as an .SVT |
| Programs | ENT files (EN or ENTER, then the bytes; started at their EX address, else where they load) and Intel HEX, both started with SOLOS's EX |
| Discs | North Star's floppy controller at E800h with two drives in the menus (four on the card), read and written as .NSI images: the single-density MDS-A for 89,600-byte discs, the double-density MDS-AD for 179,200-byte (and double-sided 358,400-byte) ones, chosen by the disc in drive 1. Opening a disc types EX E800 to boot it. The boot PROMs are our own; they also point North Star DOS's console at SOLOS, so a DOS disc set up for any machine (most surviving ones are the Horizon's) works. CP/M discs set up for the Horizon use its first serial port (02h-03h): here that's the Sol's keyboard and a terminal (the ADM-3A's codes) drawn on the Sol's screen. CP/M must fit below the Sol's monitor at C000h: 48K or smaller |
| Helios discs | Processor Technology's Helios II (ports F0h-F7h: the DMA controller and two PerSci 8-inch drives) running PTDOS: Solace's .SVH images, read and written, and Catweasel captures (.RAW) decoded as they load (and saved as .SVH). Opening a PTDOS system disc loads track 0's boot block at 0000h, as the Helios's bootstrap does, and types EX 4. A Helios disc and a North Star disc can share the two drives |
| Serial | The serial port (F8h-F9h) is the WiFi modem |
| Sound | The speaker on the 8080's interrupt enable line, as the Sol's music software uses it |
| Tested | SOLOS (DU), and the games Trap, Shooting Stars (Galaxy) and Chase from ENT files; Trap from a tape with XE; a ZIP of a Proteus tape and its ENT files (Asteroid first); a program SAVEd and loaded back; North Star DOS 5.2S, 5.1DQ and 5.0 (LI, BASIC, CR and TY, a program SAVEd to disc and loaded back); North Star CP/M 2.2 32K and Lifeboat CP/M 2.21A 48K (DIR); PTDOS 1.5 from a Catweasel capture of a Proteus disc (FILES, COPY to a new file checked byte for byte, the disc saved as .SVH and booted again) |

Hardware details follow MAME's BSD-licensed ptcsol driver and its sol_cas tape format, SIMH's North Star controllers (s100_mdsa, s100_mdsad; MIT-style licence), and Jim Battle's Virtual Helios utilities (the .SVH and .RAW formats and the controller's behaviour), read for reference; the code is new. ROM: `sol20.rom` = SOLOS, DPMON, the 6574 and the 6575 (2K each); Processor Technology no longer trades, so it is in personal builds only. Not yet: the parallel port (Kilobyte has no printers yet), a blank Helios disc to FORMAT, the Helios's interrupts (PTDOS polls).

## Torch Triple X

| Feature | Status |
|---|---|
| Hardware | The 68010 at 8 MHz, 2 MB of RAM, the 68451 memory manager (32 segments, write protection, bus errors that restart), the 68450 DMA controller, the 5380 SCSI chip, the 8530 serial chip and the LANCE |
| Service processor | The HD6303 at 1 MHz running Torch's own Caretaker 1.3 ROM: its self-tests, starting the 68010, the screen, keyboard, mouse, beeper, clock and power switch, and the messages the two leave each other in video memory |
| Video | 720 x 256 in four colours, 360 in sixteen or 1440 in two, with the palette the software sets |
| Keyboard and mouse | The whole keyboard. On a PC keyboard: F11 is HELP, F12 or Alt the diamond key. The mouse plugs into the keyboard, as on the real machine |
| Hard disc | Torch's Manta board, unit 0: an image (.IMG) of any size, read from its file as it's needed and changed in place, so a 1 GB disc doesn't fill the memory. On Android an image that isn't in a folder Kilobyte can write to (or an IMG.GZ) is first copied to KilobyteDuo/TripleX |
| Floppy discs | Unit 2: 720K images (.IMG), read and written, and key discs (.IMD) with their 128-byte last track |
| Key disc and serial number | A Triple X keeps its serial number in the clock's battery-backed memory, and asks for its key disc when it's missing. Putting a key disc in sets it; a ROM file with the number after it (four bytes) needs no key disc. The settings are kept between runs |
| Clock | Set from the device, but in the last year before 2000 with the same days of the week, as Torch's Unix doesn't know later ones |
| Ethernet | On the virtual network the 486 PC uses. In a Shell: su, then /etc/ifconfig la0 10.0.2.15 and /etc/route add default 10.0.2.2 1. The driver is switched on in the settings memory when the serial number is set |
| Serial | /dev/tty0 is the WiFi modem |
| Switching off | su, then /etc/powerdown: the screen goes black when Unix has finished, and any key switches it on again. Just closing it makes Unix check its discs next time |
| Tested | Uniplus+ System V.2 with OpenTop: the disc check, the desktop, Shells, ls, ps, df, sort, the C compiler (a loop of compiling and running programs), man, the games; a floppy made with mkfs, mounted, filled, compared and checked; ping and telnet; tty0 in and out; saved states; powering down, and starting again with the discs clean |

Hardware details follow MAME's triplex driver (BSD-3-Clause) and Kokoboi and Crashedfiesta's Torch Triple X emulator, read for reference; the code is new. ROM: `triplex.rom` = Caretaker 1.3 (16K), then optionally the serial number; in personal builds only. Not yet: the second serial port, the keyboard's own processor (its codes are sent straight to the service processor), the 1 MHz bus.

## Commodore 900

| Feature | Status |
|---|---|
| Hardware | The Z8001 at 6 MHz, the Z8010 memory manager (64 segments, lengths, protection, stack warnings and traps), 1 MB of RAM, both Z8036s, the Z8030, the boot ROM and its self-tests |
| Models | With the graphics board (1024 x 800 and a mouse) or the text board (80 x 25, with its two extra Z8030s) |
| Keyboard and mouse | The whole keyboard. On a PC keyboard: F11 is HELP, F12 the first of its spare function keys. The mouse is on the graphics board, as on the real machine, with its three buttons |
| Hard disc | One, an image (.IMG, .BIN or .HDD) of up to 150 MB; the usual one is 21,307,392 bytes. The controller is emulated at its command blocks in memory |
| Floppy discs | Two drives of 1.2 MB images (1,224,704 bytes, or less with the empty end left out), read and written. The first is the one the ROM starts from: /dev/fd1 in Coherent; the second is /dev/fd0 |
| Printer | The parallel port: /dev/lp |
| Serial | /dev/tty51 is the WiFi modem |
| Sound | The speaker (Coherent never uses it) |
| Clock | The clock chip follows the device; Coherent doesn't read it, and carries on from the time on its disc |
| Tested | OpenCoherent 0.9.2 (Michal Pleban's continuation of Commodore's sources) from a hard disc: the graphical login and desktop with its Shell, Files, Editor and Maze, the text console, ps, df, sort, the C compiler; a floppy made with mkfs, mounted, filled, compared and checked; printing; tty51 both ways; saved states. Commodore's own Coherent 0.7.3 of June 1985 from its floppies, on both displays |

Hardware details follow kdedon's C900_MiSTer documents and Michal Pleban's commodore-900-emulator (MIT), read for reference; the code is new. ROM and system: the boot ROM is the one OpenCoherent builds from its published source, and both it and the system disc come with Kilobyte under the BSD licence (Hard disc → Make a new 20 MB disc with OpenCoherent). `c900.rom` = the two boot ROMs interleaved (32K), then optionally the text board's 4K character ROM (without it, a public domain font is used). Switch off with sync, then reboot, so that the disc is left tidy. Not yet: the IEEE-488 port, a second hard disc, the floppy controller's own timing and the wait states of the display boards.

## Olivetti M20

| Feature | Status |
|---|---|
| Hardware | The Z8001 at 4 MHz, segmented, with its system and normal modes, traps and vectored interrupts; the mapping PROM that keeps programs, data and stacks apart; the 8259, 8253, 8255 and both 8251s; the boot ROM and its self-tests |
| Models | Black and white, four colours or eight colours, each with 512K; and 128K, as first sold |
| Video | 512 x 256, drawn dot by dot, with the four-colour board's palette |
| Keyboard | The British keyboard. On a PC keyboard: Alt is COMMAND, F1 S1, F2 or Backspace S2, Escape CTRL+[, Tab CTRL+I, F12 CTRL+RESET (which starts the system again). The d-pad presses the pad's 8, 2, 4 and 6 |
| Discs | Two drives of .IMG images: 320K (286,720 bytes, or 284,672 without the first track's padding), 160K one-sided and 640K 80-track, read, written and formatted. The first track is single density, as on the real discs. New discs come formatted for CP/M-8000 |
| Hard disc | Olivetti's controller (a WD1000) with one disc: an .HDD file of 180 cylinders, 6 heads and 33 sectors of 256 bytes. It's drive C in CP/M-8000, and a new one is ready for it |
| Printer | The parallel port. In CP/M-8000, STAT LST:=LPT: first |
| Serial | The serial port is the WiFi modem (TTY: in CP/M-8000) |
| Processor checks | All 2,274 programs recorded on a real Z8001 give the same registers, memory, flags and bus cycles, with the same clock count in the 197 that were timed; 58,000 arithmetic cases and 83 published instruction timings agree as well (tests/z8001test) |
| Tested | CP/M-8000 1.1 from its floppies: DIR, STAT, PIP, FORMAT, COPY (starting from the copy), printing, the serial console, a hard disc filled with the whole system, and the Wumpus game compiled and linked from its C source there and played; colour; saved states |

Hardware details follow MAME's m20 driver (Christian Groessler, BSD-3-Clause) and kdedon's M20_MiSTer documents, read for reference; the code is new. ROM: `m20.rom`, 8K, or 16K with a monitor in its second half; in personal builds only. CP/M-8000 loses what's typed while it's starting or going back to its prompt after an error: that's its own. Not yet: PCOS (there was no system disc here to try), the 8086 board that runs MS-DOS and CP/M-86, the IEEE-488 and second serial boards, and the wait states while the picture is drawn (the real one is a few per cent slower).

## Exidy Sorcerer

| Feature | Status |
|---|---|
| Hardware | The Z80 at 2.106 MHz, 48K of RAM, the 4K Standard Monitor at E000h (also seen at 0000h from a reset until it runs in its place), a ROM PAC at C000h |
| Models | With the Standard BASIC, Word Processor or Z80 Development ROM PAC, or without one (the monitor). Another ROM PAC can be opened as a .ROM file of up to 8K |
| Video | 64 x 30 characters from F080h, 8 x 8 dots: 128 from the character ROM and 128 the program draws itself (FC00h) |
| Keyboard | The whole keyboard with its numeric pad and GRAPHIC key. SHIFT LOCK shifts only the letters, and starts down because BASIC and the monitor want capitals. On a PC keyboard: Alt or F1 is GRAPHIC, F2 REPEAT, F3 LINE FEED, F4 STOP, Escape ESC (SEL), Home CLEAR, F12 RESET; Backspace is SHIFT+RUB, which deletes in BASIC, the monitor and CP/M. The d-pad presses the pad's 8, 2, 4 and 6 |
| Tapes | .TAPE files, the bytes the UART receives; both recorders' motors, 300 and 1200 baud, fast loading by default. Opening a BASIC tape types CLOAD and RUN; any other goes to the monitor's LOG. What's saved is kept as a .TAPE |
| Programs | .SNP snapshots, and .BIN programs (BASIC ones need the BASIC ROM PAC) |
| Discs | The Micropolis controller at BE00h and its boot ROM at BC00h, with four drives of 332,640-byte .DSK images (77 tracks of 16 sectors of 270 bytes), read and written. Opening a disc starts the monitor and types GO BC00; the controller takes the RAM from BC00h, so it's only there after a start or RESET with a disc in. New discs come formatted for CP/M, or with our own CP/M 2.2 system on |
| Printer and sound | The parallel port: a printer (SET O=L, or SET O=P for plain output), or the speaker that games drive through it |
| Serial | The UART's RS-232 side (port FEh, bit 7; SET O=S) is the WiFi modem |
| Tested | BASIC (a program CSAVEd and loaded back), the Word Processor and Development PACs starting, the monitor (DU, SET), the game DStar from tape; Exidy CP/M 1.42 (DIR, STAT, SAVE to another disc with the checksums checked), Chomp, Galx and DStar from disc |

Hardware details follow MAME's sorcerer driver (Kevin Thacker, Robbbert) and Fruit-bat's pico-sorcerer-2 for the disc controller, read for reference; the code is new. ROM: `sorcerer.rom` = the monitor (4K), characters (1K), disc boot ROM (256 bytes, padded to 1K), then Standard BASIC, the Word Processor and the Development PAC (8K each); in personal builds only. Not yet: the S-100 expansion unit, the video/disc unit and the Dreamdisk controller.

## Grundy NewBrain

| Feature | Status |
|---|---|
| Hardware | Z80 at 4 MHz with 32K; the three system ROMs (Issue 3, v1.91), seen only one at a time until the power-up circuit lets go; the 50 Hz clock interrupt |
| COP420 | Its own processor, emulated (core/cop420.h): it scans the keyboard, drives the 16-character display and talks to the Z80 over its microbus with timed handshakes |
| Video | The TV picture as the video circuit reads it from RAM: 40 or 80 columns of 8 x 10 or 8 x 8 characters, reverse video, graphics lines; the vacuum fluorescent display drawn above it as 16 fourteen-segment digits |
| NewBrain A | The fourth model: no TV output, so the 16-character display (a window on the line the cursor is on) fills the screen |
| Datapack and MicroPage | The fifth and sixth models, after the Despsoft NewBrain emulator's mapping: four sockets behind port 80h (bits 1-2 socket 0-2, bit 3 socket 3, 8K of RAM; bit 7 set an 8K chip at 8000h, clear a 16K chip with its second half at 6000h), socket 0 found by the ROM's start-up check at 8000h. MicroPage: its menu, HiSoft Devpac 3.2 (GENT runs), Typing Master, the terminal. Datapack: GFG's loader with Directory II and Chess 2; its devices work (device 13, the RAM, keeps data as the PI box's device 20 does) and OPEN#1,10 then LOAD#1 loads its menu program, which does not yet find the pack's catalogue |
| PI box | The seventh model, from the NBUG PI box documentation: one EPROM socket (8K or 16K) and 8K of battery-backed RAM paged by the status register at ports 204-207 (D1-D0 00 EPROM, 11 RAM; D7 16K mode over 6000h-9FFFh); its PIO, CTC and ACIA answer as idle. The PI box EPROM's devices install themselves; device 20 (serial memory) keeps data in the RAM |
| Discs | The third model: the EIM plus the disc controller, with its own Z80 (d417) and a uPD765 it polls, reaching the computer's memory through a window and the EIM's page registers, and d413 in page 8, which adds CP/M 2.2 to the paged system's menu and the disc drivers (devices 12-15) to BASIC. Two drives; TeleDisk (.td0), ImageDisk (.imd) and DSK images. Opening a disc picks this model and boots CP/M |
| Expansion Interface Module | The second model: the EIM's 64K of RAM and its three ROMs, paged in 8K pages by its page registers, which start the paged system's menu (choose BASIC with NEW LINE, then about 10K more free); its CTC driving the two tones (an 800 or 308 kHz clock) and the DAC, mixed as the EIM does; the ADC answers at once with nothing on its inputs; the ACIA and the printer port are there but go nowhere |
| Tapes | Tape files (the blocks as the COP writes them: `.bas`, `.dat`), or a ZIP of a tape's files with its `_dir.txt`, turned back into the tape signal (a lead-in; FSK bits, two short cycles for a 1 and one long for a 0; a start and stop bit per byte), played while the COP runs the motor; opening one types LOAD, then RUN, then NEW LINE after each later file |
| Tested | NewBrain BASIC (PRINT, a FOR loop), the keyboard with SHIFT, the display showing the line being typed; SAVE and LOAD of its own program, and SAVEd files kept in the tape image (a ZIP like the ones it loads); all three versions of Cross Chase from tape, on both models; with the EIM, the paged system's menu, BASIC with 40,855 bytes free, tones from the CTC, save states; NewBrain CP/M 2.2 from the 200K, 400K and 800K system discs (DIR, STAT, STAT DSK:), EXIT back to the menu, BASIC SAVE and LOAD to disc, save states in CP/M |

The only dump of the COP420's ROM (MAME's, marked bad) has a wrong bit in its command table; the emulator puts it right as the ROM loads (command A to 2C6h), without which the display never shows anything. Hardware details follow MAME's BSD-licensed newbrain driver and cop400 core, read for reference; the code is new. ROM: `newbrain.rom` = aben191, cdi3, ef iss 1, the character ROM, the COP's, then the EIM's e415-3, e416-3 and e417-2, then the disc controller's d413-2 and d417-2, then the Datapack's (DP3, Directory II, Chess 2) and the MicroPage's (Devpac 3, Typist, Microterm) sockets, 16K each, then the PI box's EPROM socket (PIBOX.ROM), 16K; Grundy no longer trades, so it is in personal builds only. Not yet: the EIM's serial and printer ports. (The NewBrain has no sound of its own; the EIM's tones are its sound.)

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
| Input | Joystick in port 2, mouse in port 1 (trackpad, stick or real mouse), the A500 keyboard. On a computer, a two-finger tap on a trackpad holds the right button until the next tap, so Workbench's menus stay open (Machine, Right Tap Holds Menus Open) |
| Hard disk | On the A500 and A500+, an add-on board with a driver of its own (no other ROM needed), configured and started from by Kickstart 1.3 and 2.04 like an A590: an HDF file, plain or with a Rigid Disk Block and its partitions. New ones (20, 50 or 100 MB) are in the old file system, which every Kickstart reads. Kickstart 1.3 has no Fast File System: a disk that uses it needs a copy of it in its Rigid Disk Block, as disks set up with the A590's own software have. Each Amiga remembers a disk of its own. It takes a little memory, so a few games may want it removed |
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

## Acorn System 3 and System 5

| Feature | Status |
|---|---|
| System 3 (1980) | A 6502 at 1 MHz, the INS8154, the 40 x 25 teletext VDU card (6845 and SAA5050: colours, graphics, double height, flashing), Acorn DOS |
| System 5 (1982) | A 6502A at 2 MHz, a 6522 in the INS8154's place, the 80 x 25 VDU card with its own character ROM, the 80-column Acorn DOS |
| Memory | 1K on the processor card, &2000-&BFFF and &C000-&DFFF. System BASIC and its floating point are in &C000-&DFFF at switch-on, as if loaded from disc: `GO C2B2` starts BASIC. Other programs can load over them |
| Discs | The 8271 card, two drives, `.SSD` of 40 or 80 tracks, read and write; FORM40 and FORM80 format them. Files run by name; a disc's `!BOOT` or only program starts when it's opened |
| Printer | On the Versatile Interface Board's 6522: CTRL-B turns it on, CTRL-C off |
| Keyboard | The ASCII keyboard with its strobe, repeat and CAPS LOCK (on at first); SPACE held during BREAK runs the disc's BOOT file |
| Tested | On both: CAT, INFO, System BASIC and FPRINT, SAVE and LOAD, FORM40 and its verify, printing, BREAK, saved states; teletext and 80-column programs |

System BASIC is the Atom's ancestor: PRINT needs `'` for a new line, and programs finish with END. Hardware details follow MAME's BSD-licensed acrnsys driver and Acorn bus cards, read for reference; the code is new. Not yet: Econet, the System 2 and 4, the 6809 processor card, cassettes.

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
| Winchester (Xi) | The ACT controller board: WD1010, 8K buffer, latch; 10 and 20 MB disks (raw `.HDD`, 4 heads, 16 x 512-byte sectors a track). The app makes one ready formatted (FORMAT A:/S puts MS-DOS on it); ACT's factory formatter (TES 004) runs on it too; the Xi boots from it |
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

## Research Machines 380Z, LINK 480Z and Nimbus

These three are new. With their real ROMs, the 380Z reaches COS 4.0B/M's prompt (B with no disc says "Disc not ready"), the 480Z reaches ROS 2.2B's menu (H lists the commands; B makes the MQ2 send the disc software over the serial link), and the Nimbus BIOS 1.32D starts, reads its configuration EEPROM through the 8031, sizes 960K and asks for an operating system, reading the floppy's boot sector by DMA. With discs, the 380Z boots CP/M 1.4B and 2.2C (reading, writing and saving back as .IMD), and the Nimbus boots MS-DOS 3.10 from the TOSEC Welcome Disk v3.00C (.FLP images are read too) to the Welcome menu and the A> prompt. The 480Z boots CP/M 2.2F through the MQ2 from all three 480Z discs (system, boot and Welcome), with the MQ2 telling single from double density on the disc the way the real drive does, and 40-track discs in 40-track drives (the IDC firmware steps in 45 and back to tell 40 from 80 tracks), so STAT, RML Extended BASIC 6.3B with its high-resolution graphics and the Welcome disc's menu and graphics demonstration all run.

| Computer | Status |
|---|---|
| 380Z | Z80 (with the wait states), 56K, COS 4.0 at E000h with its start-up map, the VDU-80 (80/40 x 24, underline, dim, reverse, hardware scroll, 128 redefinable characters), the ASCII keyboard latch, the speaker, the front panel's single-step NMI, an FD1771 with two drives (5.25- or 8-inch single density; `.IMD` saved back as IMD, or plain sector images). ROM: `rm380z.rom` = COS 4.0B (4K) + the F600h extension (1K) + the 1C00h ROM (512 bytes) + the character generator (2K) |
| LINK 480Z | Z80, 256K in four 16K windows, ROS 2.2 and BASIC on memory pages 0-2, text through the video ports, the HRG modes, the keyboard matrix interrupting through the CTC (with the 50 Hz repeat), a Z80 SIO, and the MQ2 dual drive on channel B: a second Z80 with its own CTC, SIO and FD1793, talking to the 480Z a character at a time. ROMs: `rm480z.rom` = the two 16K ROS ROMs + the 8K character generator; `rm480z-mq2.rom` = the MQ2's 8K IDC ROM |
| Nimbus PC-186 | 80186 with its timers, DMA and interrupt controller (cascade mode), 1 MB, the Fujitsu video chip as MAME has it (640/320 x 250), a WD2793 with two 720K drives by DMA, the keyboard's scan codes on SIO channel A, the 8031 peripheral controller (a new MCS-51 core) with the 93C06 EEPROM, the AY-3-8910, the 6522. ROMs: `nimbus.rom` = SYS1 (32K) + SYS2 (32K); `nimbus-hexec.rom` (4K); `nimbus-eeprom.bin` (32 bytes, optional) |

Hardware details follow MAME's BSD-licensed rm380z, rm480z, rm_mq2 and rmnimbus drivers, read for reference; the code is new. Not yet: cassettes, the 480Z's network (CHAIN), the Nimbus's SCSI hard disc, mouse and speech chip.

## Osborne 1, Osborne Executive and Kaypro II

The CP/M portables. The Osborne 1 (ROM 1.44) boots CP/M 2.2 from both the single-density (10 x 256) and the double-density (5 x 1024) discs of the TOSEC set into Osborne's HELP program; ESC gives the A> prompt. The Executive (ROM V1.2) runs its self-test, loads its font and boots CP/M 3 from its discs with the Osborne logo, and reads Osborne 1 discs in drive B. The Kaypro II (ROM 81-149C) boots "KAYPRO II 64k CP/M vers 2.2" to the A> prompt (`kpro-ii.td0` needs its damaged BDOS sector, track 0 sector 5, repaired; Kaypro '84 discs, which bank through port 14h, are for the later models). Discs are TeleDisk (`.TD0`), ImageDisk (`.IMD`) or plain images, saved back as `.IMD` with each track's density.

| Computer | Status |
|---|---|
| Osborne 1 | Z80 at 4 MHz, 64K, the ROM and peripheral bank at 0000h-3FFFh with the flip-flops that bring it back on interrupts and raise the NMI for the reset button, the 52-column window on the 128 x 32 screen (horizontal and vertical scroll, highlight bit, underline), the keyboard matrix through the address bus, the beeper gated by the video timing, the MB8877 with two drives (single and double density), the video PIA's vertical blank interrupt. ROM: `osborne1.rom` = the 4K boot ROM + the 2K character generator |
| Osborne Executive | Z80 at 4 MHz, 128K in two banks with the top 4K common, the 8K ROM with its "ROM RAM", the font RAM under the ROM, the 80 x 24 screen with highlight, underline, blink, the alternate font and inverse, the keyboard matrix through the port address, two 6821 PIAs (vertical blank, the FDC's interrupt), the MB8877, a Z80 SIO and a frame counter. ROM: `osbexec.rom` = the 8K V1.2 ROM |
| Kaypro II | Z80 at 2.5 MHz, 64K with the ROM and 4K video RAM switched in by the system PIO, the 80 x 24 green screen (blinking characters), the FD1793 waking the halted CPU with an NMI for each byte, the keyboard on SIO channel B (and its beep), two Z80 PIOs. ROM: `kayproii.rom` = the boot ROM in a 4K slot (81-149C is 2K) + the 81-146 character generator |

Hardware details follow MAME's BSD-licensed osborne1, osbexec and kaypro drivers, read for reference; the code is new. Not yet: the serial ports (but the Osborne 1's prints), the Osborne's IEEE-488 port, the Kaypro 4 and the '84 models.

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

## iMac G3

The slot-loading iMac of 1999 to 2001, in Blueberry, Grape, Tangerine, Lime, Strawberry or Graphite (the colour is the on-screen keyboard's; the computer inside is the same). A PowerPC 750 at 350 to 600 MHz (400 as it comes; or the first iMacs' 233, 266 and 333 MHz, for slower phones and tablets), 64 to 512 MB of RAM (128 as it comes), a hard disk and a CD-ROM drive.

It starts from OpenBIOS, a free Open Firmware, so it needs no Apple ROM. It does need an operating system: your own Mac OS 9 CD, as an image (.ISO, .TOAST, .CDR or .CUE).

1. Make a blank hard disk (2, 4 or 8 GB) from the disk menu.
2. Put the CD in the CD-ROM drive and restart. While the hard disk is blank, the iMac starts from the CD by itself.
3. In the CD's Utilities folder, open Drive Setup, select the drive that's not initialized, and choose Initialize.
4. Run Mac OS Install.
5. Turn Start from the CD off if it's on, and restart.

| Feature | Status |
|---|---|
| Processor: integer, floating point, memory management, exceptions | Yes, checked against QEMU on 1.7 million random instructions |
| Interrupts, timers, disk DMA, hard disk, CD-ROM, serial port, Ethernet | Yes: Linux 6.8 starts and passes its tests |
| Screen (up to 1920x1200), keyboard, mouse, clock | Yes |
| Saved states | Yes |
| Mac OS 9.2.1 | Installs from its CD, and starts from its hard disk to the desktop |
| USB | The controller, with nothing plugged in |
| Sound | Screamer chip: Mac OS's alert sounds, and QuickTime films with their sound. Volume control. CD audio. It has a sound input for recording, but nothing on it |
| Network | Built-in Ethernet, on the same private network with a router to the internet as the 486 PC's: Mac OS 9 sets itself up by DHCP (10.0.2.15) and Internet Explorer opens plain http pages. Today's https sites are beyond its browsers; AppleTalk has nobody to talk to |
| USB devices, 3D graphics card | Not yet |

An instruction becomes a ready-compiled step, one after another, and no machine code is made (core/ppcsteps.cpp), so it works the same on iPhones and iPads. OpenBIOS knows nothing of the sound chip, so the emulator adds it to the firmware's list of devices in memory as it starts (machines/imac/sound.cpp); the file is unmodified. ROMs: `openbios-ppc.elf` (OpenBIOS, GPL v2) and `imac-video.ndrv` (the screen's Mac OS driver, GPL v2).

## Pentium PC

A PC of 1997: a Pentium MMX at 233 MHz (or 75 to 200), 16 to 256 MB of RAM (64 MB as it comes), a Cirrus Logic GD5446 PCI graphics card with 4 MB, a 3dfx Voodoo Graphics card for 3D games, a Sound Blaster 16, bus-master IDE with a hard disk and a CD-ROM drive, an NE2000 network card, a floppy drive, a PS/2 mouse and a 104-key keyboard, on an Intel 440FX/PIIX3 board with SeaBIOS as its BIOS. It's a separate computer from the 486 PC (Computer → PC compatible), with its own hard disk and CD.

| Feature | Status |
|---|---|
| Processor | The Pentium's instructions, FPU and MMX. On 64-bit x86 and ARM processors they're translated to the device's own code as they run, which is many times faster than interpreting them. iPhones and iPads don't let apps do that, so there it's turned into chains of ready-made steps instead: slower than the device's own code, but around five times as fast as interpreting. A device that can't manage the chosen speed gets a slower processor, while the clock, the sound and the picture keep time |
| Speed and memory | In the computer's settings: 75, 90, 100, 120, 133, 150, 166, 200 or 233 MHz; 16, 32, 64, 128 or 256 MB. Changing either restarts the computer |
| Hard disk | A new one with FreeDOS (64 to 500 MB), or blank (2, 4 or 8 GB) to install an operating system on from a CD; a blank one takes up room only as it fills. Images (.IMG, .HDD, .VHD) are used in place |
| CD-ROM | ISO images and BIN/CUE sets with audio tracks. With no hard disk the PC starts from the CD; **Start from the CD** chooses it otherwise. An ISO opened while another kind of computer is on goes to the 486 PC, so choose the Pentium first |
| Floppy | 360K to 2.88 MB images. The BIOS tries the floppy first, then the hard disk, then the CD |
| Sound | Sound Blaster 16 with OPL3 FM music (BLASTER=A220 I5 D1 H5 T6). The MPU-401 answers, but nothing plays its MIDI |
| Joystick | The analogue game port, with one stick |
| Network, printer, modem | As on the 486 PC: NE2000 at 300h, IRQ 10; LPT1; the WiFi modem on COM1 |
| 3dfx Voodoo | The original 4 MB card. It takes over the picture while a game that uses it runs. It can be taken out in the settings; that restarts the computer |
| Tested | On a Linux PC only so far. FreeDOS; Doom; a Linux 6.8 kernel built for the Pentium MMX, with its hard disk, CD-ROM, network, Sound Blaster and memory protection tests; memtest86+; test programs for the PCI bus, bus-master IDE, sound and game port; saved states. The processor against recordings from real chips. Windows has not been installed on it, no 3dfx game has been run (only a test program that draws through the card), and it has not been tried on a phone or a Mac; the ARM version has run Linux and Doom under emulation |

The hardware is written from the chips' documented behaviour; ROMs: `seabios.bin` and `vgabios-cirrus.bin` (SeaBIOS, LGPL v3). Not yet: a MIDI synthesiser, USB, ACPI (power management is by APM), a second hard disk.

[Back to the README](../README.md)
