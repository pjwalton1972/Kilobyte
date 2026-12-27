# Starting games from a front-end

RetroBeeb opens the game a front-end (LaunchBox, ES-DE, Daijisho, Pegasus and the
like) hands it, and starts it as if you'd opened it yourself.

- [Windows, Mac, Linux and Haiku](#windows-mac-linux-and-haiku)
- [Android](#android)
- [Computers and models](#computers-and-models)

## Windows, Mac, Linux and Haiku

```
RetroBeeb [options] [file]
```

| Option | What it does |
|---|---|
| `--frontend` | What most front-ends want: full screen, and Select and Start held together on a controller for a second quits |
| `--machine NAME` | Which computer, by its name in the table below |
| `--model MODEL` | Which model: its number, or its name or part of it (`"Master"`) |
| `--fullscreen` or `-f` | Full screen |
| `--windowed` | In a window |
| `--pad-quit` | Only the controller part of `--frontend` |
| `--quit-key KEY` | A key that quits, such as `F12`, `Escape` or `Ctrl+Q`. The computer doesn't get that key, so choose one its games don't need |

Options can be written `--option=value` as well. Without `--machine` and `--model`, RetroBeeb goes by the
file and the model you last chose. For example:

```
RetroBeeb --frontend --machine bbc --model 128 "/path/to/game.ssd"
```

Anything written to a disk or tape is saved when RetroBeeb quits, as usual. Let it quit by itself rather than
having the front-end end it by force.

On a Mac, the program is inside the app: `/Applications/RetroBeeb.app/Contents/MacOS/RetroBeeb`.
With the Linux .deb packages, the command is `retrobeeb`.

### LaunchBox

1. Tools > Manage > Emulators > Add. Name it RetroBeeb and choose `RetroBeeb.exe`.
2. Set **Default Command-Line Parameters** to `--frontend`.
3. Under **Associated Platforms**, add each computer, and put `--frontend --machine bbc` (say) in its
   **Extra Command-Line Parameters**.

### ES-DE

In `ES-DE/custom_systems/es_find_rules.xml`:

```xml
<ruleList>
    <emulator name="RETROBEEB">
        <rule type="staticpath">
            <entry>/Applications/RetroBeeb.app/Contents/MacOS/RetroBeeb</entry>
        </rule>
    </emulator>
</ruleList>
```

with your own path to RetroBeeb in the `entry`. Then copy the system's entry from ES-DE's own `es_systems.xml` into
`ES-DE/custom_systems/es_systems.xml`, and add a command to it:

```xml
<command label="RetroBeeb (Standalone)">%EMULATOR_RETROBEEB% --frontend --machine bbc %ROM%</command>
```

## Android

RetroBeeb takes the file from Android's `VIEW` action.

| Edition | Component |
|---|---|
| Google Play | `uk.retrobeeb/uk.kilobyteduo.MainActivity` |
| APK from GitHub | `uk.retrobeeb.public/uk.kilobyteduo.MainActivity` |

* **File:** the intent's data, as a `content://` URI, or a `file://` path (the GitHub APK only: the Google Play
  edition can't read files by their path).
* **Computer** (optional): string extra `machine`, by its name in the table below.
* **Model** (optional): extra `model`, its number in the table, or its name or part of it.

Holding Select and Start together on a controller for a second quits and goes back to the front-end, as does Quit in
RetroBeeb's menu. A string extra `padquit` of `false` turns that off, for a game that needs both buttons held.

### ES-DE

In `ES-DE/custom_systems/es_find_rules.xml`:

```xml
<ruleList>
    <emulator name="RETROBEEB">
        <rule type="androidpackage">
            <entry>uk.retrobeeb/uk.kilobyteduo.MainActivity</entry>
            <entry>uk.retrobeeb.public/uk.kilobyteduo.MainActivity</entry>
        </rule>
    </emulator>
</ruleList>
```

Then copy the system's entry from ES-DE's own `es_systems.xml` into `ES-DE/custom_systems/es_systems.xml`, and add:

```xml
<command label="RetroBeeb (Standalone)">%EMULATOR_RETROBEEB% %ACTION%=android.intent.action.VIEW %DATA%=%ROMPROVIDER% %EXTRA_machine%=bbc</command>
```

The names for `machine` are `bbc` (ES-DE's `bbcmicro` system), `electron` (`electron`) and `atom` (`atom`).

### Daijisho and Pegasus

In a Daijisho player for the platform, the am start arguments are:

```
-n uk.retrobeeb/uk.kilobyteduo.MainActivity -a android.intent.action.VIEW -d {file.uri} --es machine bbc
```

For Pegasus, put `am start` and the same after `launch:` in the collection.

## Computers and models

| Computer | `machine` | Models (`model`) |
|---|---|---|
| BBC Micro | `bbc` | 1 = BBC Micro Model B, 2 = BBC Micro Model A, 3 = BBC Micro Model B+, 4 = BBC Micro Model B+ 128, 129 = BBC Master Compact, 6 = Torch CF240, 5 = Acorn Cambridge Workstation, 128 = BBC Master 128 |
| Acorn Electron | `electron` | 1 = Acorn Electron |
| Acorn Atom | `atom` | 1 = Acorn Atom |
