# Kilobyte: features in detail

The menu names here are the Android app's; on the desktop the same things are in the File and Machine menus, and on iPhones and iPads in the tab named after the computer.

With a PC or Mac keyboard, the BBC, Electron and Atom type the symbols printed on your keys (SHIFT+8 is * on a UK or US one). Machine, PC or Mac Keyboard changes to the symbols' places on the Acorn's own keyboard, which suits games played with : and /. F12 is BREAK.

## WiFi modem

Menu → WiFi modem: off unless switched on. Like the serial-to-WiFi boxes for real retro computers, the computer's serial port talks to a Hayes-style modem that connects over the internet (telnet BBSes and the like).

| Feature | Status |
|---|---|
| Commands | `ATDT host:port` (port 23 if left out), `ATDS n` / `ATD n` (phonebook entry), `A/` redial, `+++` (with a second's pause either side), `ATO`, `ATH`, `ATZ`, `ATE`, `ATV`, `ATQ`, `ATI` (help and the phonebook), `AT$T0/1` telnet negotiation off/on; other common commands are accepted |
| Telnet | Answers the server's option requests (lets it echo, suppresses go-ahead), passes 255 through doubled |
| Phonebook | In the menu: dial, add, remove; starts with a few well-known retro BBSes |
| Computers so far | C64 and C128 (a Swiftlink cartridge at $DE00 with NMI, when no other cartridge is in), Plus/4 (its built-in 6551), Apple II (a Super Serial Card in slot 2; the //c's own modem port), BBC Micro (RS423: the 6850 and serial ULA), Spectrum 128/+2/+2A/+3 (the RS232 port on the AY's I/O port, at the speed FORMAT "p" sets), QL (SER1/SER2: out through the ZX8302, in through the IPC's own firmware), MSX (an RS-232C cartridge with its ROM in slot 1 when no game is in: CALL COMTERM is a terminal), PC/XT and Tandy 1000 (a 16450 UART as COM2 at 2F8h, IRQ 3; the BIOS only finds it if the modem was on when the PC started), Atari ST (the MFP's USART: the modem port), Amiga (Paula's serial port), Macintosh (the modem port, SCC channel A), Apple IIGS (port 2, SCC channel B: DCD stays on so the firmware will send AT commands), Lisa (serial A), Torch Triple X (/dev/tty0, SCC channel A), Olivetti M20 (its RS-232 port, an 8251), Commodore 900 (/dev/tty51, SCC channel A), DEC Rainbow (the comm port, 7201 channel A), Archimedes (the 6551 serial port), Amstrad CPC (the Amstrad RS232C interface: its ROM as upper ROM 1, a Z80 DART and 8253; |TERMINAL is a terminal. Switch the modem on, then reset, so the ROM signs on), Atari 800XL (an 850 interface's R: device, done in the emulator with no 850 ROM: OPEN #1,13,0,"R:", XIO 40 for concurrent mode, XIO 38 for translation), Dragon 64 (its built-in 6551 at &FF04), Tandy CoCo 2 (a Deluxe RS-232 Pak, 6551 at &FF68, when no cartridge is in; its interrupt on CART/FIRQ), TRS-80 Model I and III (the RS-232-C interface: a UART at ports E8-EB), VIC-20 (a VIC-1011A on the user port, bit-banged by the KERNAL: OPEN 2,2,0,CHR$(8) is 1200 baud), TI-99/4A (the TI RS232 card with its DSR ROM at CRU >1300: OPEN #1:"RS232.BA=1200"), Spectrum 16K/48K/128K/+2 (the Interface 1's RS232 port, plugged in while the modem is on: FORMAT "b";9600: OPEN #4;"b"), Apricot (SIO channel A), Victor 9000 (7201 channel A: serial port A), LOBO MAX-80 (SIO channel A), Plexus P/20 (the second serial port, UART A channel A) |

The serial chips run at the baud rate the program sets; bytes wait for the receiver instead of being lost. Carrier detect follows the connection.

## Printer

The computers with a printer port have an Epson-compatible dot matrix printer on it (the FX-80 and the common ESC/P codes) with A4 paper: pica, elite, 15 cpi and condensed type, double width, bold, italic, underlining, super- and subscript, line spacing, form length, margins and tabs, and bit-image graphics at all the usual densities (8, 9 and 24 pins). Print as the computer would (`VDU2` on a BBC, `LPRINT` in most BASICs, `PRINT #8` on the CPC, `COPY CON PRN` or a program's Print in DOS). It also understands HP's PCL, what DeskJet and LaserJet drivers send (text, positioning, rules and raster graphics, as LocoScript 4's DeskJet 500 driver prints): it switches over by itself at the first PCL code.

**Tapes, disks and drives → Printer** (on the desktop: **File → Printer**) shows how many pages have been printed and offers:
- **Print**: through the device's own printing (Android's and iOS's print dialogs; on the desktop the PDF opens in your PDF viewer to print from there).
- **Save as PDF** and **Save as Text**: into the computer's folder, under `Printouts`. The text is what was printed without the printer codes, pages separated by form feeds.
- **Tear off**: start a new printout.

The printer is on:
- the parallel ports of the BBC Micro and Master, the Atom, the Acorn System 3 and 5, the Commodore 900 (`/dev/lp`), the Olivetti M20 (`STAT LST:=LPT:` in CP/M-8000), the Exidy Sorcerer (`BYE`, then `SET O=L` at the monitor), the Nimbus (with RM's PARALLEL.SYS, as on the Welcome disk: its LPT0 device, `PRINTER LPT0`), the Amstrad CPC, the Spectrum +2A and +3, the IBM PC, Tandy 1000, PC1512, PC1640, 486 PC and Pentium PC (LPT1), the MSX, the TRS-80 Model I and III, the Dragon (`PRINT #-2`), the Oric, the Atari ST, the Amiga, the Kaypro, the Electron's Plus 1 (`VDU2`), the Apricot PC and Xi (`PRN` in MS-DOS), the MAX-80 (`(P)` in LDOS, `PPRT` in CP/M 3), the Victor 9000 (the `PARALLEL` device in MS-DOS; `CLST` in AUTOEXEC.BAT says which port PRN is), the Lynx 96K and 128K (`LPRINT`, `LLIST`), the Archimedes and A3000 (`VDU2` in BASIC, `*FX5,1` picks the parallel port if the configuration says otherwise; the RISC OS printer drivers print there too) and the Sol-20 (`SET O=2` in SOLOS);
- the Atari 800XL's serial bus, as a printer on device P: (`LPRINT`, `LIST "P:"`, `OPEN #1,8,0,"P:"`);
- the Apple II's slot 1, on a printer card of Kilobyte's own (`PR#1`; what's printed shows on the screen too);
- the IEEE-488 bus of the PET and CBM as device 4, a printer on the bus beside the disk drive (`OPEN 4,4` and `PRINT#4`, `CMD 4`; secondary address 7 for lower case);
- the serial bus of the Commodore 64, 128, VIC-20, 16 and Plus/4 as device 4 (`OPEN 4,4` and `PRINT#4` or `CMD 4`), with the Commodore KERNAL (not the free Open ROMs); secondary address 7 prints in lower case;
- the ZX Printer on the Spectrum 16K, 48K, 128 and +2 and on the ZX81 (`LPRINT`, `LLIST` and `COPY`): its 32-column silver paper comes out as pictures of the lines, 256 dots wide, as the real printer made them;
- the serial printer ports of the Spectrum 128 and +2 (while the WiFi modem is off: `LPRINT`), the QL (SER2, and SER1 while the modem is off), the Rainbow, the Osborne Executive, the NewBrain (`OPEN#8,8` and `PRINT#8` or `LIST#8`, at any of its baud rates) and the Tandy Color Computer 2 (`PRINT #-2`, `LLIST`; its serial printer port at 600 baud, or another rate set with POKE 150);
- the PCW8256 and 8512's own 9-pin printer, with the printer controller's program (the 8041's 40026 ROM, included): the controller runs it and its needles and motors are followed dot by dot, so anything that prints on the real machine (CP/M, LocoScript) prints the same. The 9512's daisywheel prints what its BIOS sends it, character by character where the carriage puts them (both directions, bold by double striking), in the standard wheel's typeface; its PAR port goes to the printer too, and so does a Centronics add-on (CEN in CP/M's DEVICE).

## Saving to disk

Disks are written back to their files as they're used. On the C64, C128, VIC-20 and Plus/4, SAVE "NAME",8 now writes into the .D64 with the fast virtual drive, and with the real 1541 what the drive writes is decoded back into the .D64 (so OPEN/PRINT#, SCRATCH and the rest work too in that mode). Settings → New blank disk makes a ready-to-use disk for the C64/C128/VIC-20/Plus/4 (.D64), +3 and CPC (.DSK), BBC (.SSD), Atom, MSX, PC and Atari ST (formatted FAT), Atari 800 (DOS 2 .ATR), TI-99, and unformatted ones for the Apple II (INIT HELLO), IIGS, Mac, Amiga, Archimedes and Victor 9000 that their own software formats.

**CP/M on the BBC**: New Blank Disk → CP/M 2.2 system disc makes a disc of your own, fits the Z80 Second Processor and starts CP/M (BBC B, B+ and Master, with the 1770 disc interface). It's Digital Research's CP/M with ASM, DDT, DUMP, ED, LOAD, PIP, STAT, SUBMIT and XSUB, and our own BIOS (tools/cpm). Discs are laid out as Acorn's CP/M has them, so its discs can be swapped in; press CTRL-C after changing a disc. The cursor keys send WordStar's codes, LST: is the printer, and PUN: and RDR: are the serial port. Drive B is the BBC's drive 1: New Blank Disk there makes an empty CP/M data disc.

**CP/M on the CPC**: New Blank Disk → CP/M 2.2 system disc makes a system disc and starts it (on a 6128). The BIOS is the one in Amstrad's own disc ROM; the boot sector is ours, and the CCP, BDOS and tools are Digital Research's. 171K a disc, in Amstrad's system format. The CPC has a drive B now too (File → Drive B): SYSTEM and DATA format discs, for CP/M and for AMSDOS's |B.

**CP/M on the PCW**: New Blank Disk → CP/M 2.2 system disc, for the 8256 and 8512. Everything on it but Digital Research's CCP, BDOS and tools is ours: the boot sector, disc driver, keyboard and a 90 x 32 screen with a VT52's codes and the PCW's additions (TPA: 62K system). It reads and writes the PCW's 180K and 720K discs and the CPC's SYSTEM and DATA discs in either drive, and spare memory is drive M: (128K, or 384K on the 8512). LST: is the parallel port. SHIFT LOCK is capitals; EXTRA or ALT with a letter is CTRL; STOP is CTRL-C; EXIT is ESC.

**CP/M on the Spectrum +3**: New Blank Disk → CP/M 2.2 system disk, which switches to a +3. The BIOS shares its disk code with the PCW's; the screen is 51 x 24 with the same codes, so lines longer than 51 wrap, and DIR lists two files a line. Same disks (180K, 720K, the CPC's) in drives A and B; drive M: is 48K; LST: is the +3's printer port. CAPS LOCK is capitals; CAPS SHIFT and SYMBOL SHIFT with a letter are CTRL (or press both, let go, then the letter); EDIT is ESC, BREAK is CTRL-C, GRAPH is TAB. SYMBOL SHIFT with Y, U, F, G, D, S and A gives [ ] { } \ | ~.

**CP/M on the Altair and IMSAI**: New Blank Disk → CP/M 2.2 system disc: a 62K system with a BIOS of our own, 8080 instructions only, for the 88-2SIO and 88-DCDD. The disc's layout is the one other Altair CP/M 2.2 discs have, so files copy both ways with those. Up to four drives (A: to D:, two in the menus). LST: and PUN: are the 2SIO's second port: a printer, or the modem while that's on; RDR: is the modem. A write looks at the track under the head first, so changing a disc can't put it in the wrong place. (With the VDM-1 on, its screen hides the terminal, and takes memory at CC00h.)

**CP/M on the Kaypro II**: New Blank Disk → CP/M 2.2 system disc: a 63K system whose BIOS hands the work to the Kaypro's own ROM (so it needs `kayproii.rom`): its screen codes, its 191K discs and single density ones, the parallel printer as LST:, the serial port as PUN: and RDR:. The cursor keys are CTRL-E, X, S and D; the motors stop after a rest.

**CP/M on the Osborne 1**: New Blank Disk → CP/M 2.2 system disc: a 58K system on a double density disc, over the Osborne's own ROM (it needs `osborne1.rom`). It reads and writes 5 x 1K double density and 10 x 256 single density discs in either drive. Lines are 52 characters, so nothing is out of sight; the disc's WIDTH command (`WIDTH 80`, up to 128) makes them longer for programs that want it, and CTRL with the cursor keys moves the screen across. The cursor keys by themselves are CTRL-E, X, S and D. LST: is the serial port, which now has the printer on it.

**CP/M on the Exidy Sorcerer**: New Blank Disk → CP/M 2.2 system disc: a 46K system whose BIOS does its own screen, keyboard and discs (starting it takes the monitor and disc boot ROM in `sorcerer.rom`). The discs are Exidy CP/M's own format, so files copy both ways and programs run straight off its discs. The screen is 64 x 30 with a VT52's codes as well as the monitor's; 80h to BFh are the Sorcerer's graphics, and C0h to FFh (a program's to redefine) start as inverse capitals. Keys repeat; SHIFT with the number pad's 8, 2, 4 and 6 is CTRL-E, X, S and D; SHIFT with _ deletes. LST: is the parallel printer, PUN: and RDR: the serial port.

**The +3's second drive**: File → Drive B, for +3 BASIC's "b:" too.

**The BBC's second drive**: File → Drive 1 takes another disc (.SSD, .DSD, .ADF, .ADL, .IMD), read and written back like the first: drives 1 and 3 in the DFS, drive 1 in ADFS, B in CP/M, with the 1770 or the 8271. A real disc through a Greaseweazle is always drive 0.

## Saving to tape

SAVE to tape works on the Spectrum (the ROM's blocks go on the end of the .TAP or .TZX, or a new .TAP), CPC (the cassette signal is recorded into the .CDT, or a new one), C64/C128, VIC-20 and PET (recorded into the .TAP, or a new one), Plus/4 (.T64), BBC Micro and Electron (.UEF), MSX (.CAS: CSAVE, SAVE "CAS:"), Atari 800 (.CAS: CSAVE, SAVE "C:"), Oric (.TAP), Dragon and CoCo (.CAS, from the sound of the DAC), TRS-80 (.CAS), Atom (.TAP of kernel blocks) and ZX81 (each SAVE makes a .P81). The tape file that's in is updated as you save; with none in (or after Tape and disk → New blank tape), a new "Saved tape N" file is made in the computer's folder. As on a real recorder the tape is left at its end: rewind it to LOAD what you saved.

## Dragon and CoCo disks

Putting a disk in (.VDK or .DSK) plugs in the disk system: DragonDOS 1.0 on the Dragon (WD2797 at &FF40, DRQ on the cartridge FIRQ line, INTRQ on NMI), Disk BASIC 1.0 on the CoCo (WD1793 at &FF48, the CPU halted until each byte as on the real controller). Reading, writing and formatting (DSKINIT / DSKINI0) all work and go back into the image file. New blank disk makes an unformatted one to format.

## Electron Plus 1

The Electron has a Plus 1 fitted: its ROM in slot 12, the Centronics printer port (`VDU2`, see Printer) and the analogue joystick port. With the Analogue joystick type picked, the joystick is read by `ADVAL1` (left and right), `ADVAL2` (up and down) and `ADVAL0` (fire), as on the BBC.

## Lynx joysticks

The Lynx's joystick ports read the controller: `INP(&7A)` is joystick 1 (`INP(&7B)` joystick 2), with up, down, left, right and fire in bits 0, 1, 2, 3 and 5, low when pressed.

## Electron Plus 3

Putting an Electron disc in (.ADF/.ADL for ADFS, .SSD/.DSD for DFS) plugs in a Plus 3: a WD1770 at &FCC4 (its NMIs move the bytes), ADFS in ROM 4 and Acorn's 1770 DFS in ROM 5. Nothing is typed for you on the BBC, Electron or Atom when a disc or tape goes in: a BBC disc set to boot is started as SHIFT+BREAK does, and for anything else the computer waits at its prompt. *ADFS or *DISC picks the filing system; reading, writing and saving go back into the file. New blank disk makes formatted ADFS and DFS discs. The computer's options pick the Plus 3's ROMs: **Plus 3 ADFS** is Acorn's ADFS 1.00 or PRES's Advanced DFS (their ADFS) 1.13 or 1.15, and **Plus 3 DFS** is ACP's 1770 DFS 2.10 or their Advanced 1770 DFS 2.00 (with sideways RAM commands); changing one resets the Electron.

## TRS-80 disks

Putting a disk in (.DSK as JV1 or JV3) fits the disk system: on the Model I the Expansion Interface (FD1771 at 37EC, drive select at 37E0, its 40 Hz clock interrupt), on the Model III its own FD1793 (ports F0-F4, NMI on INTRQ, the WAIT line for the data port). The ROM boots the disk in drive 0 as on the real machine; reads and writes go back into the image. You'll need a DOS disk (TRSDOS, NEWDOS, LDOS...) of your own; New blank disk makes unformatted JV1 and JV3 images for its FORMAT.

## Oric Microdisc

Putting an Oric disk in (.DSK, MFM_DISK or ORICDISK) plugs in a Microdisc: a WD1793 at &310, its control port at &314 (drive, side, density, the EPROM and BASIC ROM switches) and its IRQ and DRQ lines at &314/&318. The Microdisc EPROM boots the disk as on the real machine, so Sedoric (or OricDOS) starts from it; SAVE, DEL and the rest write back into the image, raw MFM tracks included. New blank disk gives an empty Sedoric 4 system disk.

## Mac Plus SCSI hard disk

The Mac Plus has its NCR 5380 SCSI chip with a hard disk at ID 0 (Settings → Hard disk (SCSI), or open an .HDA image, or any image with Apple's partition map). The ROM finds it, loads its driver from the disk and mounts it; a disk with a System Folder starts up on its own, without the System floppy. Make a new 20, 40 or 80 MB disk from the menu: it comes partitioned with Apple's SCSI driver, and the Mac offers to initialise it the first time. Drag the System Folder across and it's a startup disk. Writes go back into the image file. BlueSCSI/RaSCSI .HDA images work as they are.

## Atari ST ACSI hard disk

The ST's DMA port has an ACSI hard disk at device 0 (Settings → Hard disk (ACSI), or open an .HD image). ACSI commands and ICD's extended commands both work, with the data moved by the DMA chip. The new **Atari 1040 STF (EmuTOS)** model runs EmuTOS, the free TOS, which uses the disk as drive C by itself: make a new 32, 128 or 256 MB disk (PC-style partition, FAT16) and it's ready to use. Atari's own TOS needs a hard disk driver on the disk (AHDI, HDDRIVER...), as on the real machine; images set up with one start up from the disk. Writes go back into the image file.

## Apple II hard disk (slot 7)

The ][ plus and //e have a ProDOS hard disk card in slot 7 (Settings → Hard disk (slot 7), or open an .HDV volume, or a .PO/.2MG bigger than 800K). ProDOS finds it as a block device, reads and writes go back into the file, and a volume with ProDOS on it starts up by itself, unless there's a floppy in the Disk II, which then goes first. New volumes (8, 16 or 32 MB) come empty and ready: start ProDOS from a floppy and they're /HARDDISKn.

## On-screen keyboards

Every keyboard is laid on one grid, so keys line up in columns the way they do on the real machine (rows that are shorter make up the difference in a gap or their widest key, not by stretching every key). Legends are sized to each key: one-character legends big, words in a condensed face at one size across the keyboard (narrowed rather than shrunk on the longest), shifted symbols on their own line above the main legend, or in the corner on the Sinclair machines. Every model has its own badge (Spectrum +2/+2A/+3, Pentagon, BBC Master, Apple ][ and //c, 520 ST/STFM, Macintosh 512Ke, Amiga 500 Plus/1200, MSX2, Lisa). tools/keyboard-preview renders all of them to PNGs on a desktop JVM. The Oric-1, TRS-80 Model I, Plus/4 (and C16), QL, Apple //e and Spectrum +2/+2A/+3 keyboards are laid out from photos of the real machines. On the touch keyboard, shift keys such as CAPS SHIFT and SYMBOL SHIFT **latch** when tapped (they apply to the next key), **lock** on a second tap and unlock on a third; tapping both gives the Spectrum's Extended mode.

## Typing and pasting text

**Type or paste text…** in the menu types into the computer, key by key, whatever you give it: it opens with the clipboard's text, so a BASIC listing copied from a web page goes straight in. Which key (and shift) makes each character comes from the machine's own keyboard layout, so it works on every computer; it types at full speed and pauses after each RETURN while BASIC takes the line in. Characters the keyboard hasn't got are left out (and counted). **Stop typing** in the menu cancels it.

## What's on the disk

**Tapes, disks and drives → What's on the disk…** lists the files on the disk in the drive; pick one and the command that loads and runs it is typed for you: LOAD"NAME",8,1 and RUN on the Commodores (DLOAD on a BASIC 4 PET), CHAIN or *RUN on the BBC and Electron (by the file's execution address), LOAD/RUN or *RUN on the Atom, RUN/BRUN/-NAME on the Apple II (DOS 3.3 and ProDOS), RUN" on the CPC and LOAD "NAME" on the +3, RUN" or BLOAD",R on the MSX, RUN" or LOAD"…":EXEC on the Dragon (RUN" or LOADM on the CoCo), OLD DSK1. and RUN on the TI-99, and RUN "D:…" for BASIC files on the Atari.

## PC turbo

**PC settings → Turbo** runs the 8088 at 8 or 10 MHz (the Tandy 1000 SX at its own 7.16 MHz, or 10) while the timer, sound and screen keep their real 4.77 MHz timing, like the turbo button on XT clones: business software, compilers and scrolling go faster without the clock running fast. Each model remembers its own setting. (A BASIC loop that takes 34 timer ticks at 4.77 MHz takes 20 at 8 MHz and 16 at 10.)

## BBC sideways ROMs

**BBC settings → Sideways ROMs** adds 8K or 16K ROM images (VIEW, Wordwise, a Toolkit...) to the free sockets, from 13 downwards on the Model B and 3 downwards on the Master. They stay fitted, and the BBC restarts so the OS finds them.

## BBC Winchester (hard disc)

**BBC settings → Winchester** fits Acorn's Winchester interface on the 1 MHz bus (&FC40) with a SASI hard disc behind it, like the 20 MB Winchester sold for the BBC. **Make a new 20, 40 or 60 MB Winchester** creates an empty, formatted ADFS disc in KilobyteDuo/BBC (or open an existing .DAT image). Type `*ADFS` to use it as drive 0: SAVE, LOAD, `*CDIR`, `*CAT`, `*FREE` and the rest work as normal. The Master uses the ADFS in MOS 3.20; on the Model B, ADFS 1.30 is fitted in socket 13 while a Winchester is attached. Changes are written back into the file as you go. It's the same interface Amcom's WFS file server drives, so a BBC with a Winchester can run WFS 6.34B as a sideways ROM.

## Econet (BBC Micro, Master, Archimedes, Atom)

**Settings → Econet** (BBC Micro, Master, Archimedes and Atom) fits an Econet module: the MC6854 ADLC at &FEA0 with its station number (1 by default), and the network ROM, Acorn's DNFS (NFS 3.60) on the Model B in socket 12 or ANFS 4.25 on the Master in socket 8. The app runs a **built-in file server** as station 254 that serves the folder KilobyteDuo/Econet, so the BBC can use a network straight away: type `*NET`, then `*I AM <any name>`, and `*CAT`, LOAD, SAVE, CHAIN, `*DIR`, `*CDIR`, `*DELETE`, `*RENAME`, `*ACCESS`, `*INFO`, `*EXEC`, OPENIN/OPENOUT with BGET#/BPUT#/PTR#/EXT#/EOF# and `*RUN` from the library all work. Files on the phone keep their load and execution addresses in .inf files beside them (the usual convention), so you can copy Acorn files in and out of the folder. Everyone who logs on shares the folder as `$`, and a `Library` folder in it is the library. Anyone can log on with any name; `*PASS <old> <new>` (`""` for none) sets a password, after which that name needs it (passwords are kept in a hidden .passwords file in the folder).

**SJ Research MDFS users:** if the folder holds an SJ MDFS user file, `$.%PASSWORDS`, the server works like an MDFS: only its users can log on, with their passwords; each logs on to their own directory (the URD in the file, or `$.<name>`), with their library and boot option; ordinary users can only change things inside their own directory, and only System-privileged users can read or change `%PASSWORDS`; `*PASS` changes the password in the file (unless it's locked). SJ's own Password File Editor (`SYSPROGS.editpass` from the MDFS system disc) runs on a BBC against it to add and edit users. **Econet → Copy a ZIP of Acorn files into the file server** unpacks a ZIP (such as the MDFS system disc archive from mdfs.net, or anything zipped on RISC OS) into the folder, keeping each file's load and execution addresses. The network is simulated byte by byte through the ADLC with the real four-way handshake, so programs that use Econet directly see a real network.

The **Archimedes** uses RISC OS 3.11's own Econet and NetFS modules (the ADLC at &33A0000 on FIQ bit 2, the station number in CMOS): type `*Net` and `*I am <name>`, or use the Net icon on the icon bar. The **Atom** has Acorn's Econet card (the ADLC at #B400, the station links at #B404, on IRQ) and takes the Atom/System NFS in its utility socket at #A000; that ROM isn't included, so add it as atom-nfs.rom in Atom settings → ROM files.

**Internet link (AUN):** Acorn Universal Networking carries Econet over UDP (port 32768), as RISC OS, BeebEm, b-em and the Pi Econet Bridge do. Turn it on in the Econet menu and list remote stations as "station host[:port]" lines; stations that send to this one are added automatically (their station number is the last part of their IP address). Frames for a remote station go out as AUN packets; packets that come in are delivered with the four-way handshake to this computer, or to the built-in file server for its port (&99), so other machines can use the phone's file server too.

**Amcom E-Net:** the network ROM can also be Amcom's E-Net client (6.14B for the Model B, 6.23M for the Master), which uses Amcom's own protocol on the Econet cable. Its file server runs too: **E-Net file server** starts a second BBC Micro in the background (station 254) with Amcom's WFS 6.34B and its own Winchester, on the same network. **E-Net server Winchester → Make a new…** lays out a disc as WFS does (the root catalogue, and the user table in a subdisc at sector 8) with user 00 as the manager and the password you choose; on the BBC, type `*NET`, give user number 00 and the password, and `*CAT`, SAVE, LOAD and CHAIN work. **Show the E-Net server's screen and keyboard** swaps to the server's console, which starts in `*REPORT`, the network monitor (each station's Load, Save, Run, Logon...). Users are 2-digit hex numbers with 4-character passwords and priorities 01-FF; a user sees areas whose priority isn't above their own.

## SJ Research MDFS file server

**Econet → SJ Research MDFS file server** runs the real thing: SJ Research's MDFS server box, emulated as hardware (a Z80 with 256K of banked RAM, a Z80 SIO running Econet in SDLC mode, a Z80 CTC, a clock chip, an MB8877A floppy controller and SJ's SCSI port), running SJ's own file server software from its system floppy, on the same Econet as the computer on the screen (BBC Micro, Master, Archimedes or Atom). It needs your copies of the MDFS 1.03 boot ROM (8K, from the MDFS64/MDFS128 archives) and the 800K MDFS system floppy image; the app keeps the ROM, and the floppy is written back as the server changes it. The box powers on with SJ's default settings (station 254), skips the 30-second wait for utility mode, loads the server from the floppy and is online after about 20 seconds; then `*NET` and `*I AM <user> <password>` (the MASTER disc has user SYST, password SYST). `*CAT`, `*EX`, `*INFO`, LOAD, SAVE and CHAIN work through SJ's software, with its own messages ("File Server Offline", "Drive read only"...). Its printer port (the server's system messages, such as "Block 0 corrupt") goes to a text file beside the floppy. **Hard disc:** **Hard disc (SCSI) → Make a new 20, 40 or 60 MB hard disc** puts a blank image next to the floppy, on SCSI ID 0 (drive E), and starts the box in utility mode to format it: F, E, Y, Y (another SCSI disc), interleave 1, space, then a disc name; B then boots the file server, which serves both discs (`*DIR :<name>`). **Utility mode** turns the box's key: SJ's own utility program comes up on its serial port, shown in a terminal (format, initialise, list and verify discs, set the station number, alter the configuration, clear the password file, SJ's monitor...); **Restart it as the file server** turns the key back. The clock chip's memory (SJ's settings, such as the station number) is kept in a file beside the floppy, so changes made in utility mode stay.

## Changing disks while a program runs

Opening a disk or tape starts the computer again with it. To give a running program the next disk it asks for, use Insert Disk or Tape (No Restart) in the File menu (RetroBeeb: Media; on Android, the disks part of the settings). It goes in the first drive, and what's written to it goes back into its file. A ZIP asks which of its disks to put in, and the rest are then in Swap Disk / Tape. Computers with a second drive have a menu for that one, which never restarts them.

## Real BBC discs through a Greaseweazle (RetroBeeb desktop)

RetroBeeb on a Mac, Linux, Haiku or Windows can use a real 5.25" or 3.5" drive through a Greaseweazle in place of drive 0's disc image: Media, Greaseweazle. Choose the drive (A or B on a PC cable, or a Shugart drive number) and whether it's an 80- or a 40-track drive, then Connect. RetroBeeb reads the first track to see what the disc is: Acorn DFS (FM, 10 sectors a track) or ADFS (MFM, 16 sectors a track), on one side or both. In an 80-track drive a 40-track disc is double-stepped by itself.

Each track is read from the disc the first time the BBC wants it, and the disc controller waits while it's read (an 8271 or a 1770). When the BBC writes, the whole track is written back to the disc a moment later and read back to check it. A write-protected disc stays read-only, and so do tracks that aren't a standard Acorn layout, such as copy-protected ones. As on a real drive, the disc is read again whenever the BBC comes back to it after the drive has stopped, so you can change discs as you would on a BBC (wait for the drive to stop first); "Disc Changed (Read It Again)" makes sure at once. Each time, RetroBeeb looks again at what kind of disc it is (DFS or ADFS, 40 or 80 tracks), and both sides are always there, so any BBC disc can follow any other. Disconnect writes anything waiting first. Discs can be formatted from the BBC as on a real drive: *FORM 40 or *FORM 80 with the 1770 DFS, FORM40 and FORM80 from the Welcome disc with the 8271, and the ADFS formatting programs. A blank disc can be connected to for that ("Not a BBC disc yet"). Formatting works on disc images too.

If the index pulse goes missing (the disc not quite home on the drive's hub, say), the drive is started again from the beginning, and formatting stops with an error if that doesn't bring it back. A ribbon cable the wrong way round at one end (the drive's light on all the time, whatever drive is chosen) is spotted and said so.

## Real Amiga disks through a Greaseweazle (Kilobyte desktop)

Kilobyte on a Mac, Linux, Haiku or Windows can use a real 3.5" drive through a Greaseweazle as the Amiga's DF0: or DF1: (File, Greaseweazle). An ordinary PC drive will do. Choose the drive as for the BBC (A or B on a PC cable, or a Shugart drive number), then Connect; an empty drive can be connected to.

The Amiga reads a disk's raw cells, so games that load themselves work too, and tracks in a game's own format are given to it as they are on the disk. AmigaDOS tracks are put together from up to five reads. What the Amiga writes goes on to the disk a moment later and is read back to check it. The other side and the next cylinder are read ahead. Changing the disk is noticed: at once with drives that signal it on pin 34, as PC ones do, and otherwise when the Amiga next reads from the drive (or choose Disc Changed). After the drive has stopped, a track is checked before anything read earlier is trusted or anything is written, so a write doesn't go to the wrong disk.

Copy the Disk to an .ADF File reads all of it into the Amiga folder in Documents, and says how many sectors couldn't be read. An .ADF can't hold copy-protected tracks. High density (1.76M) Amiga disks aren't read. Fast disk loading doesn't apply to a real drive.

## BBC Domesday (Master AIV) - first part: the LaserVision player's data (RetroBeeb desktop)

The Domesday system was a BBC Master with a 65C102 Turbo co-processor, Acorn's VFS ROM, a SCSI interface and a Philips VP415 LaserVision player. RetroBeeb has the player's SCSI side: Media, LaserDisc (Domesday), Insert Disc Side takes a disc side as a BeebSCSI LUN image (scsi0.dat, with its scsi0.dsc and scsi0.ucd beside it; the .ucd's user code tells the Domesday software which side is in). The player answers the F-codes VFS sends (searches, play, stop registers, the ?F, ?U, VP requests and so on, with the replies of the BBC Master AIV User Guide) and its disc reads as a read-only SCSI unit. Fit the VFS ROM (version 1.70, from the Domesday86 project) with Sideways ROMs, choose the Master 128 and the 65C102 second processor. While a disc is in, the Mac's mouse or trackpad is the trackball on the user port (AMX wiring, which VFS recognises). What the player was asked and answered goes in laserdisc.log beside the disc images (Show Log). The pictures from the disc (video, and the overlay of the BBC's graphics on them) come next.

## Nintendo Switch (RetroBeeb, homebrew)

RetroBeeb.nro is the desktop app for a Switch that runs homebrew, built with devkitPro's tools (the Switch workflow). It goes in sdmc:/switch/RetroBeeb/, which is also where its settings, ROMs and "BBC Micro" games folder are. In the hand it runs at 720p with the touch screen (swipe in from the right for the menu); in the dock at 1080p from the controller alone. + is the menu and - the keyboard: on the keys the d-pad moves, A presses, X is DELETE, Y SPACE, R RETURN and L SHIFT, and B gives the controller back to the game with the keyboard still showing. In the menu L and R change tabs and B goes back; the right stick scrolls. A USB keyboard and mouse work too. Files are chosen in the app's own browser, which starts from the SD card. desktop/switch/sdl-switch.patch puts right devkitPro's SDL 3.4 (touches, docking, the system keyboard's second use, the SD card's top folder). A download that fails says why (a Switch that has been flat can have the wrong date, which makes every website's certificate look out of date). How starting went is in start.log beside the .nro; a crash adds the place it was, as offsets for aarch64-none-elf-addr2line -fCe RetroBeeb.elf (the workflow's RetroBeeb-Switch-symbols). Not there: the Greaseweazle, and printing other than to PDF or text files. Tests on a desktop: KILOBYTE_PADUI=1 with KILOBYTE_PAD="frame:button[:frames],...".

## PlayStation Vita (RetroBeeb, homebrew)

RetroBeeb.vpk is the desktop app for a Vita that runs homebrew, built with vitasdk (the Vita workflow). Install it with VitaShell. It keeps its settings, ROMs, "BBC Micro" games folder and start.log in ux0:data/RetroBeeb/, and its file browser looks anywhere under ux0:data/ (it is installed as "safe" homebrew, which may see no more). START is the menu and SELECT the keyboard; the button that chooses is the Vita's own (circle on one set up for Japan). Every ten seconds start.log gets a line with the speed: how much of real speed, how long a frame of the computer takes to emulate (there are 20 ms), and how many pictures came late. The computer is emulated on a processor of its own while the last picture is drawn. SDL's own Vita support draws it. Not there: the Greaseweazle, and printing other than to PDF or text files.

## ROM files

Every computer's settings menu has **ROM files**: each ROM it uses, and whether it's your own file, built in, a free replacement, or missing. Pick one to use your own file instead (from a ROM set you own, e.g. C64 Forever / Amiga Forever copied from a PC), or to go back. A computer whose ROMs aren't there still starts, and says which files it needs. This is what lets a public build ship without copyrighted ROMs.

Free replacements so far: the C64's BASIC, KERNAL and character set can be the MEGA65 project's Open ROMs (C64 settings → ROMs → Use the free Open ROMs); they're also used automatically when the Commodore ROMs are missing. They load programs, disks (with the fast virtual drive) and tapes, but software that calls undocumented ROM routines may not work, and the real-1541 drive mode still needs a 1541 ROM.

[Back to the README](../README.md)
