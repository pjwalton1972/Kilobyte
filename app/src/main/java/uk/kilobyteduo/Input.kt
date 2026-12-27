// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
package uk.kilobyteduo

import android.content.Context
import android.view.InputDevice
import android.view.KeyEvent
import android.view.MotionEvent

/** Physical buttons on the handheld. Defaults come from each MachineProfile. */
enum class PadButton(val label: String, val keyCode: Int) {
    A("A", KeyEvent.KEYCODE_BUTTON_A),
    B("B", KeyEvent.KEYCODE_BUTTON_B),
    X("X", KeyEvent.KEYCODE_BUTTON_X),
    Y("Y", KeyEvent.KEYCODE_BUTTON_Y),
    L1("L1", KeyEvent.KEYCODE_BUTTON_L1),
    R1("R1", KeyEvent.KEYCODE_BUTTON_R1),
    L2("L2", KeyEvent.KEYCODE_BUTTON_L2),
    R2("R2", KeyEvent.KEYCODE_BUTTON_R2),
    L3("L3 (stick click)", KeyEvent.KEYCODE_BUTTON_THUMBL),
    R3("R3 (stick click)", KeyEvent.KEYCODE_BUTTON_THUMBR),
    START("Start", KeyEvent.KEYCODE_BUTTON_START),
    SELECT("Select", KeyEvent.KEYCODE_BUTTON_SELECT);

    companion object {
        fun fromKeyCode(code: Int): PadButton? = when (code) {
            KeyEvent.KEYCODE_DPAD_CENTER -> A
            else -> PadButton.entries.firstOrNull { it.keyCode == code }
        }
    }
}

/** Everything a button can be mapped to. Stored as short strings in prefs. */
object Actions {
    val fixed = linkedMapOf(
        "fire" to "Joystick fire",
        "menu" to "Open menu",
        "save" to "Quick save",
        "load" to "Quick load",
        "ff" to "Fast forward (hold)",
        "mouseL" to "Mouse left button",
        "mouseR" to "Mouse right button",
        "mouseM" to "Mouse middle button",
        "mouse" to "Stick moves mouse / joystick",
        "kbd" to "Show/hide keyboard",
        "layout" to "Switch keyboard layout",
        "tape" to "Play/stop tape",
        "none" to "Nothing",
    )

    fun label(action: String, layout: KeyboardLayout, keyNames: Map<Int, String> = emptyMap()): String {
        fixed[action]?.let { return it }
        if (action.startsWith("key:")) {
            val code = action.substring(4).toIntOrNull()
            val k = layout.allKeys.firstOrNull { it.code == code }
            if (k != null) return "Key " + k.label.replace('\n', ' ').ifEmpty { "SPACE" }
            if (code != null) keyNames[code]?.let { return "Key $it" }
        }
        return "Nothing"
    }

    /** All choices, in menu order: fixed actions then every key. */
    fun all(layout: KeyboardLayout): List<String> =
        fixed.keys.toList() + layout.allKeys.map { "key:${it.code}" }
}

private const val DEFAULT_PHONEBOOK = """Particles! BBS (Commodore)|particlesbbs.dyndns.org|6400
Cottonwood BBS (C64)|cottonwoodbbs.dyndns.org|6502
The Oasis BBS (C64)|oasisbbs.hopto.org|6400
Taco Pronto (PETSCII 40 columns)|tacopronto.bbs.io|2064
Beebs (BBC Micro)|beebs.ddns.net|6502
Dark Realms (vintage, ANSI)|bbs.darkrealms.ca|23
Magnum BBS (UK)|magnumbbs.net|23"""

class Prefs(context: Context) {
    private val sp = context.getSharedPreferences("settings", Context.MODE_PRIVATE)

    /** Joystick interface chosen for a computer (one of its joystickTypes). */
    fun joystick(p: MachineProfile): JoystickType {
        val key = if (p === SpectrumProfile) "joystick" else "joystick_" + p.family
        val t = runCatching { JoystickType.valueOf(sp.getString(key, "")!!) }.getOrNull()
        return if (t != null && t in p.joystickTypes) t else p.joystickTypes.firstOrNull() ?: JoystickType.KEMPSTON
    }
    /** Mouse computers: the d-pad and left stick move the mouse instead of the joystick. */
    fun stickMouse(p: MachineProfile) = sp.getBoolean("stickMouse_" + p.family, p.stickMouseByDefault)
    fun setStickMouse(p: MachineProfile, v: Boolean) = sp.edit().putBoolean("stickMouse_" + p.family, v).apply()
    /** Mouse computers: the bottom screen shows the trackpad instead of the keyboard. */
    fun trackpad(p: MachineProfile) = sp.getBoolean("trackpad_" + p.family, false)
    fun setTrackpad(p: MachineProfile, v: Boolean) = sp.edit().putBoolean("trackpad_" + p.family, v).apply()
    fun setJoystick(p: MachineProfile, v: JoystickType) =
        sp.edit().putString(if (p === SpectrumProfile) "joystick" else "joystick_" + p.family, v.name).apply()
    var scale: ScreenView.Scale
        get() = runCatching { ScreenView.Scale.valueOf(sp.getString("scale", "INTEGER")!!) }.getOrDefault(ScreenView.Scale.INTEGER)
        set(v) = sp.edit().putString("scale", v.name).apply()
    /** TV standard per computer: NTSC (60 Hz) or PAL (50 Hz, default). */
    /** PC processor speed in kHz for a model (0 = its own 4.77 MHz). */
    fun cpuKhz(p: MachineProfile, model: Int) = sp.getInt("cpuKhz_${p.family}_$model", 0)
    fun setCpuKhz(p: MachineProfile, model: Int, v: Int) = sp.edit().putInt("cpuKhz_${p.family}_$model", v).apply()
    fun ntsc(p: MachineProfile) = sp.getBoolean("ntsc_" + p.family, false)
    fun setNtsc(p: MachineProfile, v: Boolean) = sp.edit().putBoolean("ntsc_" + p.family, v).apply()
    /** Frame blending against flicker, per computer (on by default for the VIC-20). */
    fun blend(p: MachineProfile) = sp.getBoolean("blend_" + p.family, p.family == "vic20")
    fun setBlend(p: MachineProfile, v: Boolean) = sp.edit().putBoolean("blend_" + p.family, v).apply()
    var borderless: Boolean
        get() = sp.getBoolean("borderless", false)
        set(v) = sp.edit().putBoolean("borderless", v).apply()
    var scanlines: Boolean
        get() = sp.getBoolean("scanlines", false)
        set(v) = sp.edit().putBoolean("scanlines", v).apply()
    var shadowMask: Boolean
        get() = sp.getBoolean("shadowMask", false)
        set(v) = sp.edit().putBoolean("shadowMask", v).apply()
    var glow: Boolean
        get() = sp.getBoolean("glow", false)
        set(v) = sp.edit().putBoolean("glow", v).apply()
    var curvedScreen: Boolean
        get() = sp.getBoolean("curvedScreen", false)
        set(v) = sp.edit().putBoolean("curvedScreen", v).apply()
    var appLook: AppLook
        get() = runCatching { AppLook.valueOf(sp.getString("appLook", BuildConfig.FIRST_LOOK)!!) }.getOrDefault(AppLook.DARK)
        set(v) = sp.edit().putString("appLook", v.name).apply()
    var keyStyle: KeyStyle
        get() = runCatching { KeyStyle.valueOf(sp.getString("keyStyle", "MACHINE")!!) }.getOrDefault(KeyStyle.MACHINE)
        set(v) = sp.edit().putString("keyStyle", v.name).apply()
    /** Monitor colour, per computer. */
    fun monitor(p: MachineProfile): Monitor =
        runCatching { Monitor.valueOf(sp.getString("monitor_" + p.family, "ORIGINAL")!!) }.getOrDefault(Monitor.ORIGINAL)
    fun setMonitor(p: MachineProfile, v: Monitor) = sp.edit().putString("monitor_" + p.family, v.name).apply()
    /** WiFi modem on the serial port (off unless chosen). */
    var wifiModem: Boolean
        get() = sp.getBoolean("wifiModem", false)
        set(v) = sp.edit().putBoolean("wifiModem", v).apply()
    /** The modem's phonebook: one "name|host|port" per line. */
    var phonebook: List<WifiModem.PhonebookEntry>
        get() = (sp.getString("phonebook", null) ?: DEFAULT_PHONEBOOK).lines().mapNotNull { l ->
            val f = l.split('|')
            if (f.size == 3) f[2].trim().toIntOrNull()?.let { WifiModem.PhonebookEntry(f[0].trim(), f[1].trim(), it) } else null
        }
        set(v) = sp.edit().putString("phonebook", v.joinToString("\n") { "${it.name}|${it.host}|${it.port}" }).apply()
    var fastLoad: Boolean
        get() = sp.getBoolean("fastLoad", true)
        set(v) = sp.edit().putBoolean("fastLoad", v).apply()
    /** Computer family in use ("spectrum", "cpc"). */
    var family: String
        get() = sp.getString("family", BuildConfig.FIRST_MACHINE) ?: BuildConfig.FIRST_MACHINE
        set(v) = sp.edit().putString("family", v).apply()
    var sessionFamily: String
        get() = sp.getString("sessionFamily", SpectrumProfile.family) ?: SpectrumProfile.family
        set(v) = sp.edit().putString("sessionFamily", v).apply()

    /** Model used for tapes/disks of each family. Snapshots pick their own. */
    fun model(p: MachineProfile): Int {
        val key = if (p === SpectrumProfile) "model" else "model_" + p.family
        val v = sp.getInt(key, p.defaultModel)
        return if (p.models.any { it.id == v }) v else p.defaultModel
    }
    fun setModel(p: MachineProfile, v: Int) {
        val key = if (p === SpectrumProfile) "model" else "model_" + p.family
        sp.edit().putInt(key, v).apply()
    }
    /** C64 joystick port driven by the controls (most games use port 2). */
    var joyPort: Int
        get() = sp.getInt("joyPort", 2)
        set(v) = sp.edit().putInt("joyPort", v).apply()
    /** C64: use the free Open ROMs (MEGA65 project) for BASIC, KERNAL and the character set. */
    var c64FreeRoms: Boolean
        get() = sp.getBoolean("c64FreeRoms", false)
        set(v) = sp.edit().putBoolean("c64FreeRoms", v).apply()
    /** C64: emulate the real 1541 drive when its ROM is installed. */
    var trueDrive: Boolean
        get() = sp.getBoolean("trueDrive", true)
        set(v) = sp.edit().putBoolean("trueDrive", v).apply()
    /** Amiga: the external DF1: drive plugged in. */
    var bbcTube: Boolean
        get() = sp.getBoolean("bbcTube", false)
        set(v) = sp.edit().putBoolean("bbcTube", v).apply()
    /** BBC: the second processor on the Tube: 0 none, 1 the 6502, 2 the 32016 (from the old on/off switch). */
    /** BBC Model A, B and B+: a sideways RAM board, 64K in banks 4-7. */
    /** The version whose included discs were last put in the games folder. */
    var includedDiscs: String
        get() = sp.getString("includedDiscs", "") ?: ""
        set(v) = sp.edit().putString("includedDiscs", v).apply()
    var bbcMusic5000: Boolean
        get() = sp.getBoolean("bbcMusic5000", false)
        set(v) = sp.edit().putBoolean("bbcMusic5000", v).apply()
    var bbc8271: Boolean
        get() = sp.getBoolean("bbc8271", false)
        set(v) = sp.edit().putBoolean("bbc8271", v).apply()
    var elkAdfs: Int
        get() = sp.getInt("elkAdfs", 0)
        set(v) = sp.edit().putInt("elkAdfs", v).apply()
    var elkDfs: Int
        get() = sp.getInt("elkDfs", 0)
        set(v) = sp.edit().putInt("elkDfs", v).apply()
    var altairVdm1: Boolean
        get() = sp.getBoolean("altairVdm1", false)
        set(v) = sp.edit().putBoolean("altairVdm1", v).apply()
    var bbcSidewaysRam: Boolean
        get() = sp.getBoolean("bbcSidewaysRam", false)
        set(v) = sp.edit().putBoolean("bbcSidewaysRam", v).apply()
    var bbcCopro: Int
        get() = sp.getInt("bbcCopro", if (bbcTube) 1 else 0)
        set(v) = sp.edit().putInt("bbcCopro", v).apply()
    /** BBC: Acorn's Teletext Adapter, and the packet server it tunes to ("" = none; channel n on port+n). */
    var bbcTeletext: Boolean
        get() = sp.getBoolean("bbcTeletext", false)
        set(v) = sp.edit().putBoolean("bbcTeletext", v).apply()
    /** The service on each of the Teletext Adapter's channels (a TeletextServices path), or "". */
    fun teletextChannel(ch: Int): String = sp.getString("teletextChannel$ch", "") ?: ""
    fun setTeletextChannel(ch: Int, path: String) = sp.edit().putString("teletextChannel$ch", path).apply()

    var teletextServer: String
        get() = sp.getString("teletextServer", "") ?: ""
        set(v) = sp.edit().putString("teletextServer", v).apply()
    var amigaDf1: Boolean
        get() = sp.getBoolean("amigaDf1", true)
        set(v) = sp.edit().putBoolean("amigaDf1", v).apply()
    /** The disk file in drive B / DF1: for a computer ("" = none), written back as it changes. */
    fun drive1Path(p: MachineProfile): String = sp.getString("drive1_" + p.family, "") ?: ""
    fun setDrive1Path(p: MachineProfile, v: String) = sp.edit().putString("drive1_" + p.family, v).apply()
    var swapScreens: Boolean
        get() = sp.getBoolean("swapScreens", false)
        set(v) = sp.edit().putBoolean("swapScreens", v).apply()
    /** Use the computer's real keyboard layout instead of the big-key one. */
    fun classicKeyboard(p: MachineProfile) = sp.getBoolean("classicKbd_" + p.family, p === PcProfile || p === AtariStProfile || p === AmigaProfile)
    fun setClassicKeyboard(p: MachineProfile, v: Boolean) = sp.edit().putBoolean("classicKbd_" + p.family, v).apply()
    var gameName: String
        get() = sp.getString("gameName", "") ?: ""
        set(v) = sp.edit().putString("gameName", v).apply()
    /** Game name of the saved session that "Resume last game" restores. */
    var sessionGame: String
        get() = sp.getString("sessionGame", "") ?: ""
        set(v) = sp.edit().putString("sessionGame", v).apply()
    var currentExt: String
        get() = sp.getString("currentExt", "") ?: ""
        set(v) = sp.edit().putString("currentExt", v).apply()
    var lastFolder: String
        get() = sp.getString("lastFolder", "") ?: ""
        set(v) = sp.edit().putString("lastFolder", v).apply()

    /** Games folder (a path on the device) for each computer family, used by the file browser. */
    fun folder(p: MachineProfile): String = (sp.getString("gamesDir_" + p.family, "") ?: "")
    fun setFolder(p: MachineProfile, path: String) = sp.edit().putString("gamesDir_" + p.family, path).apply()
    /** Browser view: grid of pictures (else list), sorted by recently played (else A-Z). */
    var browserGrid: Boolean
        get() = sp.getBoolean("browserGrid", false)
        set(v) = sp.edit().putBoolean("browserGrid", v).apply()
    var browserRecent: Boolean
        get() = sp.getBoolean("browserRecent", false)
        set(v) = sp.edit().putBoolean("browserRecent", v).apply()
    /** 486 PC: the IDE hard disk image ("" = none). */
    /** BBC Econet module: station number (0 = none), network ROM (0 Acorn, 1 Amcom E-Net), built-in file server. */
    var bbcEconet: Int
        get() = sp.getInt("bbcEconet", 0)
        set(v) = sp.edit().putInt("bbcEconet", v).apply()
    /** The Econet station number of a computer family (0 = no Econet). */
    fun econetStation(family: String) = if (family == "bbc") bbcEconet else sp.getInt("econet_$family", 0)
    fun setEconetStation(family: String, v: Int) { if (family == "bbc") bbcEconet = v else sp.edit().putInt("econet_$family", v).apply() }
    var bbcEconetRom: Int
        get() = sp.getInt("bbcEconetRom", 0)
        set(v) = sp.edit().putInt("bbcEconetRom", v).apply()
    /** AUN: Econet over UDP to other emulators and Econet bridges. */
    var aunOn: Boolean
        get() = sp.getBoolean("aunOn", false)
        set(v) = sp.edit().putBoolean("aunOn", v).apply()
    var aunPort: Int
        get() = sp.getInt("aunPort", 32768)
        set(v) = sp.edit().putInt("aunPort", v).apply()
    var aunHosts: String
        get() = sp.getString("aunHosts", "") ?: ""
        set(v) = sp.edit().putString("aunHosts", v).apply()
    /** Amcom E-Net file server (WFS on a second BBC) and its Winchester. */
    var enetServer: Boolean
        get() = sp.getBoolean("enetServer", false)
        set(v) = sp.edit().putBoolean("enetServer", v).apply()
    var enetDisk: String
        get() = sp.getString("enetDisk", "") ?: ""
        set(v) = sp.edit().putString("enetDisk", v).apply()
    /** SJ Research MDFS server (the Z80 box, from its system floppy). */
    var mdfsServer: Boolean
        get() = sp.getBoolean("mdfsServer", false)
        set(v) = sp.edit().putBoolean("mdfsServer", v).apply()
    var mdfsDisc: String
        get() = sp.getString("mdfsDisc", "") ?: ""
        set(v) = sp.edit().putString("mdfsDisc", v).apply()
    var mdfsHd: String
        get() = sp.getString("mdfsHd", "") ?: ""
        set(v) = sp.edit().putString("mdfsHd", v).apply()
    var econetServer: Boolean
        get() = sp.getBoolean("econetServer", true)
        set(v) = sp.edit().putBoolean("econetServer", v).apply()
    var bbcHardDisk: String
        get() = sp.getString("bbcHardDisk", "") ?: ""
        set(v) = sp.edit().putString("bbcHardDisk", v).apply()
    var pc486HardDisk: String
        get() = sp.getString("pc486HardDisk", "") ?: ""
        set(v) = sp.edit().putString("pc486HardDisk", v).apply()
    var imacHardDisk: String
        get() = sp.getString("imacHardDisk", "") ?: ""
        set(v) = sp.edit().putString("imacHardDisk", v).apply()
    var imacCd: String
        get() = sp.getString("imacCd", "") ?: ""
        set(v) = sp.edit().putString("imacCd", v).apply()
    var imacMhz: Int
        get() = sp.getInt("imacMhz", 400)
        set(v) = sp.edit().putInt("imacMhz", v).apply()
    var imacRam: Int
        get() = sp.getInt("imacRam", 128)
        set(v) = sp.edit().putInt("imacRam", v).apply()
    var pentiumHardDisk: String
        get() = sp.getString("pentiumHardDisk", "") ?: ""
        set(v) = sp.edit().putString("pentiumHardDisk", v).apply()
    var pentiumCd: String
        get() = sp.getString("pentiumCd", "") ?: ""
        set(v) = sp.edit().putString("pentiumCd", v).apply()
    /** Pentium PC: the processor's clock in MHz, the memory in MB, and the 3dfx Voodoo card. */
    var pentiumMhz: Int
        get() = sp.getInt("pentiumMhz", 233)
        set(v) = sp.edit().putInt("pentiumMhz", v).apply()
    var pentiumRam: Int
        get() = sp.getInt("pentiumRam", 64)
        set(v) = sp.edit().putInt("pentiumRam", v).apply()
    var pentiumVoodoo: Boolean
        get() = sp.getBoolean("pentiumVoodoo", true)
        set(v) = sp.edit().putBoolean("pentiumVoodoo", v).apply()
    /** 486 PC: the CD image in the drive (an ISO or a CUE sheet; "" = none). */
    var pc486Cd: String
        get() = sp.getString("pc486Cd", "") ?: ""
        set(v) = sp.edit().putString("pc486Cd", v).apply()
    /** PC: the hard disk image used as drive C: ("" = none). */
    var pcHardDisk: String
        get() = sp.getString("pcHardDisk", "") ?: ""
        set(v) = sp.edit().putString("pcHardDisk", v).apply()
    var pc1640HardDisk: String
        get() = sp.getString("pc1640HardDisk", "") ?: ""
        set(v) = sp.edit().putString("pc1640HardDisk", v).apply()
    var pc1512HardDisk: String
        get() = sp.getString("pc1512HardDisk", "") ?: ""
        set(v) = sp.edit().putString("pc1512HardDisk", v).apply()
    var apricotHardDisk: String
        get() = sp.getString("apricotHardDisk", "") ?: ""
        set(v) = sp.edit().putString("apricotHardDisk", v).apply()
    /** Each Amiga has its own disk: one's Workbench is no use to another. */
    fun amigaHardDisk(model: Int) = sp.getString("amigaHardDisk" + (if (model == 1200) "" else "$model"), "") ?: ""
    fun setAmigaHardDisk(model: Int, v: String) = sp.edit().putString("amigaHardDisk" + (if (model == 1200) "" else "$model"), v).apply()
    var apple2HardDisk: String
        get() = sp.getString("apple2HardDisk", "") ?: ""
        set(v) = sp.edit().putString("apple2HardDisk", v).apply()
    var stHardDisk: String
        get() = sp.getString("stHardDisk", "") ?: ""
        set(v) = sp.edit().putString("stHardDisk", v).apply()
    var macHardDisk: String
        get() = sp.getString("macHardDisk", "") ?: ""
        set(v) = sp.edit().putString("macHardDisk", v).apply()
    var lisaHardDisk: String
        get() = sp.getString("lisaHardDisk", "") ?: ""
        set(v) = sp.edit().putString("lisaHardDisk", v).apply()
    var apple2gsHardDisk: String
        get() = sp.getString("apple2gsHardDisk", "") ?: ""
        set(v) = sp.edit().putString("apple2gsHardDisk", v).apply()
    var archimedesHardDisk: String
        get() = sp.getString("archimedesHardDisk", "") ?: ""
        set(v) = sp.edit().putString("archimedesHardDisk", v).apply()
    var c900HardDisk: String
        get() = sp.getString("c900HardDisk", "") ?: ""
        set(v) = sp.edit().putString("c900HardDisk", v).apply()
    var m20HardDisk: String
        get() = sp.getString("m20HardDisk", "") ?: ""
        set(v) = sp.edit().putString("m20HardDisk", v).apply()
    var triplexHardDisk: String
        get() = sp.getString("triplexHardDisk", "") ?: ""
        set(v) = sp.edit().putString("triplexHardDisk", v).apply()
    var plexusHardDisk: String
        get() = sp.getString("plexusHardDisk", "") ?: ""
        set(v) = sp.edit().putString("plexusHardDisk", v).apply()
    /** The disk image file in the user's folder that changes are written back to ("" = none). */
    var tapeSourcePath: String
        get() = sp.getString("tapeSourcePath", "") ?: ""
        set(v) = sp.edit().putString("tapeSourcePath", v).apply()
    var diskSourcePath: String
        get() = sp.getString("diskSourcePath", "") ?: ""
        set(v) = sp.edit().putString("diskSourcePath", v).apply()
    var currentGamePath: String
        get() = sp.getString("currentGamePath", "") ?: ""
        set(v) = sp.edit().putString("currentGamePath", v).apply()
    /** Where the browser last picked ROM files from. */
    var romFolder: String
        get() = sp.getString("romFolder", "") ?: ""
        set(v) = sp.edit().putString("romFolder", v).apply()
    fun browserPath(p: MachineProfile): String = sp.getString("browserDir_" + p.family, "") ?: ""
    fun setBrowserPath(p: MachineProfile, v: String) = sp.edit().putString("browserDir_" + p.family, v).apply()
    fun browserLast(p: MachineProfile): String = sp.getString("browserLast_" + p.family, "") ?: ""
    fun setBrowserLast(p: MachineProfile, v: String) = sp.edit().putString("browserLast_" + p.family, v).apply()

    // Button mappings are kept per computer family (Spectrum keeps its original keys).
    private fun btnKey(p: MachineProfile, b: PadButton) =
        if (p === SpectrumProfile) "btn_" + b.name else "btn_" + p.family + "_" + b.name
    fun action(p: MachineProfile, b: PadButton): String = sp.getString(btnKey(p, b), null) ?: p.defaultAction(b)
    fun setAction(p: MachineProfile, b: PadButton, a: String) = sp.edit().putString(btnKey(p, b), a).apply()
    fun resetButtons(p: MachineProfile) = sp.edit().apply { PadButton.entries.forEach { remove(btnKey(p, it)) } }.apply()
}

/**
 * Merges every input source (built-in controls, touch keyboard, physical
 * keyboard) into key presses and joystick state for the emulator.
 */
/** Mouse units per frame with a stick pushed all the way. */
private const val MOUSE_SPEED = 7f

class InputRouter(
    private val emu: Emulator,
    private val prefs: Prefs,
    var profile: MachineProfile,
    private val onAction: (action: String, down: Boolean) -> Unit,
) {
    private val keyCount = IntArray(512)
    private var dpadBits = 0
    private var stickBits = 0
    private var hatBits = 0
    private var fireCount = 0
    private var joyKeys: List<Int> = emptyList()
    private var lastJoyBits = -1
    private var lastUiMode = false
    private var sawL2Key = false
    private var sawR2Key = false
    private var l2Axis = false
    private var r2Axis = false

    // Mouse: buttons held by each source (bit 0 left, bit 1 right), counted.
    private val mouseCount = IntArray(3)
    private var mouseButtons = 0
    private var subX = 0f
    private var subY = 0f
    @Volatile private var leftX = 0f
    @Volatile private var leftY = 0f
    @Volatile private var rightX = 0f
    @Volatile private var rightY = 0f
    private val mouseLock = Any()
    /** The d-pad and left stick drive the mouse (set from prefs for mouse computers). */
    val stickMouse: Boolean get() = profile.hasMouse && prefs.stickMouse(profile)

    /** Moves the mouse by a distance in the machine's mouse units (fractions are kept). */
    fun mouseMove(dx: Float, dy: Float) {
        if (!profile.hasMouse) return
        synchronized(mouseLock) {
            subX += dx; subY += dy
            val ix = subX.toInt(); val iy = subY.toInt()
            if (ix == 0 && iy == 0) return
            subX -= ix; subY -= iy
            emu.setMouse(ix, iy, mouseButtons)
        }
    }

    /** Presses or releases a mouse button (0 left, 1 right). */
    fun mouseButton(b: Int, down: Boolean) {
        if (!profile.hasMouse || b !in 0..2) return
        synchronized(mouseLock) {
            if (down) mouseCount[b]++ else if (mouseCount[b] > 0) mouseCount[b]--
            val bits = (if (mouseCount[0] > 0) 1 else 0) or (if (mouseCount[1] > 0) 2 else 0) or (if (mouseCount[2] > 0) 4 else 0)
            if (bits == mouseButtons) return
            mouseButtons = bits
            emu.setMouse(0, 0, bits)
        }
    }

    /** Called every emulated frame: the sticks move the mouse at a speed set by how far they're pushed. */
    fun frameTick() {
        if (!profile.hasMouse) return
        var dx = curve(rightX); var dy = curve(rightY)
        if (stickMouse) {
            val d = dpadBits or hatBits
            var lx = curve(leftX); var ly = curve(leftY)
            if (d and NativeMachine.JOY_LEFT != 0) lx = -0.6f
            if (d and NativeMachine.JOY_RIGHT != 0) lx = 0.6f
            if (d and NativeMachine.JOY_UP != 0) ly = -0.6f
            if (d and NativeMachine.JOY_DOWN != 0) ly = 0.6f
            dx += lx; dy += ly
        }
        if (dx != 0f || dy != 0f) mouseMove(dx * MOUSE_SPEED, dy * MOUSE_SPEED)
    }

    /** Dead zone, then a squared response for fine control near the centre. */
    private fun curve(v: Float): Float {
        val a = kotlin.math.abs(v)
        if (a < 0.15f) return 0f
        val t = (a - 0.15f) / 0.85f
        return if (v < 0) -t * t else t * t
    }

    fun pressKey(code: Int) {
        if (code !in keyCount.indices) return
        if (keyCount[code]++ == 0) emu.setKey(code, true)
    }

    fun releaseKey(code: Int) {
        if (code !in keyCount.indices || keyCount[code] == 0) return
        if (--keyCount[code] == 0) emu.setKey(code, false)
    }

    fun releaseAll() {
        for (c in keyCount.indices) if (keyCount[c] > 0) { keyCount[c] = 0; emu.setKey(c, false) }
        dpadBits = 0; stickBits = 0; hatBits = 0; fireCount = 0
        joyKeys = emptyList()
        lastJoyBits = -1
        lastUiMode = false
        emu.setJoystick(0)
        emu.fastForward = false
        synchronized(mouseLock) {
            mouseCount.fill(0)
            if (mouseButtons != 0 && profile.hasMouse) emu.setMouse(0, 0, 0)
            mouseButtons = 0
        }
        leftX = 0f; leftY = 0f; rightX = 0f; rightY = 0f
    }

    /** Call when the joystick type changes. */
    fun refreshJoystick() {
        for (k in joyKeys) releaseKey(k)
        joyKeys = emptyList()
        lastJoyBits = -1
        updateJoystick()
    }

    /** Re-check whether the machine's menu is active (called a few times a second). */
    fun poll() = updateJoystick()

    private fun updateJoystick() {
        var bits = if (stickMouse) 0 else dpadBits or stickBits or hatBits
        if (fireCount > 0 && !stickMouse) bits = bits or NativeMachine.JOY_FIRE
        val ui = emu.getOption(NativeMachine.OPT_UI_MODE) == 1
        if (ui != lastUiMode) {
            // Switching between menu navigation and joystick: let go of everything first.
            for (k in joyKeys) releaseKey(k)
            joyKeys = emptyList()
            emu.setJoystick(0)
            lastUiMode = ui
            lastJoyBits = -1
        }
        if (bits == lastJoyBits) return
        lastJoyBits = bits
        val type = prefs.joystick(profile)
        if (ui) {
            emu.setJoystick(0)
            val now = profile.menuKeys(bits)
            for (k in joyKeys) if (k !in now) releaseKey(k)
            for (k in now) if (k !in joyKeys) pressKey(k)
            joyKeys = now
        } else if (profile.joystickTypes.isEmpty() || type == JoystickType.KEMPSTON || type == JoystickType.BBC_ANALOGUE || type == JoystickType.PET_USERPORT || type == JoystickType.AMSTRAD_PC) {
            emu.setJoystick(bits)
        } else {
            emu.setJoystick(0)
            val now = profile.joystickKeys(type, bits).distinct()
            for (k in joyKeys) if (k !in now) releaseKey(k)
            for (k in now) if (k !in joyKeys) pressKey(k)
            joyKeys = now
        }
    }

    private fun applyAction(action: String, down: Boolean) {
        when {
            action == "fire" -> {
                fireCount = if (down) fireCount + 1 else maxOf(0, fireCount - 1)
                if (stickMouse) mouseButton(0, down)
                updateJoystick()
            }
            action == "mouseL" -> mouseButton(0, down)
            action == "mouseR" -> mouseButton(1, down)
            action == "mouseM" -> mouseButton(2, down)
            action.startsWith("key:") -> {
                val code = action.substring(4).toIntOrNull() ?: return
                if (down) pressKey(code) else releaseKey(code)
            }
            action == "ff" -> emu.fastForward = down
            action == "none" -> {}
            else -> onAction(action, down)
        }
    }

    private fun dirFor(code: Int) = when (code) {
        KeyEvent.KEYCODE_DPAD_UP -> NativeMachine.JOY_UP
        KeyEvent.KEYCODE_DPAD_DOWN -> NativeMachine.JOY_DOWN
        KeyEvent.KEYCODE_DPAD_LEFT -> NativeMachine.JOY_LEFT
        KeyEvent.KEYCODE_DPAD_RIGHT -> NativeMachine.JOY_RIGHT
        else -> 0
    }

    /** Returns true if the event was used. */
    fun handleKey(e: KeyEvent): Boolean {
        if (e.action != KeyEvent.ACTION_DOWN && e.action != KeyEvent.ACTION_UP) return false
        val down = e.action == KeyEvent.ACTION_DOWN
        val repeat = down && e.repeatCount > 0
        val code = e.keyCode

        val dir = dirFor(code)
        if (dir != 0) {
            if (!repeat) {
                dpadBits = if (down) dpadBits or dir else dpadBits and dir.inv()
                updateJoystick()
            }
            return true
        }
        if (code == KeyEvent.KEYCODE_BUTTON_L2) sawL2Key = true
        if (code == KeyEvent.KEYCODE_BUTTON_R2) sawR2Key = true
        val btn = PadButton.fromKeyCode(code)
        if (btn != null) {
            if (!repeat) applyAction(prefs.action(profile, btn), down)
            return true
        }
        if (code == KeyEvent.KEYCODE_BACK || code == KeyEvent.KEYCODE_ESCAPE) {
            if (!down) onAction("menu", true)
            return true
        }
        // Only treat as a typing keyboard if it really is one.
        val fromKeyboard = e.device?.keyboardType == InputDevice.KEYBOARD_TYPE_ALPHABETIC
        if (fromKeyboard) {
            val keys = profile.physicalKey(code, emu.model) ?: return false
            if (!repeat) for (k in keys) if (down) pressKey(k) else releaseKey(k)
            return true
        }
        return false
    }

    private fun dirBits(x: Float, y: Float, t: Float): Int {
        var b = 0
        if (x < -t) b = b or NativeMachine.JOY_LEFT
        if (x > t) b = b or NativeMachine.JOY_RIGHT
        if (y < -t) b = b or NativeMachine.JOY_UP
        if (y > t) b = b or NativeMachine.JOY_DOWN
        return b
    }

    fun handleMotion(e: MotionEvent): Boolean {
        if (e.source and InputDevice.SOURCE_JOYSTICK != InputDevice.SOURCE_JOYSTICK ||
            e.actionMasked != MotionEvent.ACTION_MOVE
        ) return false
        leftX = e.getAxisValue(MotionEvent.AXIS_X)
        leftY = e.getAxisValue(MotionEvent.AXIS_Y)
        rightX = e.getAxisValue(MotionEvent.AXIS_Z)
        rightY = e.getAxisValue(MotionEvent.AXIS_RZ)
        stickBits = dirBits(leftX, leftY, 0.5f)
        hatBits = dirBits(e.getAxisValue(MotionEvent.AXIS_HAT_X), e.getAxisValue(MotionEvent.AXIS_HAT_Y), 0.5f)
        updateJoystick()

        // Analog triggers that don't also send button key codes.
        if (!sawL2Key) {
            val l = maxOf(e.getAxisValue(MotionEvent.AXIS_LTRIGGER), e.getAxisValue(MotionEvent.AXIS_BRAKE)) > 0.5f
            if (l != l2Axis) { l2Axis = l; applyAction(prefs.action(profile, PadButton.L2), l) }
        }
        if (!sawR2Key) {
            val r = maxOf(e.getAxisValue(MotionEvent.AXIS_RTRIGGER), e.getAxisValue(MotionEvent.AXIS_GAS)) > 0.5f
            if (r != r2Axis) { r2Axis = r; applyAction(prefs.action(profile, PadButton.R2), r) }
        }
        return true
    }
}
