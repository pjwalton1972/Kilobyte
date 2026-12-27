# Starting games from a front-end

Kilobyte opens the game a front-end (LaunchBox, ES-DE, Daijisho, Pegasus and the
like) hands it, and starts it as if you'd opened it yourself.

- [Windows, Mac, Linux and Haiku](#windows-mac-linux-and-haiku)
- [Android](#android)
- [Computers and models](#computers-and-models)

## Windows, Mac, Linux and Haiku

```
Kilobyte [options] [file]
```

| Option | What it does |
|---|---|
| `--frontend` | What most front-ends want: full screen, and Select and Start held together on a controller for a second quits |
| `--machine NAME` | Which computer, by its name in the table below |
| `--model MODEL` | Which model: its number, or its name or part of it (`"Amiga 1200"`) |
| `--fullscreen` or `-f` | Full screen |
| `--windowed` | In a window |
| `--pad-quit` | Only the controller part of `--frontend` |
| `--quit-key KEY` | A key that quits, such as `F12`, `Escape` or `Ctrl+Q`. The computer doesn't get that key, so choose one its games don't need |

Options can be written `--option=value` as well. Without `--machine` and `--model`, Kilobyte goes by the
file and the model you last chose. For example:

```
Kilobyte --frontend --machine c64 --model 64 "/path/to/game.d64"
```

Saying which computer matters where formats are shared: `.tap` (Spectrum, C64 and VIC-20), `.prg` and `.d64` (C64 and VIC-20), `.dsk` (CPC, Spectrum +3 and Apple II), `.sna` (Spectrum and CPC) and `.cas` (CoCo and Dragon). Kilobyte can usually tell from the file, but not always.

Anything written to a disk or tape is saved when Kilobyte quits, as usual. Let it quit by itself rather than
having the front-end end it by force.

On a Mac, the program is inside the app: `/Applications/Kilobyte.app/Contents/MacOS/Kilobyte`.
With the Linux .deb packages, the command is `kilobyte`.

### LaunchBox

1. Tools > Manage > Emulators > Add. Name it Kilobyte and choose `Kilobyte.exe`.
2. Set **Default Command-Line Parameters** to `--frontend`.
3. Under **Associated Platforms**, add each computer, and put `--frontend --machine c64` (say) in its
   **Extra Command-Line Parameters**.

### ES-DE

In `ES-DE/custom_systems/es_find_rules.xml`:

```xml
<ruleList>
    <emulator name="KILOBYTE">
        <rule type="staticpath">
            <entry>/Applications/Kilobyte.app/Contents/MacOS/Kilobyte</entry>
        </rule>
    </emulator>
</ruleList>
```

with your own path to Kilobyte in the `entry`. Then copy the system's entry from ES-DE's own `es_systems.xml` into
`ES-DE/custom_systems/es_systems.xml`, and add a command to it:

```xml
<command label="Kilobyte (Standalone)">%EMULATOR_KILOBYTE% --frontend --machine c64 %ROM%</command>
```

## Android

Kilobyte takes the file from Android's `VIEW` action.

| Edition | Component |
|---|---|
| Google Play | `uk.kilobyte/uk.kilobyteduo.MainActivity` |
| APK from GitHub | `uk.kilobyteduo.public/uk.kilobyteduo.MainActivity` |

* **File:** the intent's data, as a `content://` URI, or a `file://` path (the GitHub APK only: the Google Play
  edition can't read files by their path).
* **Computer** (optional): string extra `machine`, by its name in the table below.
* **Model** (optional): extra `model`, its number in the table, or its name or part of it.

Holding Select and Start together on a controller for a second quits and goes back to the front-end, as does Quit in
Kilobyte's menu. A string extra `padquit` of `false` turns that off, for a game that needs both buttons held.

### ES-DE

In `ES-DE/custom_systems/es_find_rules.xml`:

```xml
<ruleList>
    <emulator name="KILOBYTE">
        <rule type="androidpackage">
            <entry>uk.kilobyte/uk.kilobyteduo.MainActivity</entry>
            <entry>uk.kilobyteduo.public/uk.kilobyteduo.MainActivity</entry>
        </rule>
    </emulator>
</ruleList>
```

Then copy the system's entry from ES-DE's own `es_systems.xml` into `ES-DE/custom_systems/es_systems.xml`, and add:

```xml
<command label="Kilobyte (Standalone)">%EMULATOR_KILOBYTE% %ACTION%=android.intent.action.VIEW %DATA%=%ROMPROVIDER% %EXTRA_machine%=c64</command>
```

The names for `machine` are from the table below; ES-DE's own names for its systems work too.

### Daijisho and Pegasus

In a Daijisho player for the platform, the am start arguments are:

```
-n uk.kilobyte/uk.kilobyteduo.MainActivity -a android.intent.action.VIEW -d {file.uri} --es machine c64
```

For Pegasus, put `am start` and the same after `launch:` in the collection.

## Computers and models

| Computer | `machine` | Models (`model`) |
|---|---|---|
| ZX Spectrum | `spectrum` | 128 = ZX Spectrum 128K, 48 = ZX Spectrum 48K, 16 = ZX Spectrum 16K, 2 = ZX Spectrum +2, 4 = ZX Spectrum +2A / +2B, 3 = ZX Spectrum +3, 5 = Pentagon 128 |
| Amstrad CPC | `cpc` | 6128 = Amstrad CPC 6128, 464 = Amstrad CPC 464 |
| Commodore 64 | `c64` | 64 = Commodore 64 |
| VIC-20 | `vic20` | 16 = VIC-20 + 16K, 0 = VIC-20 unexpanded, 3 = VIC-20 + 3K, 8 = VIC-20 + 8K, 24 = VIC-20 + 24K |
| BBC Micro | `bbc` | 1 = BBC Micro Model B, 2 = BBC Micro Model A, 3 = BBC Micro Model B+, 4 = BBC Micro Model B+ 128, 129 = BBC Master Compact, 6 = Torch CF240, 5 = Acorn Cambridge Workstation, 128 = BBC Master 128 |
| Apple II | `apple2` | 6 = Apple //e enhanced, 5 = Apple //e, 3 = Apple ][ plus, 2 = Apple ][, 7 = Apple //c |
| ZX81 | `zx81` | 16 = ZX81 + 16K RAM pack, 1 = ZX81 1K |
| Atari 800XL | `atari800` | 64 = Atari 800XL |
| Acorn Electron | `electron` | 1 = Acorn Electron |
| Oric | `oric` | 1 = Oric Atmos, 2 = Oric-1 |
| Dragon | `dragon` | 32 = Dragon 32, 64 = Dragon 64 |
| CoCo | `coco` | 2 = Tandy Color Computer 2 |
| TRS-80 | `trs80` | 1 = TRS-80 Model I, 3 = TRS-80 Model III |
| PC | `pc` | 1 = IBM PC/XT, 2 = Tandy 1000 SX |
| Atari ST | `atarist` | 104 = Atari 1040 STF (TOS 1.04), 102 = Atari 520 STFM (TOS 1.02), 100 = Atari 520 ST (TOS 1.00), 200 = Atari 1040 STF (EmuTOS) |
| Macintosh | `mac` | 1 = Macintosh Plus, 2 = Macintosh 512Ke |
| Amiga | `amiga` | 500 = Amiga 500, 501 = Amiga 500+, 1200 = Amiga 1200 |
| MSX | `msx` | 1 = MSX1, 2 = MSX2 |
| Acorn Atom | `atom` | 1 = Acorn Atom |
| Acorn System | `acornsys` | 3 = Acorn System 3, 5 = Acorn System 5 |
| Commodore 16 / Plus/4 | `plus4` | 4 = Commodore Plus/4, 16 = Commodore 16 |
| Commodore 128 | `c128` | 128 = Commodore 128 |
| Victor 9000 | `victor9k` | 1 = Victor 9000 / Sirius 1 |
| LOBO MAX-80 | `max80` | 1 = LOBO MAX-80 |
| Apricot PC | `apricot` | 1 = ACT Apricot PC / Xi |
| Plexus P/20 | `plexus` | 1 = Plexus P/20 |
| Torch Triple X | `triplex` | 1 = Torch Triple X |
| Olivetti M20 | `m20` | 1 = Olivetti M20, 2 = Olivetti M20 (4 colours), 3 = Olivetti M20 (8 colours), 4 = Olivetti M20 (128K) |
| Commodore 900 | `c900` | 1 = Commodore 900 (graphics), 2 = Commodore 900 (text) |
| Acorn Archimedes | `archimedes` | 3000 = Acorn A3000 |
| Apple IIGS | `apple2gs` | 3 = Apple IIGS |
| Lisa | `lisa` | 2 = Lisa 2/5 |
| TI-99 | `ti99` | 2 = TI-99/4A, 1 = TI-99/4 |
| PET | `pet` | 4032 = PET 4032, 8032 = CBM 8032, 2001 = PET 2001, 3032 = PET 3032, 8096 = CBM 8096, 8296 = CBM 8296, 9000 = SuperPET SP9000 |
| Rainbow 100 | `rainbow` | 256 = Rainbow 100-B, 896 = Rainbow 100-B (896K) |
| Sinclair QL | `ql` | 128 = Sinclair QL, 640 = Sinclair QL + 512K, 98 = Sinclair QL (Minerva) |
| 486 PC | `pc486` | 66 = 486DX2-66 PC, 100 = 486DX4-100 PC, 33 = 486DX-33 PC |
| Pentium PC | `pentium` | 233 = Pentium 233 MMX |
| iMac G3 | `imac` | 1 = iMac G3 (Blueberry), 2 = iMac G3 (Grape), 3 = iMac G3 (Tangerine), 4 = iMac G3 (Lime), 5 = iMac G3 (Strawberry), 6 = iMac G3 (Graphite) |
| RM 380Z | `rm380z` | 1 = RM 380Z |
| RM LINK 480Z | `rm480z` | 1 = RM LINK 480Z |
| RM Nimbus | `nimbus` | 1 = RM Nimbus PC-186 |
| Osborne 1 | `osborne1` | 1 = Osborne 1 |
| Osborne Executive | `osbexec` | 1 = Osborne Executive |
| Kaypro II | `kaypro` | 1 = Kaypro II |
| Camputers Lynx | `lynx` | 48 = Lynx 48K, 96 = Lynx 96K, 128 = Lynx 128K |
| Grundy NewBrain | `newbrain` | 1 = NewBrain AD, 2 = NewBrain AD + EIM, 3 = NewBrain AD + EIM + discs, 4 = NewBrain A, 5 = NewBrain AD + Datapack, 6 = NewBrain AD + MicroPage, 7 = NewBrain AD + PI box |
| Amstrad PC1512 | `pc1512` | 1 = PC1512 |
| Amstrad PC1640 | `pc1640` | 1 = PC1640 |
| Amstrad PCW | `pcw` | 8256 = PCW8256, 8512 = PCW8512, 9512 = PCW9512 |
| Altair 8800 and IMSAI 8080 | `altair` | 1 = Altair 8800, 2 = IMSAI 8080 |
| Processor Technology Sol-20 | `sol20` | 1 = Sol-20 (SOLOS), 2 = Sol-20 (DPMON) |
| Exidy Sorcerer | `sorcerer` | 1 = Sorcerer (BASIC), 2 = Sorcerer (Word Processor), 3 = Sorcerer (Development PAC), 4 = Sorcerer (no ROM PAC) |
