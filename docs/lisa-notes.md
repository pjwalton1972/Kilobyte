# Apple Lisa 2 — working notes

Sources (reference only; our code is written fresh):
- MAME `src/mame/apple/lisa.cpp`, `lisammu.cpp`, `lisavideo.cpp`, `lisafdc.cpp` (BSD-3).
- LisaEm (`rayarachelian/lisaem`, GPL-2): COPS, ProFile and floppy behaviour only.

## ROMs and test media
- Boot ROM Rev H, 16K interleaved (hi byte 341-0175-H CRC adfd4516, lo 341-0176-H CRC 546d6603):
  `iosdevzone/LisaOnline` `boot.ROM` matches. (LisaFPGA's CPU_*_H.mem are a patched variant.)
- FDC 6504 I/O ROM (Lisa 2, 3.5" Sony): MAME `lisa2fdc.zip` 341-0290-b (4K) + PROM 341-0172-a.
- Video state PROM 341-0229-a (256 bytes, serial number in bit 7): MAME `lisavideo.zip`.
- `iosdevzone/LisaOnline` `LisaOfficeHardDisk.dc42`: 10 MB ProFile, LOS installed (DC42, 19456 blocks x (512 + 20 tag)).
- `jakesjews/apple-lisa-games`: native games with bootable floppy builds.

## CPU, clocks
- 68000 at 20.37504 MHz / 4 = 5.09376 MHz. VIAs at 20.37504/40 (500 kHz E clock).
- Interrupts: level 1 = FDIR | VINT | parallel VIA; level 2 = COPS VIA; NMI (7) = parity / NMI key.

## MMU
- 4 contexts x 128 segments (128K each, logical bits 17-23). Supervisor uses context 0; user uses SEG1/SEG2.
- Setup mode (after reset, cleared by $E012 write, set by $E010): special space —
  ROM at segment offset 0-$3FFF (mirrored), SLR at $8000, SOR at $8008 of each segment
  (register for segment = address bits 17-23, context = SEG bits); offset bit 14 set → normal context-0 mapping.
- SOR: base = (sor & 0xFFF) << 9. SLR type (bits 8-11): 4 RO stack, 5 RO, 6 RW stack, 7 RW, 9 I/O, F special.
  Limit: normal = base + ((0x100 - (slr & 0xFF)) << 9); stack = base + ((0xFF - (slr & 0xFF)) << 9), access must be >= limit.
- Reads of SOR/SLR: low 12 bits | video serial-number bit in bit 15.
- I/O space (physical, through an I/O segment): $C000-$C7FF FDC shared RAM (odd bytes), $D241.. SCC,
  $D901 + 8n parallel VIA (reg n), $DD81 + 2n COPS VIA, $E000-$E01F latches (DIAG1/2, SEG1/2, SETUP, SERR, VTMSK, HERR; even = 0, odd = 1),
  $E800 video base (6 bits, x 32K), $F000 parity address, $F800 status (bit0 1, bit1 !hard err, bit2 !vint, bit4 video bit, bit5 csync, bit7 1).
- Expansion slots $0000-$BFFF read $FFFF.

## Video
- 720 x 364, 1 bpp (1 = black), base register x 32K. Frame from the state PROM: 16 px per state (= 4 CPU clocks).
  ~896 x 371 total. Vertical interrupt (VINT) when the PROM's irq bit, masked by VTMSK.

## COPS VIA ($DD81, MAME via0)
- PA: COPS data. CA1: COPS byte ready. PB0: COPS/keyboard reset (out), PB1-3 volume, PB4 FDIR (in), PB5 parity reset,
  PB6 CRDY (in, COPS ready for a command), PB7 out. Speaker from the shift register.
- COPS → host bytes: key = code | 0x80 down; 0x80 prefix = reset/special: 0x80 kbid (US 0x2F / Keytronix 0xBF),
  0x80 0xFD keyboard unplugged, 0x80 0xFB power switch, 0x80 0xFC clock timer,
  0x80 0xEy dd dh hm ms st = clock (year nibble y, BCD days/hours/mins/secs/tenths);
  mouse: 0x00 dx dy (signed); mouse button 0x86/0x06; mouse plugged 0x87.
- Host → COPS (write PA, NOP if bit 7): 0x00 port on / reset, 0x01 port off, 0x02 read clock,
  0x1n write clock nibble, 0x2X clock mode (bit 3 set mode; mode 0/1 with set mode off = power off),
  0x5n/0x6n NMI key hi/lo, 0x70 mouse off, 0x71-0x77 mouse on (interval n x 4 ms).

## Parallel VIA ($D901, MAME via1): ProFile
- PA data. PB0 OCD (cable), PB1 BSY (in; also CA1), PB2 DEN, PB3 DRW, PB4 CMD, PB5 parity, PB6 diag/FDIR, PB7 PRES/contrast.
- Handshake: CMD asserted → drive puts $01, host answers $55 → 6-byte command (cmd, block hi/mid/lo, retries, spare thr.)
  → $02 read / $03 write / $04 write-verify → $55 → (write: 532 bytes then $06 → $55) → 4 status bytes + 532 data.
  Block $FFFFFF = spare table (name "PROFILE     ", device $000000/$000010, blocks $002600/$004C00, 532 bytes/block).

## Lisa keyboard codes (bit 7 = down)
1 74 2 71 3 72 4 73 5 64 6 61 7 62 8 63 9 50 0 51 - 40 = 41 bksp 45 tab 78 Q 75 W 77 E 60 R 65 T 66 Y 67 U 52 I 53 O 5F P 44
[ 56 ] 57 \ 42 caps 7D A 70 S 76 D 7B F 69 G 6A H 6B J 54 K 55 L 59 ; 5A ' 5B return 48 shift 7E Z 79 X 7A C 6D V 6C
B 6E N 6F M 58 , 5D . 5E / 4C option 7C command 7F space 5C enter 46 right option 4E ` 68
keypad: clear 20 - 21 + 22 * 23 7 24 8 25 9 26 / 27 4 28 5 29 6 2A , 2B 1 4D 2 2D 3 2E enter 2F 0 49 . 2C
