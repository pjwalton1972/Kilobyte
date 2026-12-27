# Kilobyte: development

How the project is built, laid out and tested.

## Building the desktop version

`cmake -S desktop -B build && cmake --build build` (CMake 3.22 or later; it fetches SDL3 and Dear ImGui). On a Mac this gives `build/Kilobyte.app`. For Windows, cross-compile from Linux with MinGW-w64: `cmake -S desktop -B build-win -DCMAKE_TOOLCHAIN_FILE=desktop/cmake/mingw-w64.cmake` (it also fetches zlib). On Linux, SDL3 needs the usual X11, Wayland and audio development packages (the list is in `tools/public/build.yml`).

The desktop app (`desktop/`) is C++ with SDL3 and Dear ImGui. The menus are one description (`buildMenus` in desktop/src/main.cpp) drawn by ImGui in the window, or as the Mac's own menu bar by desktop/src/macmenu.mm. The computers, models, ROM lists, file types and keyboard mappings come from the Android app's Kotlin: `tools/desktop-gen/gen.sh` (needs a Kotlin compiler) regenerates `desktop/src/gen/` after changes to Machines.kt or KeyboardLayout.kt. Which computer a file is for is worked out by `desktop/src/detect.cpp`, the same rules as `Machines.forFile`.

Shared C++ used by both apps: the Econet servers (`app/src/main/cpp/core/netservices.cpp`), blank disks and disk directories (`core/media.cpp`, a port of BlankDisks.kt and DiskCatalog.kt that `tools/mediaparity/run.sh` checks against the Kotlin byte for byte), sockets on POSIX and Windows (`core/sockets.h`) and the host's clock (`core/hosttime.h`).

Releases: the public repository's workflow (`tools/public/build.yml`) builds Android, Windows (cross-compiled), Linux (on Ubuntu 22.04, an AppImage and a .tar.gz) and a universal macOS app on GitHub's machines, starts each desktop build once with `tools/public/smoketest.py` (a screenshot through the test harness, which must not be blank), and publishes them as the release for the version in app/build.gradle.kts.

## Project layout

```
app/src/main/cpp/
  core/z80.*            Z80 CPU (Spectrum, CPC, MSX, ZX81, TRS-80, C128, MAX-80, MDFS...)
  core/tape.*           TAP/TZX/PZX/CSW pulse player (CPC .CDT files use the same format)
  core/ay8912.*         AY-3-8912 / YM2149 sound chip (Spectrum 128, CPC, MSX, Atari ST, Oric)
  core/machine.h        Interface every emulated computer implements
  core/fdc765.*         uPD765 disk controller and .DSK images (shared with the Spectrum +3)
  core/m6502.*          6502/6510 CPU (Commodores, BBC, Electron, Atom, Apple II, Atari 800, Oric)
  core/cia6526.*        6526 CIA
  core/sid6581.*        6581 SID
  core/via6522.*        6522 VIA (1541, VIC-20, BBC Micro, Oric, Victor 9000...)
  core/gcr.*            1541 GCR: NIB/G64 tracks, D64 <-> GCR
  machines/spectrum/    ZX Spectrum 16K, 48K, 128K, +2, +2A, +3, Pentagon 128 (Beta disk)
  machines/cpc/         Amstrad CPC 464 and 6128
  machines/c64/         Commodore 64 (VIC-II, PLA, virtual disk drive, tape) and the 1541 drive
  machines/vic20/       Commodore VIC-20
  machines/bbc/         BBC Micro Model B and Master 128 (CRTC + video ULA, teletext, SN76489, 1770 DFS, UEF tapes, Winchester, Econet)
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
  machines/triplex/     Torch Triple X: 68010, 68451 MMU, 68450 DMA, Manta SCSI discs, LANCE; its HD6303 service processor (core/hd6303)
  machines/c900/        Commodore 900: Z8001 (core/z8000), Z8010 MMU, two Z8036s (core/z8036), graphics and text boards, disc command blocks
  machines/m20/         Olivetti M20: Z8001 (core/z8000), mapping PROM, bitmap video, FD1797 and WD1000 discs
  machines/sorcerer/    Exidy Sorcerer: ROM PACs, tape UART, soft characters, Micropolis hard-sector discs
  machines/acornsys/    Acorn System 3 and 5: teletext or 80-column VDU card, ASCII keyboard, 8271 discs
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
desktop/                The Windows, macOS and Linux app (SDL3 + Dear ImGui; see Building the desktop version)
tools/                  Generators and checks: desktop-gen, keyboard-preview, mediaparity, export-public, public CI
tests/                  Test harnesses run on a computer (CPU test suites, machines booted headless)
```

Adding a machine means writing a `Machine` subclass in C++ and a `KeyboardLayout` in Kotlin.

### Tests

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
python3 ../tools/cpm/mkdisc.py cpc cpm.dsk && ./cpctest ../app/src/main/assets/roms 6128 cpm.dsk 700 a.ppm b blank.dsk type "PIP B:=A:*.*[V]~" run 9000 shot out.ppm   # our CP/M disc
python3 ../tools/cpm/mkdisc.py pcw cpm.dsk && ./pcwtest disk cpm.dsk run 250 type "pip m:=a:*.*[v]|" run 4000 shot out.ppm   # our CP/M disc for the PCW
g++ -O2 -std=c++20 -o plus3test plus3test.cpp ...                             # the Spectrum +3 (run it where roms/ is)
python3 ../tools/cpm/mkdisc.py plus3 cpm.dsk && ./plus3test disk cpm.dsk run 600 type "dir|" run 150 shot out.ppm   # our CP/M disk for the +3
python3 ../tools/cpm/mkdisc.py altair cpm.dsk && ./s100test cpm.dsk 200 type 'dir
' 100   # our CP/M disc for the Altair and IMSAI
python3 ../tools/cpm/mkdisc.py kaypro cpm.imd && ./cpmtest kaypro kayproii.rom disk cpm.imd run 600 type 'dir\r' run 100 screen   # and for the Kaypro II
python3 ../tools/cpm/mkdisc.py osborne1 cpm.imd && ./cpmtest osborne1 osborne1.rom disk cpm.imd run 120 type '\r' run 700 type 'dir\r' run 200 screen   # and the Osborne 1
python3 ../tools/cpm/mkdisc.py sorcerer cpm.dsk && ./sorctest auto cpm.dsk run 700 type 'dir|' run 100 text   # and the Sorcerer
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

Econet over a poor network: `tests/aunlossy.py` sits between a server and `auncl` and loses a share of the server's data packets without a word, as BeebEm does when it's busy; files must still save and load whole.

iMac G3: `tests/ppc/fuzz.c` runs random instructions and prints what each did; run it with `qemu-ppc -cpu 750` and with `ppctest` (which can also interpret, with SLOW=1) and compare. `tests/ppc/imactest.cpp` runs the whole machine without a screen, and can start a Linux kernel whose first program is `linuxinit.c` (with `echo.py` running, that tries the network too). How to build each is at its top.

486 and Pentium PCs: the CPU core is checked against hardware-recorded test suites and the machine is booted with SeaBIOS.

```
C=../app/src/main/cpp
CPU="$C/core/i386.cpp $C/core/i386_pm.cpp $C/core/i586.cpp $C/core/i387.cpp $C/core/i587.cpp $C/core/f80.cpp $C/core/mmx.cpp"
g++ -O2 -std=c++17 -I$C/core -o sst386 sst386.cpp $CPU -lz
./sst386 path/to/SingleStepTests/80386/v1_ex_real_mode        # 1,758,670 of 1,758,699 pass (the rest are 386EX quirks)
python3 pm386txt.py path/to/SingleStepTests_80386_protected/v1 pm386.txt
g++ -O2 -std=c++17 -I$C/core -o pm386test pm386test.cpp $CPU
./pm386test "" 2 pm386.txt                                     # 6,048 of 6,100 (the rest are 86Box quirks)
g++ -O2 -std=c++17 -I$C/core -o x86jittest x86jittest.cpp $CPU $C/core/x86jit.cpp && ./x86jittest 1 3000   # random programs, translated against interpreted: 0 differ (seed 4551 does: FPU instruction pointers, which the translator doesn't keep)
clang++ -DKILOBYTE_THREADED ...                                # the same with the engine iPhones and iPads use (core/threaded_host.h): no machine code is made
JIT=1 ./sst386 ...; JIT=1 ./pm386test ...                      # the same through the Pentium's translator: the same results
g++ -O2 -std=c++17 -I$C/core -o p5test p5test.cpp $CPU
./p5test 1000000                                               # Pentium integer, MMX and FPU instructions against the host's own x86 processor: 0 differ
./p5test 20000 1 record p5.vec && aarch64-linux-gnu-g++ -O2 -std=c++17 -I$C/core -o p5arm p5test.cpp $CPU && qemu-aarch64 -L /usr/aarch64-linux-gnu ./p5arm play p5.vec
nasm -f bin -o p5guest.bin p5guest.asm && g++ -O2 -std=c++17 -I$C/core -o p5guest p5guest.cpp $CPU && ./p5guest p5guest.bin > ours.txt
qemu-system-i386 -cpu pentium,model=4,stepping=3,mmx=on,apic=off -m 32 -bios p5guest.bin -display none -debugcon file:qemu.txt -device isa-debug-exit,iobase=0xf4,iosize=1 -no-reboot; diff ours.txt qemu.txt
# QEMU 8.2 differs where it doesn't emulate the processor: VME and PVI, alignment checks, DR7.GD, RF pushed by faults,
# faults for unknown MSRs and reserved CR4, page directory and DR6 bits, CR0.NW/PG checks, MMX with FPU errors pending or EMMS with EM, ICEBP
g++ -O2 -std=c++17 -I$C/machines/pc -o pc486mkhd pc486mkhd.cpp $C/machines/pc/pcdisk.cpp
nasm -f bin pc486/pmtest.asm -o PMTEST.COM && nasm -f bin pc486/gfx.asm -o GFX.COM && nasm -f bin pc486/sbtest.asm -o SBTEST.COM
./pc486mkhd 100 hd.img PMTEST.COM PMTEST.COM GFX.COM GFX.COM SBTEST.COM SBTEST.COM
g++ -O2 -std=c++17 -I$C/machines/pc486 -I$C/core -o pc486test pc486test.cpp $C/machines/pc486/*.cpp $CPU $C/core/netstack.cpp -lpthread
TYPE=$'pmtest\nsbtest\n' TYPEFRAME=700 ./pc486test 1100 hd.img       # boots FreeDOS, prints PM test: entry=PPPPPP
g++ -O2 -std=c++17 -I$C/machines/pc486 -I$C/core -o nettest nettest.cpp $C/core/netstack.cpp -lpthread
./nettest                                                      # NE2000 + router: DHCP, ARP, DNS, TCP echo and a 200 KB download
python3 mkiso.py floppy144.img test.iso && ./pc486test 500 "" "" test.iso   # El Torito boot from the CD
pc486/mkpm.sh pc486/bmide.c bmide.img && truncate -s 12G big.img && BOARD=p5 ./pc486test 600 big.img bmide.img test.iso   # bare-machine tests (also sb16.c, pcicard.c)
g++ -O2 -std=c++17 -o bbctest bbctest.cpp $C/machines/bbc/bbc.cpp $C/core/m6502.cpp $C/core/via6522.cpp $C/core/uef.cpp $C/machines/pc486/ide.cpp $C/core/econet.cpp $C/core/econetfs.cpp $C/core/econetaun.cpp -lz
python3 mkbbchd.py w.dat 20 && ./bbctest model 128 hd w.dat run 150 type "*ADFS|" run 50 type "*CAT|" run 60 screen   # Winchester + ADFS
python3 ../tools/cpm/mkdisc.py bbcz80 cpm.dsd && ./bbctest tube 3 insert cpm.dsd run 400 type "ASM DUMP|" run 1500 type "DIR|" run 200 png cpm.png   # our CP/M disc for the Z80 (needs z80asm)
# https://github.com/dp111/6502Timing: 6502timing and 6502timing1M on model 1, 65C12timing and 65C12timing1M on 128 ("Number of failures : 0x00")
./bbctest model 128 run 200 insert 65C12timing1M.ssd type '*FX5,1|*FX6,0|' run 20 type 'VDU2|*RUN 6502tim|' run 9000 printout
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

## History

Kilobyte began in 2026 as a ZX Spectrum emulator for the Retroid Pocket Duo and grew a machine at a time: the Spectrum 128 (0.2), CPC (0.3), C64 (0.4) and its 1541 (0.5), VIC-20 (0.10), BBC Micro (0.13), Apple II (0.18), ZX81, Atari 800XL, Electron, Oric, Dragon, TRS-80, CoCo, PC/XT, Atari ST, Mac Plus, Amiga 500 (0.38), Master 128, MSX, the +3, Atom, Plus/4, C128, Victor 9000, MAX-80, Apricot, Plexus, Archimedes, IIGS, Amiga 1200, Lisa, TI-99, PET, Rainbow, the Pentagon, QL (0.60) and the 486 PC (0.89). Along the way came the WiFi modem (0.62-0.68), ROM files and free ROMs (0.67), saving to disk and tape (0.69-0.72), more disk systems and hard disks (0.73-0.79), keyboards drawn from photos (0.80-0.87), layouts for any screen (0.84), the new name (0.85), Econet with its file servers (0.91-0.98), and the desktop versions for macOS, Windows and Linux (0.99).

[Back to the README](../README.md)
