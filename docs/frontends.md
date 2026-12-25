# Starting games from a front-end

Kilobyte opens any game file a front-end hands it with Android's
`VIEW` action, then starts the game exactly as if it had been picked in its
own browser (ZIPs, multi-disk sets, auto-start and disk write-back included).

* **Activity:** `uk.kilobyteduo/.MainActivity`
* **File:** the intent's data, as a `content://` URI (preferred) or a
  `file://` path; or a plain path in a string extra called `rom`.
* **Computer** (optional): string extra `machine` = `spectrum`, `cpc`, `c64`,
  `vic20`, `bbc`, `apple2`, `zx81`, `atari800`, `electron`, `oric`, `dragon`, `coco`, `trs80` or `pc`. Only needed where formats are shared:
  `.tap` (Spectrum / C64 / VIC-20), `.prg` and `.d64` (C64 / VIC-20),
  `.dsk` (CPC / Spectrum +3 / Apple II), `.sna` (Spectrum / CPC), and `.cas` / `.ccc` for
  the CoCo (Dragon and CoCo tapes look the same; without it they go to the Dragon). Kilobyte can usually
  tell from the file itself, but saying so is safest.
* **Model** (optional): extra `model` (string or integer), using the model
  numbers below. Without it, the model last chosen for that computer is used.

| Computer | `machine` | Models (`model`) |
|---|---|---|
| ZX Spectrum | `spectrum` | 16 = 16K, 48 = 48K, 128 = 128K, 2 = +2, 4 = +2A/+2B, 3 = +3, 5 = Pentagon 128 |
| Amstrad CPC | `cpc` | 464, 6128 |
| Commodore 64 | `c64` | 64 |
| VIC-20 | `vic20` | 0, 3, 8, 16, 24 (K of extra RAM) |
| BBC Micro | `bbc` | 1 = Model B, 128 = Master 128 |
| Apple II | `apple2` | 2 = ][, 3 = ][+, 5 = //e, 6 = enhanced //e, 7 = //c |
| ZX81 | `zx81` | 1 = 1K, 16 = 16K RAM pack |
| Atari 800XL | `atari800` | 64 |
| Acorn Electron | `electron` | 1 |
| Oric | `oric` | 1 = Atmos, 2 = Oric-1 |
| Dragon | `dragon` | 32, 64 |
| Tandy Color Computer 2 | `coco` | 2 |
| TRS-80 | `trs80` | 1 = Model I, 3 = Model III |
| IBM PC/XT, Tandy 1000 | `pc` | 1 = IBM PC/XT, 2 = Tandy 1000 SX |
| Atari ST | `atarist` | 104 = TOS 1.04, 102 = TOS 1.02, 100 = TOS 1.00 |
| Macintosh | `mac` | 1 = Macintosh Plus, 2 = Macintosh 512Ke |
| MSX | `msx` | 1 = MSX1, 2 = MSX2 |
| Acorn Atom | `atom` | 1 |
| Acorn System 3 and 5 | `acornsys` | 3, 5 |
| Commodore 16 / Plus/4 | `plus4` | 4 = Plus/4, 16 = C16 |
| Commodore 128 | `c128` | 128 |
| Victor 9000 | `victor9k` | 1 |
| LOBO MAX-80 | `max80` | 1 |
| Apricot PC / Xi | `apricot` | 1 |
| Plexus P/20 | `plexus` | 1 |
| RM 380Z | `rm380z` | 1 |
| RM LINK 480Z | `rm480z` | 1 |
| RM Nimbus PC-186 | `nimbus` | 1 |
| Osborne 1 | `osborne1` | 1 |
| Osborne Executive | `osbexec` | 1 |
| Kaypro II | `kaypro` | 1 |
| Amstrad PC1512 | `pc1512` | 1 |
| Amstrad PC1640 | `pc1640` | 1 |
| Amstrad PCW | `pcw` | 8256, 8512 |
| Camputers Lynx | `lynx` | 48, 96, 128 |
| Grundy NewBrain | `newbrain` | 1 |
| Altair 8800 and IMSAI 8080 | `altair` | 1 Altair, 2 IMSAI |
| Processor Technology Sol-20 | `sol20` | 1 SOLOS, 2 DPMON |
| Torch Triple X | `triplex` | 1 |
| Commodore 900 | `c900` | 1 graphics, 2 text |
| 486 PC | `pc486` | 66 = DX2-66, 100 = DX4-100, 33 = DX-33 |
| iMac G3 | `imac` | 1 to 6 (its colours) |
| Pentium PC | `pentium` | 233 (its speed is a setting) |
| Olivetti M20 | `m20` | 1 black and white, 2 four colours, 3 eight colours, 4 128K |
| Exidy Sorcerer | `sorcerer` | 1 BASIC, 2 Word Processor, 3 Development PAC, 4 no ROM PAC |
| Acorn Archimedes A3000 | `archimedes` | 3000 |
| Apple IIGS | `apple2gs` | 3 |
| Apple Lisa | `lisa` | 2 |
| TI-99/4A / TI-99/4 | `ti99` | 2 = TI-99/4A, 1 = TI-99/4 |
| DEC Rainbow 100 | `rainbow` | 256, 896 (memory in K) |
| Sinclair QL | `ql` | 128 = QL (JS), 640 = QL + 512K and Toolkit II, 98 = Minerva |
| Commodore PET / CBM | `pet` | 2001, 3032, 4032, 8032, 8096, 8296, 9000 = SuperPET |
| Amiga | `amiga` | 500 = Amiga 500 (Kickstart 1.3), 501 = Amiga 500+ (Kickstart 2.04), 1200 = Amiga 1200 (Kickstart 3.1) |

Quitting from Kilobyte's menu returns to the front-end.

## ES-DE

Add the emulator to `ES-DE/custom_systems/es_find_rules.xml`:

```xml
<ruleList>
    <emulator name="KILOBYTE-DUO">
        <rule type="androidpackage">
            <entry>uk.kilobyteduo/.MainActivity</entry>
        </rule>
    </emulator>
</ruleList>
```

Then, for each system in `ES-DE/custom_systems/es_systems.xml`, add a command
(copy the system's entry from ES-DE's own `es_systems.xml` first), e.g. for
the C64:

```xml
<command label="Kilobyte (Standalone)">%EMULATOR_KILOBYTE-DUO% %ACTION%=android.intent.action.VIEW %DATA%=%ROMPROVIDER% %EXTRA_machine%=c64</command>
```

Use `spectrum`, `cpc`, `vic20`, `bbc`, `apple2`, `zx81`, `atari800`, `electron`, `oric`, `dragon`, `coco`,
`trs80` or `pc` for the other systems (ES-DE's `zxspectrum`, `amstradcpc`, `vic20`, `bbcmicro`, `apple2`, `zx81`, `atari800`,
`electron`, `oric`, `dragon32`, `coco`, `trs-80`, `dos` or `pc`).

## Daijisho

In a player for the platform, set the am start arguments to:

```
-n uk.kilobyteduo/.MainActivity -a android.intent.action.VIEW -d {file.uri} --es machine c64
```

## Pegasus

In the collection's `launch:` line:

```
am start -n uk.kilobyteduo/.MainActivity -a android.intent.action.VIEW -d {file.uri} --es machine c64
```
