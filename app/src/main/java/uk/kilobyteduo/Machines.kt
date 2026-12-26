// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
package uk.kilobyteduo

import android.view.KeyEvent

/** One selectable model, e.g. ZX Spectrum 128K or Amstrad CPC 6128. */
data class ModelInfo(val id: Int, val name: String, val description: String)

/**
 * Everything the app needs to know about a family of computers: its native
 * core, ROMs, models, keyboards, controls and file types.
 */
abstract class MachineProfile {
    /** Has PAL and NTSC versions (choice of 50 or 60 Hz). */
    open val hasTvStandard = false
    abstract val family: String
    abstract val nativeId: Int
    abstract val familyName: String
    abstract val roms: List<String>              // asset files, concatenated in this order
    abstract val models: List<ModelInfo>
    abstract val fileTypes: Set<String>
    abstract fun layoutFor(model: Int): KeyboardLayout

    /** Joystick interfaces to choose from; empty means the machine has its own joystick port. */
    open val joystickTypes: List<JoystickType> = emptyList()
    open fun joystickKeys(type: JoystickType, bits: Int): List<Int> = emptyList()
    /** Keys for navigating the machine's own menu with the controls (see OPT_UI_MODE). */
    open fun menuKeys(bits: Int): List<Int> = emptyList()
    abstract fun physicalKey(keyCode: Int, model: Int): IntArray?
    abstract fun defaultAction(b: PadButton): String

    /** A second keyboard to switch to (e.g. the BBC's real layout beside its big-key one). */
    open fun classicLayoutFor(model: Int): KeyboardLayout? = null

    val defaultModel: Int get() = models.first().id
    fun modelName(model: Int) = models.firstOrNull { it.id == model }?.name ?: familyName

    /** Has a mouse (trackpad mode, stick-as-mouse and a real mouse are offered). */
    open val hasMouse = false
    /** The d-pad and left stick start out driving the mouse (no joystick port). */
    open val stickMouseByDefault = false

    /** Names of key codes the core takes for "the same key on any of its keyboards" (for the controls). */
    open val keyNames: Map<Int, String> = emptyMap()

    /** Native joystick with a choice of port (C64). */
    open val joystickPorts: List<Int> = emptyList()

    /** Typing keyboard: map a letter/digit key to the key with the same label. */
    protected fun byLabel(keyCode: Int, layout: KeyboardLayout): IntArray? {
        val ch = KeyEvent(KeyEvent.ACTION_DOWN, keyCode).displayLabel.uppercaseChar()
        val k = layout.allKeys.firstOrNull { it.label.length == 1 && it.label[0] == ch && it.shift < 0 }
        return k?.let { intArrayOf(it.code) }
    }
}

object SpectrumProfile : MachineProfile() {
    override val family = "spectrum"
    override val nativeId = NativeMachine.SPECTRUM
    override val familyName = "ZX Spectrum"
    override val roms = listOf("spectrum48.rom", "spectrum128-0.rom", "spectrum128-1.rom", "spectrum-plus3.rom",
        "spectrum-plus2.rom", "spectrum-pentagon.rom", "spectrum-trdos.rom", "spectrum-if1.rom")
    override val models = listOf(
        ModelInfo(128, "ZX Spectrum 128K", "AY music, plays most 48K games too"),
        ModelInfo(48, "ZX Spectrum 48K", "for the few games that need it"),
        ModelInfo(16, "ZX Spectrum 16K", "the original entry model, for 16K games"),
        ModelInfo(2, "ZX Spectrum +2", "Amstrad's grey 128K with a built-in tape deck"),
        ModelInfo(4, "ZX Spectrum +2A / +2B", "the black +2: +3 ROMs and paging, no disk"),
        ModelInfo(3, "ZX Spectrum +3", "128K with a 3\" disk drive; DSK disks and tapes"),
        ModelInfo(5, "Pentagon 128", "Russian clone with a Beta disk drive: TR-DOS .TRD and .SCL"),
    )
    override val fileTypes = setOf("tap", "tzx", "pzx", "csw", "z80", "sna", "szx", "rzx", "dsk", "trd", "scl", "mdr")
    // A Kempston mouse is plugged in (for Art Studio, OCP Art and the like).
    override val hasMouse = true
    override fun layoutFor(model: Int) = SpectrumLayout.layoutFor(model)
    override val joystickTypes = listOf(JoystickType.KEMPSTON, JoystickType.SINCLAIR1, JoystickType.SINCLAIR2, JoystickType.CURSOR, JoystickType.QAOP)
    override fun joystickKeys(type: JoystickType, bits: Int) = SpectrumLayout.joystickKeys(type, bits)
    override fun menuKeys(bits: Int) = SpectrumLayout.menuKeys(bits)
    override fun physicalKey(keyCode: Int, model: Int) = SpectrumLayout.physicalKey(keyCode)
    override fun defaultAction(b: PadButton) = when (b) {
        PadButton.B -> "key:${SpectrumLayout.SPACE}"
        PadButton.X -> "key:${SpectrumLayout.ENTER}"
        PadButton.Y -> "key:15"
        else -> commonDefault(b)
    }
}

object CpcProfile : MachineProfile() {
    override val family = "cpc"
    override val nativeId = NativeMachine.CPC
    override val familyName = "Amstrad CPC"
    override val roms = listOf("cpc464.rom", "cpc6128.rom", "cpc-amsdos.rom", "cpc-rs232.rom")
    override val models = listOf(
        ModelInfo(6128, "Amstrad CPC 6128", "128K with disk drive; loads tapes too"),
        ModelInfo(464, "Amstrad CPC 464", "64K with built-in tape deck"),
    )
    override val fileTypes = setOf("cdt", "dsk", "sna")
    override fun layoutFor(model: Int) = if (model == 464) CpcLayout.layout464 else CpcLayout.layout
    override fun physicalKey(keyCode: Int, model: Int): IntArray? = when (keyCode) {
        KeyEvent.KEYCODE_ENTER, KeyEvent.KEYCODE_NUMPAD_ENTER -> intArrayOf(CpcLayout.RETURN)
        KeyEvent.KEYCODE_SPACE -> intArrayOf(CpcLayout.SPACE)
        KeyEvent.KEYCODE_SHIFT_LEFT, KeyEvent.KEYCODE_SHIFT_RIGHT -> intArrayOf(CpcLayout.SHIFT)
        KeyEvent.KEYCODE_CTRL_LEFT, KeyEvent.KEYCODE_CTRL_RIGHT -> intArrayOf(CpcLayout.CONTROL)
        KeyEvent.KEYCODE_DEL -> intArrayOf(79)
        KeyEvent.KEYCODE_FORWARD_DEL -> intArrayOf(16)
        KeyEvent.KEYCODE_TAB -> intArrayOf(68)
        else -> byLabel(keyCode, CpcLayout.layout)
    }
    override fun defaultAction(b: PadButton) = when (b) {
        PadButton.B -> "key:${CpcLayout.SPACE}"
        PadButton.X -> "key:${CpcLayout.RETURN}"
        PadButton.Y -> "key:64"
        else -> commonDefault(b)
    }
}

object PcwProfile : MachineProfile() {
    override val family = "pcw"
    override val nativeId = NativeMachine.PCW
    override val familyName = "Amstrad PCW"
    // No boot ROM: the start-up loader the printer controller feeds the Z80 is done by the
    // emulator. The printer controller's own program runs the 8256/8512's printer; the 9512's
    // daisywheel is followed at the level of its controller's commands.
    override val roms = listOf("pcw-printer.rom")
    override val models = listOf(
        ModelInfo(8256, "PCW8256", "Z80, 256K, one 180K 3\" drive"),
        ModelInfo(8512, "PCW8512", "Z80, 512K, a 180K drive A and a 720K drive B"),
        ModelInfo(9512, "PCW9512", "Z80, 512K, a 720K drive, a daisywheel printer"),
    )
    override val fileTypes = setOf("dsk", "td0", "imd")
    private val layout8512 by lazy { PcwLayout.layout.rebranded(Themes.AMSTRAD_PCW.copy(brandAccent = "PCW8512")) }
    override fun layoutFor(model: Int) = if (model == 8512) layout8512 else PcwLayout.layout
    override fun physicalKey(keyCode: Int, model: Int): IntArray? = when (keyCode) {
        KeyEvent.KEYCODE_ENTER -> intArrayOf(PcwLayout.RETURN)
        KeyEvent.KEYCODE_NUMPAD_ENTER -> intArrayOf(PcwLayout.ENTER)
        KeyEvent.KEYCODE_SPACE -> intArrayOf(PcwLayout.SPACE)
        KeyEvent.KEYCODE_SHIFT_LEFT, KeyEvent.KEYCODE_SHIFT_RIGHT -> intArrayOf(PcwLayout.SHIFT)
        KeyEvent.KEYCODE_CTRL_LEFT, KeyEvent.KEYCODE_CTRL_RIGHT -> intArrayOf(PcwLayout.EXTRA)
        KeyEvent.KEYCODE_ALT_LEFT, KeyEvent.KEYCODE_ALT_RIGHT -> intArrayOf(PcwLayout.ALT)
        KeyEvent.KEYCODE_DEL -> intArrayOf(PcwLayout.DEL_LEFT)
        KeyEvent.KEYCODE_FORWARD_DEL -> intArrayOf(PcwLayout.DEL_RIGHT)
        KeyEvent.KEYCODE_TAB -> intArrayOf(PcwLayout.TAB)
        KeyEvent.KEYCODE_ESCAPE -> intArrayOf(PcwLayout.STOP)
        KeyEvent.KEYCODE_CAPS_LOCK -> intArrayOf(PcwLayout.LOCK)
        KeyEvent.KEYCODE_DPAD_UP -> intArrayOf(PcwLayout.UP)
        KeyEvent.KEYCODE_DPAD_DOWN -> intArrayOf(PcwLayout.DOWN)
        KeyEvent.KEYCODE_DPAD_LEFT -> intArrayOf(PcwLayout.LEFT)
        KeyEvent.KEYCODE_DPAD_RIGHT -> intArrayOf(PcwLayout.RIGHT)
        KeyEvent.KEYCODE_F1, KeyEvent.KEYCODE_F2 -> intArrayOf(PcwLayout.F1)
        KeyEvent.KEYCODE_F3, KeyEvent.KEYCODE_F4 -> intArrayOf(PcwLayout.F3)
        KeyEvent.KEYCODE_F5, KeyEvent.KEYCODE_F6 -> intArrayOf(PcwLayout.F5)
        KeyEvent.KEYCODE_F7, KeyEvent.KEYCODE_F8 -> intArrayOf(PcwLayout.F7)
        else -> byLabel(keyCode, PcwLayout.layout)
    }
    override fun defaultAction(b: PadButton) = when (b) {
        PadButton.B -> "key:${PcwLayout.SPACE}"
        PadButton.X -> "key:${PcwLayout.RETURN}"
        PadButton.Y -> "key:${PcwLayout.EXIT}"
        else -> commonDefault(b)
    }
}

object LynxProfile : MachineProfile() {
    override val family = "lynx"
    override val nativeId = NativeMachine.LYNX
    override val familyName = "Camputers Lynx"
    // The 48K's 16K, the 96K's 24K, the 128K's 24K and the 8K disc ROM, in one file.
    override val roms = listOf("lynx.rom")
    override val models = listOf(
        ModelInfo(48, "Lynx 48K", "Z80 at 4 MHz, 256 x 248 in eight colours"),
        ModelInfo(96, "Lynx 96K", "More RAM, and the disc drive (XROM, then EXT DIR)"),
        ModelInfo(128, "Lynx 128K", "Z80 at 6 MHz, 512 x 248, discs and CP/M 2.2 (XROM, EXT BOOT)"),
    )
    override val fileTypes = setOf("tap", "ldf")
    private val layout96 by lazy { LynxLayout.layout.rebranded(Themes.CAMPUTERS_LYNX.copy(brandAccent = "Lynx 96K")) }
    private val layout128 by lazy { LynxLayout.layout.rebranded(Themes.CAMPUTERS_LYNX.copy(brandAccent = "Lynx 128K")) }
    override fun layoutFor(model: Int) = when (model) { 96 -> layout96; 128 -> layout128; else -> LynxLayout.layout }
    override fun physicalKey(keyCode: Int, model: Int): IntArray? = when (keyCode) {
        KeyEvent.KEYCODE_ENTER, KeyEvent.KEYCODE_NUMPAD_ENTER -> intArrayOf(LynxLayout.RETURN)
        KeyEvent.KEYCODE_SPACE -> intArrayOf(LynxLayout.SPACE)
        KeyEvent.KEYCODE_SHIFT_LEFT, KeyEvent.KEYCODE_SHIFT_RIGHT -> intArrayOf(LynxLayout.SHIFT)
        KeyEvent.KEYCODE_CTRL_LEFT, KeyEvent.KEYCODE_CTRL_RIGHT -> intArrayOf(LynxLayout.CTRL)
        KeyEvent.KEYCODE_ESCAPE -> intArrayOf(LynxLayout.ESC)
        KeyEvent.KEYCODE_DEL -> intArrayOf(LynxLayout.DELETE)
        KeyEvent.KEYCODE_MOVE_END -> intArrayOf(LynxLayout.END)
        KeyEvent.KEYCODE_DPAD_UP -> intArrayOf(LynxLayout.UP)
        KeyEvent.KEYCODE_DPAD_DOWN -> intArrayOf(LynxLayout.DOWN)
        KeyEvent.KEYCODE_DPAD_LEFT -> intArrayOf(LynxLayout.LEFT)
        KeyEvent.KEYCODE_DPAD_RIGHT -> intArrayOf(LynxLayout.RIGHT)
        else -> byLabel(keyCode, LynxLayout.layout)
    }
    override fun defaultAction(b: PadButton) = when (b) {
        PadButton.B -> "key:${LynxLayout.SPACE}"
        PadButton.X -> "key:${LynxLayout.RETURN}"
        PadButton.Y -> "key:${LynxLayout.ESC}"
        else -> commonDefault(b)
    }

    /** A Lynx tape (as Pale and Jynx write them): a name in quotes, or a sync byte, first. */
    fun isLynxTap(d: ByteArray): Boolean {
        if (d.size < 8) return false
        var i = 0
        while (i < d.size && d[i] == 0xA5.toByte()) i++
        if (i >= d.size || d[i] != 0x22.toByte()) return false
        var j = i + 1
        while (j < d.size && j < i + 40 && d[j] != 0x22.toByte()) { if ((d[j].toInt() and 0xFF) !in 0x20..0x7E) return false; j++ }
        return j + 1 < d.size && d[j] == 0x22.toByte() && d[j + 1].toInt().toChar() in "ABM"
    }
}

object NewBrainProfile : MachineProfile() {
    override val family = "newbrain"
    override val nativeId = NativeMachine.NEWBRAIN
    override val familyName = "Grundy NewBrain"
    // The three 8K system ROMs (Issue 3, v1.91), the character ROM, the COP420's ROM,
    // then the Expansion Interface Module's three ROMs (e415-3, e416-3, e417-2), the disc
    // controller's (d413-2, d417-2), and the Datapack's and MicroPage's three sockets, 16K each, and the PI box's EPROM socket.
    override val roms = listOf("newbrain.rom")
    override val models = listOf(
        ModelInfo(1, "NewBrain AD", "Z80 at 4 MHz, 32K, TV and the 16-character display"),
        ModelInfo(2, "NewBrain AD + EIM", "With the Expansion Interface Module: 64K more RAM, the paged system, two tones and a DAC"),
        ModelInfo(3, "NewBrain AD + EIM + discs", "With the EIM and the disc controller: CP/M 2.2 and BASIC on disc, two drives"),
        ModelInfo(4, "NewBrain A", "No TV output: the 16-character display, a window on the line being typed, is the whole screen"),
        ModelInfo(5, "NewBrain AD + Datapack", "GFG's Datapack: its loader (OPEN#1,10 then LOAD#1 for its menu), Directory II and Chess 2, 8K of RAM"),
        ModelInfo(6, "NewBrain AD + MicroPage", "GFG's MicroPage: its menu, HiSoft Devpac 3.2, Typing Master and the terminal, 8K of RAM"),
        ModelInfo(7, "NewBrain AD + PI box", "The NBUG PI box: its EPROM's devices (serial memory 20, Centronics 21 and more) and 8K of battery-backed RAM"))
    // Tapes: a ZIP of a tape's files (with its _dir.txt), passed on as .nbt, or one file (.bas, .dat).
    override val fileTypes = setOf("nbt", "bas", "dat", "td0", "imd", "dsk")
    private val layoutA by lazy { NewBrainLayout.layout.rebranded(Themes.GRUNDY_NEWBRAIN.copy(brandAccent = "NewBrain A")) }
    override fun layoutFor(model: Int) = if (model == 4) layoutA else NewBrainLayout.layout
    override fun physicalKey(keyCode: Int, model: Int): IntArray? = when (keyCode) {
        KeyEvent.KEYCODE_ENTER, KeyEvent.KEYCODE_NUMPAD_ENTER -> intArrayOf(NewBrainLayout.NEWLINE)
        KeyEvent.KEYCODE_SPACE -> intArrayOf(NewBrainLayout.SPACE)
        KeyEvent.KEYCODE_SHIFT_LEFT, KeyEvent.KEYCODE_SHIFT_RIGHT -> intArrayOf(NewBrainLayout.SHIFT)
        KeyEvent.KEYCODE_CTRL_LEFT, KeyEvent.KEYCODE_CTRL_RIGHT -> intArrayOf(NewBrainLayout.CONTROL)
        KeyEvent.KEYCODE_ALT_LEFT -> intArrayOf(NewBrainLayout.GRAPHICS)
        KeyEvent.KEYCODE_ESCAPE -> intArrayOf(NewBrainLayout.STOP)
        KeyEvent.KEYCODE_DEL -> intArrayOf(NewBrainLayout.LEFT)
        KeyEvent.KEYCODE_INSERT -> intArrayOf(NewBrainLayout.INSERT)
        KeyEvent.KEYCODE_MOVE_HOME -> intArrayOf(NewBrainLayout.HOME)
        KeyEvent.KEYCODE_DPAD_UP -> intArrayOf(NewBrainLayout.UP)
        KeyEvent.KEYCODE_DPAD_DOWN -> intArrayOf(NewBrainLayout.DOWN)
        KeyEvent.KEYCODE_DPAD_LEFT -> intArrayOf(NewBrainLayout.LEFT)
        KeyEvent.KEYCODE_DPAD_RIGHT -> intArrayOf(NewBrainLayout.RIGHT)
        else -> byLabel(keyCode, NewBrainLayout.layout)
    }
    /** A NewBrain tape file: blocks of 00, a 16-bit length, the data and a 12-byte trailer, the first naming the file. */
    fun isTapeFile(d: ByteArray): Boolean {
        if (d.size < 16 || d.size > 1_000_000 || d[0] != 0.toByte()) return false
        val n = (d[1].toInt() and 0xFF) or ((d[2].toInt() and 0xFF) shl 8)
        if (n == 0 || n > 64 || 3 + n + 12 > d.size) return false
        for (i in 3 until 3 + n) if ((d[i].toInt() and 0xFF) !in 0x20..0x7E) return false
        return true
    }

    override fun defaultAction(b: PadButton) = when (b) {
        PadButton.B -> "key:${NewBrainLayout.SPACE}"
        PadButton.X -> "key:${NewBrainLayout.NEWLINE}"
        PadButton.Y -> "key:${NewBrainLayout.STOP}"
        else -> commonDefault(b)
    }
}

object AltairProfile : MachineProfile() {
    override val family = "altair"
    override val nativeId = NativeMachine.ALTAIR
    override val familyName = "Altair 8800 and IMSAI 8080"
    // No ROMs: the front panel starts them. The disc boot loader at FF00h is the emulator's own.
    override val roms = emptyList<String>()
    override val models = listOf(
        ModelInfo(1, "Altair 8800", "8080, 64K, front panel; terminal on an 88-2SIO, 8-inch drives on an 88-DCDD: CP/M and Altair BASIC from .DSK; North Star DOS from .NSI"),
        ModelInfo(2, "IMSAI 8080", "8080, 64K, front panel with programmed output lights; the same terminal and Altair disc cards"))
    // .DSK disc images (8-inch or minidisk), North Star discs (.NSI), Intel HEX, and binaries loaded at 0000h.
    override val fileTypes = setOf("dsk", "nsi", "tap", "hex", "ihx", "bin")
    override fun layoutFor(model: Int) = if (model == 2) AltairLayout.imsaiTerminal else AltairLayout.altairTerminal
    // "Classic": the front panel's switches
    override fun classicLayoutFor(model: Int) = if (model == 2) AltairLayout.imsaiPanel else AltairLayout.altairPanel
    override fun physicalKey(keyCode: Int, model: Int): IntArray? = when (keyCode) {
        KeyEvent.KEYCODE_ENTER, KeyEvent.KEYCODE_NUMPAD_ENTER -> intArrayOf(AltairLayout.RETURN)
        KeyEvent.KEYCODE_SPACE -> intArrayOf(AltairLayout.SPACE)
        KeyEvent.KEYCODE_SHIFT_LEFT, KeyEvent.KEYCODE_SHIFT_RIGHT -> intArrayOf(AltairLayout.SHIFT)
        KeyEvent.KEYCODE_CTRL_LEFT, KeyEvent.KEYCODE_CTRL_RIGHT -> intArrayOf(AltairLayout.CTRL)
        KeyEvent.KEYCODE_CAPS_LOCK -> intArrayOf(AltairLayout.CAPS)
        KeyEvent.KEYCODE_ESCAPE -> intArrayOf(AltairLayout.ESC)
        KeyEvent.KEYCODE_TAB -> intArrayOf(AltairLayout.TAB)
        KeyEvent.KEYCODE_DEL -> intArrayOf(AltairLayout.BACKSPACE)
        KeyEvent.KEYCODE_FORWARD_DEL -> intArrayOf(AltairLayout.DELETE)
        KeyEvent.KEYCODE_DPAD_UP -> intArrayOf(AltairLayout.UP)
        KeyEvent.KEYCODE_DPAD_DOWN -> intArrayOf(AltairLayout.DOWN)
        KeyEvent.KEYCODE_DPAD_LEFT -> intArrayOf(AltairLayout.LEFT)
        KeyEvent.KEYCODE_DPAD_RIGHT -> intArrayOf(AltairLayout.RIGHT)
        KeyEvent.KEYCODE_MINUS -> intArrayOf('-'.code)
        KeyEvent.KEYCODE_EQUALS -> intArrayOf('='.code)
        KeyEvent.KEYCODE_GRAVE -> intArrayOf('`'.code)
        KeyEvent.KEYCODE_LEFT_BRACKET -> intArrayOf('['.code)
        KeyEvent.KEYCODE_RIGHT_BRACKET -> intArrayOf(']'.code)
        KeyEvent.KEYCODE_BACKSLASH -> intArrayOf('\\'.code)
        KeyEvent.KEYCODE_SEMICOLON -> intArrayOf(';'.code)
        KeyEvent.KEYCODE_APOSTROPHE -> intArrayOf('\''.code)
        KeyEvent.KEYCODE_COMMA -> intArrayOf(','.code)
        KeyEvent.KEYCODE_PERIOD -> intArrayOf('.'.code)
        KeyEvent.KEYCODE_SLASH -> intArrayOf('/'.code)
        else -> byLabel(keyCode, AltairLayout.altairTerminal)
    }
    override fun defaultAction(b: PadButton) = when (b) {
        PadButton.A -> "key:${AltairLayout.RETURN}"
        PadButton.B -> "key:${AltairLayout.BACKSPACE}"
        PadButton.X -> "key:${AltairLayout.ESC}"
        PadButton.Y -> "key:${AltairLayout.CTRL_C}"
        else -> commonDefault(b)
    }
    // the cursor keys, or the Dazzler's D+7A joystick (the machine's own: no keys)
    override val joystickTypes = listOf(JoystickType.BBC_CURSOR, JoystickType.BBC_ANALOGUE)
    override fun joystickKeys(type: JoystickType, bits: Int): List<Int> = if (type != JoystickType.BBC_CURSOR) emptyList() else buildList {
        if (bits and NativeMachine.JOY_UP != 0) add(AltairLayout.UP)
        if (bits and NativeMachine.JOY_DOWN != 0) add(AltairLayout.DOWN)
        if (bits and NativeMachine.JOY_LEFT != 0) add(AltairLayout.LEFT)
        if (bits and NativeMachine.JOY_RIGHT != 0) add(AltairLayout.RIGHT)
        if (bits and NativeMachine.JOY_FIRE != 0) add(AltairLayout.RETURN)
    }

    /**
     * A MITS tape (Altair BASIC and its kind): records of 3Ch, a count, the address, the bytes and a
     * checksum that adds up, ending in a 78h record. (A 3Ch whose checksum doesn't add up is the
     * loader's own code: passed over.)
     */
    fun isMitsTape(d: ByteArray): Boolean {
        // Records that follow one another, nothing but nulls between, to the 78 that starts the program. (One alone
        // proves nothing: a 3C with the right sum after it turns up by chance in any long file.)
        fun at(p: Int) = d[p].toInt() and 0xFF
        fun record(p: Int): Int {
            if (p + 4 >= d.size || at(p) != 0x3C) return 0
            val n = at(p + 1).let { if (it == 0) 256 else it }
            if (p + 4 + n >= d.size) return 0
            var sum = at(p + 2) + at(p + 3)
            for (k in 0 until n) sum += at(p + 4 + k)
            return if ((sum and 0xFF) == at(p + 4 + n)) 5 + n else 0
        }
        for (start in d.indices) {
            var records = 0
            var p = start
            while (true) {
                val n = record(p)
                if (n == 0) break
                p += n
                while (p < d.size && d[p] == 0.toByte()) p++
                if (records >= 2 && p + 2 < d.size && at(p) == 0x78) return true
                records++
            }
        }
        return false
    }

    /** An Altair disc image: 77 tracks of 32 sectors of 137 bytes, or the minidisk's 35 of 16 (give or take 4K). */
    fun isAltairDisk(size: Int) = size in (337568 - 4096)..(337568 + 4096) || size in (76720 - 4096)..(76720 + 4096)
}

object Sol20Profile : MachineProfile() {
    override val family = "sol20"
    override val nativeId = NativeMachine.SOL20
    override val familyName = "Processor Technology Sol-20"
    // The personality modules SOLOS and DPMON (2K each), then the 6574 and 6575 character ROMs.
    override val roms = listOf("sol20.rom")
    override val models = listOf(
        ModelInfo(1, "Sol-20 (SOLOS)", "8080, 48K, 64 x 16 screen, SOLOS: games and BASIC from tape (.SVT) or ENT files, North Star DOS and CP/M (.NSI) and PTDOS on the Helios (.SVH) from disc"),
        ModelInfo(2, "Sol-20 (DPMON)", "The same Sol with the DPMON monitor"))
    // (.svz: a ZIP of a tape and the ENT files its F lines name, as the app passes it on;
    // .nsi: North Star discs, on its controller at E800h; .svh and .raw: Helios discs,
    // Solace's and Catweasel captures)
    override val fileTypes = setOf("svt", "svz", "ent", "hex", "nsi", "svh", "raw")
    /** A Catweasel capture of a Helios disc: "HELIOS raw" after any comment lines. */
    fun isHeliosRaw(d: ByteArray): Boolean {
        var i = 0
        while (i < d.size && i < 4096) {
            if (d[i] == '#'.code.toByte()) { while (i < d.size && d[i] != '\n'.code.toByte()) i++; i++; continue }
            return d.size - i >= 10 && String(d, i, 10, Charsets.ISO_8859_1) == "HELIOS raw"
        }
        return false
    }
    override fun layoutFor(model: Int) = Sol20Layout.layout
    override fun physicalKey(keyCode: Int, model: Int): IntArray? = when (keyCode) {
        KeyEvent.KEYCODE_ENTER, KeyEvent.KEYCODE_NUMPAD_ENTER -> intArrayOf(Sol20Layout.RETURN)
        KeyEvent.KEYCODE_SPACE -> intArrayOf(Sol20Layout.SPACE)
        KeyEvent.KEYCODE_SHIFT_LEFT, KeyEvent.KEYCODE_SHIFT_RIGHT -> intArrayOf(Sol20Layout.SHIFT)
        KeyEvent.KEYCODE_CTRL_LEFT, KeyEvent.KEYCODE_CTRL_RIGHT -> intArrayOf(Sol20Layout.CTRL)
        KeyEvent.KEYCODE_CAPS_LOCK -> intArrayOf(Sol20Layout.UPPER)
        KeyEvent.KEYCODE_ESCAPE -> intArrayOf(Sol20Layout.ESC)
        KeyEvent.KEYCODE_TAB -> intArrayOf(Sol20Layout.TAB)
        KeyEvent.KEYCODE_DEL -> intArrayOf(Sol20Layout.BACKSPACE)
        KeyEvent.KEYCODE_FORWARD_DEL -> intArrayOf(Sol20Layout.DELETE)
        KeyEvent.KEYCODE_MOVE_HOME -> intArrayOf(Sol20Layout.HOME)
        KeyEvent.KEYCODE_F1 -> intArrayOf(Sol20Layout.MODE)
        KeyEvent.KEYCODE_F2 -> intArrayOf(Sol20Layout.CLEAR)
        KeyEvent.KEYCODE_DPAD_UP -> intArrayOf(Sol20Layout.UP)
        KeyEvent.KEYCODE_DPAD_DOWN -> intArrayOf(Sol20Layout.DOWN)
        KeyEvent.KEYCODE_DPAD_LEFT -> intArrayOf(Sol20Layout.LEFT)
        KeyEvent.KEYCODE_DPAD_RIGHT -> intArrayOf(Sol20Layout.RIGHT)
        KeyEvent.KEYCODE_MINUS -> intArrayOf('-'.code)
        KeyEvent.KEYCODE_EQUALS -> intArrayOf('='.code)
        KeyEvent.KEYCODE_LEFT_BRACKET -> intArrayOf('['.code)
        KeyEvent.KEYCODE_RIGHT_BRACKET -> intArrayOf(']'.code)
        KeyEvent.KEYCODE_BACKSLASH -> intArrayOf('\\'.code)
        KeyEvent.KEYCODE_SEMICOLON -> intArrayOf(';'.code)
        KeyEvent.KEYCODE_APOSTROPHE -> intArrayOf('\''.code)
        KeyEvent.KEYCODE_COMMA -> intArrayOf(','.code)
        KeyEvent.KEYCODE_PERIOD -> intArrayOf('.'.code)
        KeyEvent.KEYCODE_SLASH -> intArrayOf('/'.code)
        else -> byLabel(keyCode, Sol20Layout.layout)
    }
    override fun defaultAction(b: PadButton) = when (b) {
        PadButton.A -> "key:${Sol20Layout.RETURN}"
        PadButton.B -> "key:${Sol20Layout.SPACE}"
        PadButton.X -> "key:${Sol20Layout.MODE}"
        PadButton.Y -> "key:${'Y'.code}"
        else -> commonDefault(b)
    }
    // The Sol's games steer with 8, 2, 4 and 6 (the numeric pad's arrows)
    override val joystickTypes = listOf(JoystickType.BBC_CURSOR)
    override fun joystickKeys(type: JoystickType, bits: Int): List<Int> = buildList {
        if (bits and NativeMachine.JOY_UP != 0) add('8'.code)
        if (bits and NativeMachine.JOY_DOWN != 0) add('2'.code)
        if (bits and NativeMachine.JOY_LEFT != 0) add('4'.code)
        if (bits and NativeMachine.JOY_RIGHT != 0) add('6'.code)
        if (bits and NativeMachine.JOY_FIRE != 0) add(Sol20Layout.SPACE)
    }
}

object SorcererProfile : MachineProfile() {
    override val family = "sorcerer"
    override val nativeId = NativeMachine.SORCERER
    override val familyName = "Exidy Sorcerer"
    // The monitor (4K), characters (1K), disc boot ROM (1K), then the BASIC, Word Processor and Development PACs (8K each).
    override val roms = listOf("sorcerer.rom")
    override val models = listOf(
        ModelInfo(1, "Sorcerer (BASIC)", "Z80, 48K, 64 x 30 screen with your own characters, the BASIC ROM PAC; tapes, and CP/M from Micropolis discs"),
        ModelInfo(2, "Sorcerer (Word Processor)", "The same computer with the Word Processor PAC"),
        ModelInfo(3, "Sorcerer (Development PAC)", "The same computer with the Z80 Development PAC: assembler and debugger"),
        ModelInfo(4, "Sorcerer (no ROM PAC)", "The same computer starting in its monitor"))
    override val fileTypes = setOf("tape", "snp", "dsk", "bin", "rom")
    /** A Micropolis disc image: 77 tracks of 16 sectors of 270 bytes. */
    fun isDisc(size: Int) = size == 332640
    /** A .BIN program: 7 bytes, its name, 1Ah, then where it starts and ends, which its length must agree with. */
    fun isProgram(d: ByteArray): Boolean {
        val i = (7 until minOf(d.size, 40)).firstOrNull { d[it] == 0x1A.toByte() } ?: return false
        if (i + 8 > d.size) return false
        fun w(k: Int) = (d[k].toInt() and 0xFF) or ((d[k + 1].toInt() and 0xFF) shl 8)
        return w(i + 5) >= w(i + 3) && w(i + 5) - w(i + 3) in (d.size - i - 7 - 128)..(d.size - i - 7)
    }
    override fun layoutFor(model: Int) = SorcererLayout.layout
    private val pad = mapOf(
        KeyEvent.KEYCODE_NUMPAD_0 to 104, KeyEvent.KEYCODE_NUMPAD_1 to 105, KeyEvent.KEYCODE_NUMPAD_2 to 113, KeyEvent.KEYCODE_NUMPAD_3 to 124,
        KeyEvent.KEYCODE_NUMPAD_4 to 106, KeyEvent.KEYCODE_NUMPAD_5 to 114, KeyEvent.KEYCODE_NUMPAD_6 to 115, KeyEvent.KEYCODE_NUMPAD_7 to 108,
        KeyEvent.KEYCODE_NUMPAD_8 to 107, KeyEvent.KEYCODE_NUMPAD_9 to 116, KeyEvent.KEYCODE_NUMPAD_DOT to 112, KeyEvent.KEYCODE_NUMPAD_ADD to 96,
        KeyEvent.KEYCODE_NUMPAD_SUBTRACT to 99, KeyEvent.KEYCODE_NUMPAD_MULTIPLY to 97, KeyEvent.KEYCODE_NUMPAD_DIVIDE to 98)
    override fun physicalKey(keyCode: Int, model: Int): IntArray? = when (keyCode) {
        KeyEvent.KEYCODE_ENTER, KeyEvent.KEYCODE_NUMPAD_ENTER -> intArrayOf(SorcererLayout.RETURN)
        KeyEvent.KEYCODE_SPACE -> intArrayOf(SorcererLayout.SPACE)
        KeyEvent.KEYCODE_SHIFT_LEFT, KeyEvent.KEYCODE_SHIFT_RIGHT -> intArrayOf(SorcererLayout.SHIFT)
        KeyEvent.KEYCODE_CTRL_LEFT, KeyEvent.KEYCODE_CTRL_RIGHT -> intArrayOf(SorcererLayout.CTRL)
        KeyEvent.KEYCODE_ALT_LEFT, KeyEvent.KEYCODE_ALT_RIGHT -> intArrayOf(SorcererLayout.GRAPHIC)
        KeyEvent.KEYCODE_CAPS_LOCK -> intArrayOf(SorcererLayout.LOCK)
        KeyEvent.KEYCODE_ESCAPE -> intArrayOf(SorcererLayout.SEL)
        KeyEvent.KEYCODE_TAB -> intArrayOf(SorcererLayout.TAB)
        KeyEvent.KEYCODE_DEL, KeyEvent.KEYCODE_FORWARD_DEL -> intArrayOf(SorcererLayout.SHIFT, SorcererLayout.RUB)     // RUB
        KeyEvent.KEYCODE_MOVE_HOME -> intArrayOf(SorcererLayout.CLEAR)
        KeyEvent.KEYCODE_F1 -> intArrayOf(SorcererLayout.GRAPHIC)
        KeyEvent.KEYCODE_F2 -> intArrayOf(SorcererLayout.REPEAT)
        KeyEvent.KEYCODE_F3 -> intArrayOf(SorcererLayout.LINEFEED)
        KeyEvent.KEYCODE_F4 -> intArrayOf(SorcererLayout.STOP)
        KeyEvent.KEYCODE_F12 -> intArrayOf(SorcererLayout.RESET)
        // the numeric pad's arrows
        KeyEvent.KEYCODE_DPAD_UP -> intArrayOf(107)
        KeyEvent.KEYCODE_DPAD_DOWN -> intArrayOf(113)
        KeyEvent.KEYCODE_DPAD_LEFT -> intArrayOf(106)
        KeyEvent.KEYCODE_DPAD_RIGHT -> intArrayOf(115)
        KeyEvent.KEYCODE_MINUS -> intArrayOf(92)
        KeyEvent.KEYCODE_EQUALS -> intArrayOf(123)
        KeyEvent.KEYCODE_LEFT_BRACKET -> intArrayOf(83)
        KeyEvent.KEYCODE_RIGHT_BRACKET -> intArrayOf(82)
        KeyEvent.KEYCODE_BACKSLASH -> intArrayOf(80)
        KeyEvent.KEYCODE_SEMICOLON -> intArrayOf(74)
        KeyEvent.KEYCODE_APOSTROPHE -> intArrayOf(84)                                  // : and *
        KeyEvent.KEYCODE_GRAVE -> intArrayOf(81)                                       // @
        KeyEvent.KEYCODE_COMMA -> intArrayOf(64)
        KeyEvent.KEYCODE_PERIOD -> intArrayOf(73)
        KeyEvent.KEYCODE_SLASH -> intArrayOf(72)
        else -> pad[keyCode]?.let { intArrayOf(it) } ?: byLabel(keyCode, SorcererLayout.layout)
    }
    override fun defaultAction(b: PadButton) = when (b) {
        PadButton.A -> "key:${SorcererLayout.RETURN}"
        PadButton.B -> "key:${SorcererLayout.SPACE}"
        PadButton.X -> "key:${SorcererLayout.GRAPHIC}"
        PadButton.Y -> "key:${SorcererLayout.SEL}"
        else -> commonDefault(b)
    }
    // There's no joystick: games steer with the numeric pad's 8, 2, 4 and 6
    override val joystickTypes = listOf(JoystickType.BBC_CURSOR)
    override fun joystickKeys(type: JoystickType, bits: Int): List<Int> = buildList {
        if (bits and NativeMachine.JOY_UP != 0) add(107)
        if (bits and NativeMachine.JOY_DOWN != 0) add(113)
        if (bits and NativeMachine.JOY_LEFT != 0) add(106)
        if (bits and NativeMachine.JOY_RIGHT != 0) add(115)
        if (bits and NativeMachine.JOY_FIRE != 0) add(SorcererLayout.SPACE)
    }
}

object Zx81Profile : MachineProfile() {
    override val family = "zx81"
    override val nativeId = NativeMachine.ZX81
    override val familyName = "ZX81"
    override val roms = listOf("zx81.rom")
    override val models = listOf(
        ModelInfo(16, "ZX81 + 16K RAM pack", "runs nearly everything"),
        ModelInfo(1, "ZX81 1K", "the bare machine, for 1K games"),
    )
    override val fileTypes = setOf("p", "81", "p81")
    override fun layoutFor(model: Int) = Zx81Layout.layout
    override val joystickTypes = listOf(JoystickType.CURSOR, JoystickType.QAOP)
    override fun joystickKeys(type: JoystickType, bits: Int) = SpectrumLayout.joystickKeys(type, bits)
    override fun physicalKey(keyCode: Int, model: Int): IntArray? = when (keyCode) {
        KeyEvent.KEYCODE_ENTER, KeyEvent.KEYCODE_NUMPAD_ENTER -> intArrayOf(Zx81Layout.NEWLINE)
        KeyEvent.KEYCODE_SPACE -> intArrayOf(Zx81Layout.SPACE)
        KeyEvent.KEYCODE_SHIFT_LEFT, KeyEvent.KEYCODE_SHIFT_RIGHT -> intArrayOf(Zx81Layout.SHIFT)
        KeyEvent.KEYCODE_DEL -> intArrayOf(Zx81Layout.SHIFT, 20)                 // RUBOUT
        KeyEvent.KEYCODE_PERIOD -> intArrayOf(Zx81Layout.DOT)
        KeyEvent.KEYCODE_COMMA -> intArrayOf(Zx81Layout.SHIFT, Zx81Layout.DOT)
        KeyEvent.KEYCODE_DPAD_LEFT -> intArrayOf(Zx81Layout.SHIFT, 19)
        KeyEvent.KEYCODE_DPAD_DOWN -> intArrayOf(Zx81Layout.SHIFT, 24)
        KeyEvent.KEYCODE_DPAD_UP -> intArrayOf(Zx81Layout.SHIFT, 23)
        KeyEvent.KEYCODE_DPAD_RIGHT -> intArrayOf(Zx81Layout.SHIFT, 22)
        else -> byLabel(keyCode, Zx81Layout.layout)
    }
    override fun defaultAction(b: PadButton) = when (b) {
        PadButton.B -> "key:${Zx81Layout.SPACE}"
        PadButton.X -> "key:${Zx81Layout.NEWLINE}"
        PadButton.Y -> "key:${Zx81Layout.DOT}"
        else -> commonDefault(b)
    }
}

object AtariProfile : MachineProfile() {
    override val family = "atari800"
    override val nativeId = NativeMachine.ATARI
    override val familyName = "Atari 800XL"
    override val roms = listOf("atarixl.rom", "ataribas.rom")
    override val models = listOf(ModelInfo(64, "Atari 800XL", "64K, PAL; ATR, XEX, CAS and cartridges"))
    override val fileTypes = setOf("atr", "xex", "com", "exe", "cas", "car", "rom")
    override fun layoutFor(model: Int) = AtariLayout.layout
    override fun physicalKey(keyCode: Int, model: Int): IntArray? = when (keyCode) {
        KeyEvent.KEYCODE_ENTER, KeyEvent.KEYCODE_NUMPAD_ENTER -> intArrayOf(AtariLayout.RETURN)
        KeyEvent.KEYCODE_SPACE -> intArrayOf(AtariLayout.SPACE)
        KeyEvent.KEYCODE_SHIFT_LEFT, KeyEvent.KEYCODE_SHIFT_RIGHT -> intArrayOf(AtariLayout.SHIFT)
        KeyEvent.KEYCODE_CTRL_LEFT, KeyEvent.KEYCODE_CTRL_RIGHT -> intArrayOf(AtariLayout.CTRL)
        KeyEvent.KEYCODE_DEL -> intArrayOf(0x34)
        KeyEvent.KEYCODE_ESCAPE -> intArrayOf(0x1C)
        KeyEvent.KEYCODE_TAB -> intArrayOf(0x2C)
        KeyEvent.KEYCODE_CAPS_LOCK -> intArrayOf(0x3C)
        KeyEvent.KEYCODE_COMMA -> intArrayOf(0x20)
        KeyEvent.KEYCODE_PERIOD -> intArrayOf(0x22)
        KeyEvent.KEYCODE_SLASH -> intArrayOf(0x26)
        KeyEvent.KEYCODE_SEMICOLON -> intArrayOf(0x02)
        KeyEvent.KEYCODE_MINUS -> intArrayOf(0x0E)
        KeyEvent.KEYCODE_EQUALS -> intArrayOf(0x0F)
        KeyEvent.KEYCODE_DPAD_UP -> intArrayOf(AtariLayout.CTRL, 0x0E)
        KeyEvent.KEYCODE_DPAD_DOWN -> intArrayOf(AtariLayout.CTRL, 0x0F)
        KeyEvent.KEYCODE_DPAD_LEFT -> intArrayOf(AtariLayout.CTRL, 0x06)
        KeyEvent.KEYCODE_DPAD_RIGHT -> intArrayOf(AtariLayout.CTRL, 0x07)
        KeyEvent.KEYCODE_F1 -> intArrayOf(AtariLayout.HELP)
        KeyEvent.KEYCODE_F2 -> intArrayOf(AtariLayout.START)
        KeyEvent.KEYCODE_F3 -> intArrayOf(AtariLayout.SELECT)
        KeyEvent.KEYCODE_F4 -> intArrayOf(AtariLayout.OPTION)
        KeyEvent.KEYCODE_F5 -> intArrayOf(AtariLayout.RESET)
        KeyEvent.KEYCODE_BREAK -> intArrayOf(AtariLayout.BREAK)
        else -> byLabel(keyCode, AtariLayout.layout)
    }
    override fun defaultAction(b: PadButton) = when (b) {
        PadButton.B -> "key:${AtariLayout.START}"
        PadButton.X -> "key:${AtariLayout.SELECT}"
        PadButton.Y -> "key:${AtariLayout.SPACE}"
        else -> commonDefault(b)
    }
}

object ElectronProfile : MachineProfile() {
    override val family = "electron"
    override val nativeId = NativeMachine.ELECTRON
    override val familyName = "Acorn Electron"
    override val roms = listOf("electron-os100.rom", "bbc-basic2.rom", "electron-adfs.rom", "electron-dfs.rom", "electron-plus1.rom", "electron-adfs113.rom", "electron-adfs115.rom", "electron-dfs200.rom")
    override val models = listOf(ModelInfo(1, "Acorn Electron", "32K; UEF tapes"))
    override val fileTypes = setOf("uef", "ssd", "dsd", "adf", "adl")
    override fun layoutFor(model: Int) = ElectronLayout.layout
    override val joystickTypes = listOf(JoystickType.BBC_ZX_RETURN, JoystickType.BBC_ZX_SPACE, JoystickType.BBC_CURSOR, JoystickType.BBC_ANALOGUE)
    override fun joystickKeys(type: JoystickType, bits: Int): List<Int> {
        val (up, down, left, right, fire) = when (type) {
            JoystickType.BBC_ZX_RETURN -> listOf(10, 15, 51, 47, ElectronLayout.RETURN)
            JoystickType.BBC_ZX_SPACE -> listOf(10, 15, 51, 47, ElectronLayout.SPACE)
            JoystickType.BBC_CURSOR -> listOf(9, 5, 4, 0, ElectronLayout.SPACE)
            else -> return emptyList()
        }
        val keys = ArrayList<Int>(5)
        if (bits and NativeMachine.JOY_UP != 0) keys += up
        if (bits and NativeMachine.JOY_DOWN != 0) keys += down
        if (bits and NativeMachine.JOY_LEFT != 0) keys += left
        if (bits and NativeMachine.JOY_RIGHT != 0) keys += right
        if (bits and NativeMachine.JOY_FIRE != 0) keys += fire
        return keys
    }
    override fun physicalKey(keyCode: Int, model: Int): IntArray? = when (keyCode) {
        KeyEvent.KEYCODE_ENTER, KeyEvent.KEYCODE_NUMPAD_ENTER -> intArrayOf(ElectronLayout.RETURN)
        KeyEvent.KEYCODE_SPACE -> intArrayOf(ElectronLayout.SPACE)
        KeyEvent.KEYCODE_SHIFT_LEFT, KeyEvent.KEYCODE_SHIFT_RIGHT -> intArrayOf(ElectronLayout.SHIFT)
        KeyEvent.KEYCODE_CTRL_LEFT, KeyEvent.KEYCODE_CTRL_RIGHT -> intArrayOf(ElectronLayout.CTRL)
        KeyEvent.KEYCODE_ESCAPE -> intArrayOf(ElectronLayout.ESCAPE)
        KeyEvent.KEYCODE_DEL -> intArrayOf(7)
        KeyEvent.KEYCODE_CAPS_LOCK -> intArrayOf(ElectronLayout.FUNC)
        KeyEvent.KEYCODE_DPAD_UP -> intArrayOf(9)
        KeyEvent.KEYCODE_DPAD_DOWN -> intArrayOf(5)
        KeyEvent.KEYCODE_DPAD_LEFT -> intArrayOf(4)
        KeyEvent.KEYCODE_DPAD_RIGHT -> intArrayOf(0)
        KeyEvent.KEYCODE_MINUS -> intArrayOf(8)
        KeyEvent.KEYCODE_SEMICOLON -> intArrayOf(14)
        KeyEvent.KEYCODE_COMMA -> intArrayOf(23)
        KeyEvent.KEYCODE_PERIOD -> intArrayOf(19)
        KeyEvent.KEYCODE_SLASH -> intArrayOf(15)
        KeyEvent.KEYCODE_F12 -> intArrayOf(ElectronLayout.BREAK)
        else -> byLabel(keyCode, ElectronLayout.layout)
    }
    override fun defaultAction(b: PadButton) = when (b) {
        PadButton.B -> "key:${ElectronLayout.SPACE}"
        PadButton.X -> "key:${ElectronLayout.RETURN}"
        PadButton.Y -> "key:${ElectronLayout.ESCAPE}"
        else -> commonDefault(b)
    }
}

object Plus4Profile : MachineProfile() {
    override val family = "plus4"
    override val nativeId = NativeMachine.PLUS4
    override val familyName = "Commodore 16 / Plus/4"
    override val roms = listOf("plus4-basic.rom", "plus4-kernal.rom", "plus4-3plus1-lo.rom", "plus4-3plus1-hi.rom")
    override val models = listOf(
        ModelInfo(4, "Commodore Plus/4", "64K with the 3-plus-1 software; PRG, T64 and D64"),
        ModelInfo(16, "Commodore 16", "16K; for C16 games"),
    )
    override val fileTypes = setOf("prg", "p00", "t64", "d64")
    override fun layoutFor(model: Int) = if (model == 16) Plus4Layout.c16 else Plus4Layout.plus4
    override fun physicalKey(keyCode: Int, model: Int): IntArray? = when (keyCode) {
        KeyEvent.KEYCODE_ENTER, KeyEvent.KEYCODE_NUMPAD_ENTER -> intArrayOf(Plus4Layout.RETURN)
        KeyEvent.KEYCODE_SPACE -> intArrayOf(Plus4Layout.SPACE)
        KeyEvent.KEYCODE_SHIFT_LEFT, KeyEvent.KEYCODE_SHIFT_RIGHT -> intArrayOf(Plus4Layout.SHIFT)
        KeyEvent.KEYCODE_CTRL_LEFT, KeyEvent.KEYCODE_CTRL_RIGHT -> intArrayOf(Plus4Layout.CTRL)
        KeyEvent.KEYCODE_ALT_LEFT, KeyEvent.KEYCODE_ALT_RIGHT -> intArrayOf(Plus4Layout.CBM)
        KeyEvent.KEYCODE_ESCAPE -> intArrayOf(Plus4Layout.ESC)
        KeyEvent.KEYCODE_TAB -> intArrayOf(Plus4Layout.STOP)
        KeyEvent.KEYCODE_DEL -> intArrayOf(0)
        KeyEvent.KEYCODE_MOVE_HOME -> intArrayOf(57)
        KeyEvent.KEYCODE_F1 -> intArrayOf(4)
        KeyEvent.KEYCODE_F2 -> intArrayOf(5)
        KeyEvent.KEYCODE_F3 -> intArrayOf(6)
        KeyEvent.KEYCODE_F4 -> intArrayOf(3)
        KeyEvent.KEYCODE_DPAD_UP -> intArrayOf(Plus4Layout.UP)
        KeyEvent.KEYCODE_DPAD_DOWN -> intArrayOf(Plus4Layout.DOWN)
        KeyEvent.KEYCODE_DPAD_LEFT -> intArrayOf(Plus4Layout.LEFT)
        KeyEvent.KEYCODE_DPAD_RIGHT -> intArrayOf(Plus4Layout.RIGHT)
        KeyEvent.KEYCODE_F12 -> intArrayOf(Plus4Layout.RESET)
        else -> byLabel(keyCode, Plus4Layout.plus4)
    }
    override fun defaultAction(b: PadButton) = when (b) {
        PadButton.B -> "key:${Plus4Layout.SPACE}"
        PadButton.X -> "key:${Plus4Layout.RETURN}"
        PadButton.Y -> "key:${Plus4Layout.F1}"
        else -> commonDefault(b)
    }
}

object Victor9kProfile : MachineProfile() {
    override val family = "victor9k"
    override val nativeId = NativeMachine.VICTOR9K
    override val familyName = "Victor 9000"
    // BIOS, the floppy controller's GCR decode ROM and speed processor (8048), the keyboard's 8021.
    override val roms = listOf("victor9k-bios.rom", "victor9k-gcr.rom", "victor9k-scp.rom", "victor9k-kb.rom")
    override val models = listOf(ModelInfo(1, "Victor 9000 / Sirius 1", "512K; MS-DOS from a hard disk image or 1.2 MB floppies"))
    override val fileTypes = setOf("img", "hdd")
    override fun layoutFor(model: Int) = Victor9kLayout.layout
    override fun physicalKey(keyCode: Int, model: Int): IntArray? = when (keyCode) {
        KeyEvent.KEYCODE_ENTER -> intArrayOf(Victor9kLayout.RETURN)
        KeyEvent.KEYCODE_NUMPAD_ENTER -> intArrayOf(79)
        KeyEvent.KEYCODE_SPACE -> intArrayOf(Victor9kLayout.SPACE)
        KeyEvent.KEYCODE_SHIFT_LEFT -> intArrayOf(Victor9kLayout.LSHIFT)
        KeyEvent.KEYCODE_SHIFT_RIGHT -> intArrayOf(Victor9kLayout.RSHIFT)
        KeyEvent.KEYCODE_CTRL_LEFT, KeyEvent.KEYCODE_CTRL_RIGHT -> intArrayOf(102)
        KeyEvent.KEYCODE_ALT_LEFT, KeyEvent.KEYCODE_ALT_RIGHT -> intArrayOf(Victor9kLayout.ALT)
        KeyEvent.KEYCODE_ESCAPE -> intArrayOf(Victor9kLayout.ESC)
        KeyEvent.KEYCODE_DEL -> intArrayOf(56)
        KeyEvent.KEYCODE_FORWARD_DEL -> intArrayOf(64)
        KeyEvent.KEYCODE_INSERT -> intArrayOf(57)
        KeyEvent.KEYCODE_TAB -> intArrayOf(3)
        KeyEvent.KEYCODE_CAPS_LOCK -> intArrayOf(5)
        KeyEvent.KEYCODE_MOVE_HOME -> intArrayOf(0)
        KeyEvent.KEYCODE_DPAD_UP -> intArrayOf(Victor9kLayout.UP)
        KeyEvent.KEYCODE_DPAD_DOWN -> intArrayOf(Victor9kLayout.DOWN)
        KeyEvent.KEYCODE_DPAD_LEFT -> intArrayOf(Victor9kLayout.LEFT)
        KeyEvent.KEYCODE_DPAD_RIGHT -> intArrayOf(Victor9kLayout.RIGHT)
        KeyEvent.KEYCODE_MINUS -> intArrayOf(48)
        KeyEvent.KEYCODE_EQUALS -> intArrayOf(49)
        KeyEvent.KEYCODE_SEMICOLON -> intArrayOf(45)
        KeyEvent.KEYCODE_APOSTROPHE -> intArrayOf(52)
        KeyEvent.KEYCODE_COMMA -> intArrayOf(46)
        KeyEvent.KEYCODE_PERIOD -> intArrayOf(47)
        KeyEvent.KEYCODE_SLASH -> intArrayOf(54)
        KeyEvent.KEYCODE_LEFT_BRACKET, KeyEvent.KEYCODE_RIGHT_BRACKET -> intArrayOf(51)
        in KeyEvent.KEYCODE_F1..KeyEvent.KEYCODE_F10 -> intArrayOf(intArrayOf(100, 99, 98, 97, 96, 87, 86, 101, 83, 81)[keyCode - KeyEvent.KEYCODE_F1])
        else -> byLabel(keyCode, Victor9kLayout.layout)
    }
    override fun defaultAction(b: PadButton) = when (b) {
        PadButton.A -> "key:${Victor9kLayout.SPACE}"
        PadButton.B -> "key:${Victor9kLayout.RETURN}"
        PadButton.X -> "key:${Victor9kLayout.ESC}"
        PadButton.Y -> "key:100"
        else -> commonDefault(b)
    }
    // The d-pad drives the cursor keys (fire = SPACE).
    override val joystickTypes = listOf(JoystickType.BBC_CURSOR)
    override fun joystickKeys(type: JoystickType, bits: Int): List<Int> = buildList {
        if (bits and NativeMachine.JOY_UP != 0) add(Victor9kLayout.UP)
        if (bits and NativeMachine.JOY_DOWN != 0) add(Victor9kLayout.DOWN)
        if (bits and NativeMachine.JOY_LEFT != 0) add(Victor9kLayout.LEFT)
        if (bits and NativeMachine.JOY_RIGHT != 0) add(Victor9kLayout.RIGHT)
        if (bits and NativeMachine.JOY_FIRE != 0) add(Victor9kLayout.SPACE)
    }
}

object ApricotProfile : MachineProfile() {
    override val family = "apricot"
    override val nativeId = NativeMachine.APRICOT
    override val familyName = "Apricot PC"
    // The boot ROM (BIOS Ve009), its even and odd chips interleaved.
    override val roms = listOf("apricot-bios.rom")
    override val models = listOf(ModelInfo(1, "ACT Apricot PC / Xi", "768K, 8089 I/O processor, MicroScreen; MS-DOS from APRIDISK floppies or a Winchester"))
    override val fileTypes = setOf("dsk", "img", "hdd")
    override fun layoutFor(model: Int) = ApricotLayout.big
    override fun classicLayoutFor(model: Int) = ApricotLayout.layout
    override fun physicalKey(keyCode: Int, model: Int): IntArray? = when (keyCode) {
        KeyEvent.KEYCODE_ENTER -> intArrayOf(ApricotLayout.RETURN)
        KeyEvent.KEYCODE_NUMPAD_ENTER -> intArrayOf(96)
        KeyEvent.KEYCODE_SPACE -> intArrayOf(ApricotLayout.SPACE)
        KeyEvent.KEYCODE_SHIFT_LEFT -> intArrayOf(ApricotLayout.LSHIFT)
        KeyEvent.KEYCODE_SHIFT_RIGHT -> intArrayOf(ApricotLayout.RSHIFT)
        KeyEvent.KEYCODE_CTRL_LEFT, KeyEvent.KEYCODE_CTRL_RIGHT -> intArrayOf(ApricotLayout.CTRL)
        KeyEvent.KEYCODE_ESCAPE -> intArrayOf(ApricotLayout.ESC)
        KeyEvent.KEYCODE_DEL -> intArrayOf(ApricotLayout.BACKSPACE)
        KeyEvent.KEYCODE_FORWARD_DEL -> intArrayOf(ApricotLayout.DEL)
        KeyEvent.KEYCODE_INSERT -> intArrayOf(65)
        KeyEvent.KEYCODE_TAB -> intArrayOf(34)
        KeyEvent.KEYCODE_CAPS_LOCK -> intArrayOf(52)
        KeyEvent.KEYCODE_MOVE_HOME -> intArrayOf(47)
        KeyEvent.KEYCODE_SCROLL_LOCK -> intArrayOf(83)
        KeyEvent.KEYCODE_BREAK -> intArrayOf(ApricotLayout.STOP)
        KeyEvent.KEYCODE_DPAD_UP -> intArrayOf(ApricotLayout.UP)
        KeyEvent.KEYCODE_DPAD_DOWN -> intArrayOf(ApricotLayout.DOWN)
        KeyEvent.KEYCODE_DPAD_LEFT -> intArrayOf(ApricotLayout.LEFT)
        KeyEvent.KEYCODE_DPAD_RIGHT -> intArrayOf(ApricotLayout.RIGHT)
        KeyEvent.KEYCODE_MINUS -> intArrayOf(26)
        KeyEvent.KEYCODE_EQUALS -> intArrayOf(27)
        KeyEvent.KEYCODE_BACKSLASH -> intArrayOf(15)
        KeyEvent.KEYCODE_LEFT_BRACKET -> intArrayOf(45)
        KeyEvent.KEYCODE_RIGHT_BRACKET -> intArrayOf(46)
        KeyEvent.KEYCODE_SEMICOLON -> intArrayOf(62)
        KeyEvent.KEYCODE_APOSTROPHE -> intArrayOf(63)
        KeyEvent.KEYCODE_COMMA -> intArrayOf(78)
        KeyEvent.KEYCODE_PERIOD -> intArrayOf(79)
        KeyEvent.KEYCODE_SLASH -> intArrayOf(80)
        in KeyEvent.KEYCODE_F1..KeyEvent.KEYCODE_F6 -> intArrayOf(ApricotLayout.F1 + keyCode - KeyEvent.KEYCODE_F1)
        KeyEvent.KEYCODE_F7 -> intArrayOf(1)
        KeyEvent.KEYCODE_F8 -> intArrayOf(2)
        KeyEvent.KEYCODE_F9 -> intArrayOf(3)
        KeyEvent.KEYCODE_F10 -> intArrayOf(4)
        KeyEvent.KEYCODE_F11 -> intArrayOf(7)
        KeyEvent.KEYCODE_F12 -> intArrayOf(8)
        else -> byLabel(keyCode, ApricotLayout.layout)
    }
    override fun defaultAction(b: PadButton) = when (b) {
        PadButton.A -> "key:${ApricotLayout.SPACE}"
        PadButton.B -> "key:${ApricotLayout.RETURN}"
        PadButton.X -> "key:${ApricotLayout.ESC}"
        PadButton.Y -> "key:${ApricotLayout.F1}"
        else -> commonDefault(b)
    }
    override val joystickTypes = listOf(JoystickType.BBC_CURSOR)
    override fun joystickKeys(type: JoystickType, bits: Int): List<Int> = buildList {
        if (bits and NativeMachine.JOY_UP != 0) add(ApricotLayout.UP)
        if (bits and NativeMachine.JOY_DOWN != 0) add(ApricotLayout.DOWN)
        if (bits and NativeMachine.JOY_LEFT != 0) add(ApricotLayout.LEFT)
        if (bits and NativeMachine.JOY_RIGHT != 0) add(ApricotLayout.RIGHT)
        if (bits and NativeMachine.JOY_FIRE != 0) add(ApricotLayout.SPACE)
    }
}

object ArchimedesProfile : MachineProfile() {
    override val family = "archimedes"
    override val nativeId = NativeMachine.ARCHIMEDES
    override val familyName = "Acorn Archimedes"
    // RISC OS 3.11 (2 MB), then the clock chip's CMOS settings.
    override val roms = listOf("riscos311.rom", "archimedes-cmos.bin")
    override val models = listOf(ModelInfo(3000, "Acorn A3000", "ARM2, 4 MB, RISC OS 3.11; ADFS floppies (ADF, ADL) and an ST506 hard disc (HDF)"))
    override val fileTypes = setOf("adf", "adl", "hdf")
    override val hasMouse = true
    override val stickMouseByDefault = true
    override fun layoutFor(model: Int) = ArchimedesLayout.layout
    private val KEYS: Map<Int, Int> by lazy {
        val m = HashMap<Int, Int>()
        "QWERTYUIOP".forEachIndexed { i, ch -> m[KeyEvent.KEYCODE_A + (ch - 'A')] = 0x27 + i }
        "ASDFGHJKL".forEachIndexed { i, ch -> m[KeyEvent.KEYCODE_A + (ch - 'A')] = 0x3C + i }
        "ZXCVBNM".forEachIndexed { i, ch -> m[KeyEvent.KEYCODE_A + (ch - 'A')] = 0x4E + i }
        for (d in 1..9) m[KeyEvent.KEYCODE_0 + d] = 0x10 + d
        m[KeyEvent.KEYCODE_0] = 0x1A
        for (f in 0..11) m[KeyEvent.KEYCODE_F1 + f] = 0x01 + f
        m[KeyEvent.KEYCODE_ESCAPE] = ArchimedesLayout.ESC; m[KeyEvent.KEYCODE_GRAVE] = 0x10
        m[KeyEvent.KEYCODE_MINUS] = 0x1B; m[KeyEvent.KEYCODE_EQUALS] = 0x1C; m[KeyEvent.KEYCODE_DEL] = ArchimedesLayout.BACKSPACE
        m[KeyEvent.KEYCODE_INSERT] = ArchimedesLayout.INSERT; m[KeyEvent.KEYCODE_MOVE_HOME] = ArchimedesLayout.HOME
        m[KeyEvent.KEYCODE_PAGE_UP] = ArchimedesLayout.PAGE_UP; m[KeyEvent.KEYCODE_PAGE_DOWN] = ArchimedesLayout.PAGE_DOWN
        m[KeyEvent.KEYCODE_MOVE_END] = ArchimedesLayout.COPY; m[KeyEvent.KEYCODE_FORWARD_DEL] = ArchimedesLayout.DELETE
        m[KeyEvent.KEYCODE_TAB] = ArchimedesLayout.TAB; m[KeyEvent.KEYCODE_LEFT_BRACKET] = 0x31; m[KeyEvent.KEYCODE_RIGHT_BRACKET] = 0x32
        m[KeyEvent.KEYCODE_BACKSLASH] = 0x33; m[KeyEvent.KEYCODE_SEMICOLON] = 0x45; m[KeyEvent.KEYCODE_APOSTROPHE] = 0x46
        m[KeyEvent.KEYCODE_ENTER] = ArchimedesLayout.RETURN; m[KeyEvent.KEYCODE_COMMA] = 0x55; m[KeyEvent.KEYCODE_PERIOD] = 0x56
        m[KeyEvent.KEYCODE_SLASH] = 0x57; m[KeyEvent.KEYCODE_SPACE] = ArchimedesLayout.SPACE
        m[KeyEvent.KEYCODE_SHIFT_LEFT] = ArchimedesLayout.SHIFT; m[KeyEvent.KEYCODE_SHIFT_RIGHT] = ArchimedesLayout.RSHIFT
        m[KeyEvent.KEYCODE_CTRL_LEFT] = ArchimedesLayout.CTRL; m[KeyEvent.KEYCODE_CTRL_RIGHT] = ArchimedesLayout.RCTRL
        m[KeyEvent.KEYCODE_ALT_LEFT] = ArchimedesLayout.ALT; m[KeyEvent.KEYCODE_ALT_RIGHT] = ArchimedesLayout.RALT
        m[KeyEvent.KEYCODE_CAPS_LOCK] = ArchimedesLayout.CAPS; m[KeyEvent.KEYCODE_SYSRQ] = ArchimedesLayout.PRINT
        m[KeyEvent.KEYCODE_SCROLL_LOCK] = 0x0E; m[KeyEvent.KEYCODE_BREAK] = ArchimedesLayout.BREAK
        m[KeyEvent.KEYCODE_DPAD_UP] = ArchimedesLayout.UP; m[KeyEvent.KEYCODE_DPAD_DOWN] = ArchimedesLayout.DOWN
        m[KeyEvent.KEYCODE_DPAD_LEFT] = ArchimedesLayout.LEFT; m[KeyEvent.KEYCODE_DPAD_RIGHT] = ArchimedesLayout.RIGHT
        // The numeric keypad
        m[KeyEvent.KEYCODE_NUM_LOCK] = 0x22; m[KeyEvent.KEYCODE_NUMPAD_DIVIDE] = 0x23; m[KeyEvent.KEYCODE_NUMPAD_MULTIPLY] = 0x24
        m[KeyEvent.KEYCODE_NUMPAD_SUBTRACT] = 0x3A; m[KeyEvent.KEYCODE_NUMPAD_ADD] = 0x4B; m[KeyEvent.KEYCODE_NUMPAD_ENTER] = 0x67
        m[KeyEvent.KEYCODE_NUMPAD_DOT] = 0x66
        val kp = intArrayOf(0x65, 0x5A, 0x5B, 0x5C, 0x48, 0x49, 0x4A, 0x37, 0x38, 0x39)
        for (d in 0..9) m[KeyEvent.KEYCODE_NUMPAD_0 + d] = kp[d]
        m
    }
    override fun physicalKey(keyCode: Int, model: Int): IntArray? = KEYS[keyCode]?.let { intArrayOf(it) }
    override fun defaultAction(b: PadButton) = when (b) {
        PadButton.A -> "mouseL"
        PadButton.B -> "mouseR"
        PadButton.X -> "mouseM"
        PadButton.Y -> "key:${ArchimedesLayout.RETURN}"
        PadButton.L2 -> "mouse"
        else -> commonDefault(b)
    }
    // With the stick moving the mouse off, the d-pad drives the cursor keys.
    override val joystickTypes = listOf(JoystickType.BBC_CURSOR)
    override fun joystickKeys(type: JoystickType, bits: Int): List<Int> = buildList {
        if (bits and NativeMachine.JOY_UP != 0) add(ArchimedesLayout.UP)
        if (bits and NativeMachine.JOY_DOWN != 0) add(ArchimedesLayout.DOWN)
        if (bits and NativeMachine.JOY_LEFT != 0) add(ArchimedesLayout.LEFT)
        if (bits and NativeMachine.JOY_RIGHT != 0) add(ArchimedesLayout.RIGHT)
        if (bits and NativeMachine.JOY_FIRE != 0) add(ArchimedesLayout.SPACE)
    }

    /** Disk image sizes the A3000's drive takes (ADFS D/E/F/L/M/S, DOS). An Amiga ADF is 880K. */
    fun isArchimedesDisk(size: Int) = size in setOf(819200, 655360, 327680, 163840, 737280, 1638400)

    /** An ADFS hard disc: a boot block at C00 with a disc record and a good checksum. */
    fun isArchimedesHardDisc(data: ByteArray): Boolean {
        if (data.size < 0xE00) return false
        var sum = 0
        for (i in 510 downTo 0) sum = (sum and 0xFF) + (sum shr 8) + (data[0xC00 + i].toInt() and 0xFF)
        val secSize = data[0xDC0].toInt() and 0xFF
        return (sum and 0xFF) == (data[0xDFF].toInt() and 0xFF) && (secSize == 8 || secSize == 9)
    }
}

object PlexusProfile : MachineProfile() {
    override val family = "plexus"
    override val nativeId = NativeMachine.PLEXUS
    override val familyName = "Plexus P/20"
    // The boot ROMs (U17 at 800000h, U15 at 808000h) and the console's 8 x 8 font.
    override val roms = listOf("plexus-u17.rom", "plexus-u15.rom", "cga-font.rom")
    override val models = listOf(ModelInfo(1, "Plexus P/20", "two 68010s, 2 MB; UNIX System V from a hard disk image"))
    override val fileTypes = setOf("img", "gz")
    override fun layoutFor(model: Int) = PlexusLayout.layout
    override fun physicalKey(keyCode: Int, model: Int): IntArray? = when (keyCode) {
        KeyEvent.KEYCODE_ENTER, KeyEvent.KEYCODE_NUMPAD_ENTER -> intArrayOf(PlexusLayout.RETURN)
        KeyEvent.KEYCODE_SPACE -> intArrayOf(PlexusLayout.SPACE)
        KeyEvent.KEYCODE_SHIFT_LEFT, KeyEvent.KEYCODE_SHIFT_RIGHT -> intArrayOf(PlexusLayout.SHIFT)
        KeyEvent.KEYCODE_CTRL_LEFT, KeyEvent.KEYCODE_CTRL_RIGHT -> intArrayOf(PlexusLayout.CTRL)
        KeyEvent.KEYCODE_CAPS_LOCK -> intArrayOf(PlexusLayout.CAPS)
        KeyEvent.KEYCODE_ESCAPE -> intArrayOf(PlexusLayout.ESC)
        KeyEvent.KEYCODE_TAB -> intArrayOf(PlexusLayout.TAB)
        KeyEvent.KEYCODE_DEL -> intArrayOf(PlexusLayout.BACKSPACE)
        KeyEvent.KEYCODE_FORWARD_DEL -> intArrayOf(PlexusLayout.DELETE)
        KeyEvent.KEYCODE_DPAD_UP -> intArrayOf(PlexusLayout.UP)
        KeyEvent.KEYCODE_DPAD_DOWN -> intArrayOf(PlexusLayout.DOWN)
        KeyEvent.KEYCODE_DPAD_LEFT -> intArrayOf(PlexusLayout.LEFT)
        KeyEvent.KEYCODE_DPAD_RIGHT -> intArrayOf(PlexusLayout.RIGHT)
        in KeyEvent.KEYCODE_F1..KeyEvent.KEYCODE_F4 -> intArrayOf(PlexusLayout.PF1 + keyCode - KeyEvent.KEYCODE_F1)
        KeyEvent.KEYCODE_MINUS -> intArrayOf('-'.code)
        KeyEvent.KEYCODE_EQUALS -> intArrayOf('='.code)
        KeyEvent.KEYCODE_GRAVE -> intArrayOf('`'.code)
        KeyEvent.KEYCODE_LEFT_BRACKET -> intArrayOf('['.code)
        KeyEvent.KEYCODE_RIGHT_BRACKET -> intArrayOf(']'.code)
        KeyEvent.KEYCODE_BACKSLASH -> intArrayOf('\\'.code)
        KeyEvent.KEYCODE_SEMICOLON -> intArrayOf(';'.code)
        KeyEvent.KEYCODE_APOSTROPHE -> intArrayOf('\''.code)
        KeyEvent.KEYCODE_COMMA -> intArrayOf(','.code)
        KeyEvent.KEYCODE_PERIOD -> intArrayOf('.'.code)
        KeyEvent.KEYCODE_SLASH -> intArrayOf('/'.code)
        else -> byLabel(keyCode, PlexusLayout.layout)
    }
    override fun defaultAction(b: PadButton) = when (b) {
        PadButton.A -> "key:${PlexusLayout.RETURN}"
        PadButton.B -> "key:${PlexusLayout.BACKSPACE}"
        PadButton.X -> "key:${PlexusLayout.ESC}"
        PadButton.Y -> "key:${PlexusLayout.CTRL_C}"
        else -> commonDefault(b)
    }
    // The d-pad drives the cursor keys.
    override val joystickTypes = listOf(JoystickType.BBC_CURSOR)
    override fun joystickKeys(type: JoystickType, bits: Int): List<Int> = buildList {
        if (bits and NativeMachine.JOY_UP != 0) add(PlexusLayout.UP)
        if (bits and NativeMachine.JOY_DOWN != 0) add(PlexusLayout.DOWN)
        if (bits and NativeMachine.JOY_LEFT != 0) add(PlexusLayout.LEFT)
        if (bits and NativeMachine.JOY_RIGHT != 0) add(PlexusLayout.RIGHT)
        if (bits and NativeMachine.JOY_FIRE != 0) add(PlexusLayout.RETURN)
    }

    /** A Plexus disk: the OMTI set-up sector, with "pd" and the kernel's name ("/unix"). */
    fun isPlexusDisk(data: ByteArray): Boolean =
        data.size >= 0x30 && data[0x1A] == 'p'.code.toByte() && data[0x1B] == 'd'.code.toByte() && data[0x20] == '/'.code.toByte()
}

object C900Profile : MachineProfile() {
    override val family = "c900"
    override val nativeId = NativeMachine.C900
    override val familyName = "Commodore 900"
    // The boot ROM (32K), then optionally the text board's character ROM (4K).
    override val roms = listOf("c900.rom")
    override val models = listOf(
        ModelInfo(1, "Commodore 900 (graphics)", "Z8001 at 6 MHz, 1 MB, 1024 x 800 and a mouse: the Unix-like Coherent from a hard disc or floppies"),
        ModelInfo(2, "Commodore 900 (text)", "The same computer with the 80 x 25 text display"))
    override val fileTypes = setOf("img", "hdd", "bin")
    override val hasMouse = true
    override val stickMouseByDefault = true
    const val HARD_DISC = 21307392
    /** Its hard disc, or a floppy: 2392 blocks, often without the empty end. */
    fun isDisc(size: Int) = size == HARD_DISC || size in 1180000..1224704
    override fun layoutFor(model: Int) = C900Layout.layout
    private val KEYS: Map<Int, Int> by lazy {
        val m = HashMap<Int, Int>()
        for ((row, first) in listOf("QWERTYUIOP" to 16, "ASDFGHJKL" to 30, "ZXCVBNM" to 44))
            row.forEachIndexed { i, ch -> m[KeyEvent.KEYCODE_A + (ch - 'A')] = first + i }
        for (d in 0..9) m[KeyEvent.KEYCODE_0 + d] = if (d == 0) 11 else d + 1
        for (f in 0..9) m[KeyEvent.KEYCODE_F1 + f] = C900Layout.F1 + f
        m[KeyEvent.KEYCODE_F11] = C900Layout.HELP; m[KeyEvent.KEYCODE_F12] = C900Layout.F12
        m[KeyEvent.KEYCODE_ALT_LEFT] = C900Layout.ALT; m[KeyEvent.KEYCODE_ALT_RIGHT] = C900Layout.ALT
        m[KeyEvent.KEYCODE_ESCAPE] = C900Layout.ESC; m[KeyEvent.KEYCODE_MINUS] = 12; m[KeyEvent.KEYCODE_EQUALS] = 13
        m[KeyEvent.KEYCODE_DEL] = C900Layout.BACKSPACE; m[KeyEvent.KEYCODE_FORWARD_DEL] = C900Layout.DEL; m[KeyEvent.KEYCODE_TAB] = C900Layout.TAB
        m[KeyEvent.KEYCODE_LEFT_BRACKET] = 26; m[KeyEvent.KEYCODE_RIGHT_BRACKET] = 27; m[KeyEvent.KEYCODE_ENTER] = C900Layout.RETURN
        m[KeyEvent.KEYCODE_CTRL_LEFT] = C900Layout.CTRL; m[KeyEvent.KEYCODE_CTRL_RIGHT] = C900Layout.CTRL
        m[KeyEvent.KEYCODE_SEMICOLON] = 39; m[KeyEvent.KEYCODE_APOSTROPHE] = 40; m[KeyEvent.KEYCODE_GRAVE] = 41; m[KeyEvent.KEYCODE_BACKSLASH] = 43
        m[KeyEvent.KEYCODE_SHIFT_LEFT] = C900Layout.LSHIFT; m[KeyEvent.KEYCODE_SHIFT_RIGHT] = C900Layout.RSHIFT
        m[KeyEvent.KEYCODE_COMMA] = 51; m[KeyEvent.KEYCODE_PERIOD] = 52; m[KeyEvent.KEYCODE_SLASH] = 53
        m[KeyEvent.KEYCODE_SPACE] = C900Layout.SPACE; m[KeyEvent.KEYCODE_CAPS_LOCK] = C900Layout.CAPS
        m[KeyEvent.KEYCODE_DPAD_UP] = C900Layout.UP; m[KeyEvent.KEYCODE_DPAD_DOWN] = C900Layout.DOWN
        m[KeyEvent.KEYCODE_DPAD_LEFT] = C900Layout.LEFT; m[KeyEvent.KEYCODE_DPAD_RIGHT] = C900Layout.RIGHT
        val pad = intArrayOf(82, 79, 80, 81, 75, 76, 77, 71, 72, 73)
        for (d in 0..9) m[KeyEvent.KEYCODE_NUMPAD_0 + d] = pad[d]
        m[KeyEvent.KEYCODE_NUMPAD_SUBTRACT] = 74; m[KeyEvent.KEYCODE_NUMPAD_ADD] = 78; m[KeyEvent.KEYCODE_NUMPAD_DOT] = 89
        m[KeyEvent.KEYCODE_NUMPAD_ENTER] = C900Layout.ENTER; m[KeyEvent.KEYCODE_NUMPAD_MULTIPLY] = 55; m[KeyEvent.KEYCODE_NUMPAD_DIVIDE] = 90
        m
    }
    override fun physicalKey(keyCode: Int, model: Int): IntArray? = KEYS[keyCode]?.let { intArrayOf(it) }
    override fun defaultAction(b: PadButton) = when (b) {
        PadButton.A -> "mouseL"
        PadButton.B -> "key:${C900Layout.RETURN}"
        PadButton.X -> "key:${C900Layout.SPACE}"
        PadButton.Y -> "key:${C900Layout.ESC}"
        PadButton.L2 -> "mouse"
        else -> commonDefault(b)
    }
}

object M20Profile : MachineProfile() {
    override val family = "m20"
    override val nativeId = NativeMachine.M20
    override val familyName = "Olivetti M20"
    // The boot ROM (8K, or 16K with a monitor in the second half).
    override val roms = listOf("m20.rom")
    override val models = listOf(
        ModelInfo(1, "Olivetti M20", "Z8001 at 4 MHz, 512K, 512 x 256 black and white: PCOS or CP/M-8000 from discs (.IMG)"),
        ModelInfo(2, "Olivetti M20 (4 colours)", "The same with a colour display: 4 colours of 8"),
        ModelInfo(3, "Olivetti M20 (8 colours)", "The same with a colour display: all 8"),
        ModelInfo(4, "Olivetti M20 (128K)", "As first sold, for the first versions of PCOS"))
    override val fileTypes = setOf("img", "hdd")
    /** An M20 disc by its size: 35 tracks, two sides (with or without the first track's padding). */
    fun isDisc(size: Int) = size == 286720 || size == 284672
    const val HARD_DISC = 9123840
    override fun layoutFor(model: Int) = M20Layout.layout
    private val KEYS: Map<Int, IntArray> by lazy {
        val m = HashMap<Int, IntArray>()
        for (c in 'A'..'Z') m[KeyEvent.KEYCODE_A + (c - 'A')] = intArrayOf(M20Layout.letter(c))
        for (d in 0..9) { m[KeyEvent.KEYCODE_0 + d] = intArrayOf(M20Layout.digit(d)); m[KeyEvent.KEYCODE_NUMPAD_0 + d] = intArrayOf(M20Layout.pad(d)) }
        for ((k, v) in listOf(KeyEvent.KEYCODE_ENTER to M20Layout.RETURN, KeyEvent.KEYCODE_NUMPAD_ENTER to M20Layout.RETURN, KeyEvent.KEYCODE_SPACE to M20Layout.SPACE,
            KeyEvent.KEYCODE_SHIFT_LEFT to M20Layout.SHIFT, KeyEvent.KEYCODE_SHIFT_RIGHT to M20Layout.SHIFT,
            KeyEvent.KEYCODE_CTRL_LEFT to M20Layout.CTRL, KeyEvent.KEYCODE_CTRL_RIGHT to M20Layout.CTRL,
            KeyEvent.KEYCODE_ALT_LEFT to M20Layout.COMMAND, KeyEvent.KEYCODE_ALT_RIGHT to M20Layout.COMMAND,
            KeyEvent.KEYCODE_F1 to M20Layout.S1, KeyEvent.KEYCODE_F2 to M20Layout.S2, KeyEvent.KEYCODE_DEL to M20Layout.S2, KeyEvent.KEYCODE_FORWARD_DEL to M20Layout.S1,
            KeyEvent.KEYCODE_MINUS to 38, KeyEvent.KEYCODE_EQUALS to 39, KeyEvent.KEYCODE_GRAVE to 40, KeyEvent.KEYCODE_LEFT_BRACKET to 41, KeyEvent.KEYCODE_RIGHT_BRACKET to 44,
            KeyEvent.KEYCODE_SEMICOLON to 42, KeyEvent.KEYCODE_APOSTROPHE to 43, KeyEvent.KEYCODE_BACKSLASH to M20Layout.BACKSLASH,
            KeyEvent.KEYCODE_COMMA to 45, KeyEvent.KEYCODE_PERIOD to 46, KeyEvent.KEYCODE_SLASH to 47,
            KeyEvent.KEYCODE_NUMPAD_DOT to 52, KeyEvent.KEYCODE_NUMPAD_ADD to 64, KeyEvent.KEYCODE_NUMPAD_SUBTRACT to 65,
            KeyEvent.KEYCODE_NUMPAD_MULTIPLY to 66, KeyEvent.KEYCODE_NUMPAD_DIVIDE to 67,
            KeyEvent.KEYCODE_DPAD_UP to M20Layout.pad(8), KeyEvent.KEYCODE_DPAD_DOWN to M20Layout.pad(2),
            KeyEvent.KEYCODE_DPAD_LEFT to M20Layout.pad(4), KeyEvent.KEYCODE_DPAD_RIGHT to M20Layout.pad(6))) m[k] = intArrayOf(v)
        // the M20 has no ESC or TAB: CTRL and [, CTRL and I; CTRL and RESET together start the system again
        m[KeyEvent.KEYCODE_ESCAPE] = intArrayOf(M20Layout.CTRL, 41)
        m[KeyEvent.KEYCODE_TAB] = intArrayOf(M20Layout.CTRL, M20Layout.letter('I'))
        m[KeyEvent.KEYCODE_F12] = intArrayOf(M20Layout.CTRL, M20Layout.RESET)
        m
    }
    override fun physicalKey(keyCode: Int, model: Int): IntArray? = KEYS[keyCode]
    override fun defaultAction(b: PadButton) = when (b) {
        PadButton.A -> "key:${M20Layout.RETURN}"
        PadButton.B -> "key:${M20Layout.SPACE}"
        PadButton.X -> "key:${M20Layout.S1}"
        PadButton.Y -> "key:${M20Layout.S2}"
        else -> commonDefault(b)
    }
    // There's no joystick: programs steer with the numeric pad's 8, 2, 4 and 6
    override val joystickTypes = listOf(JoystickType.BBC_CURSOR)
    override fun joystickKeys(type: JoystickType, bits: Int): List<Int> = buildList {
        if (bits and NativeMachine.JOY_UP != 0) add(M20Layout.pad(8))
        if (bits and NativeMachine.JOY_DOWN != 0) add(M20Layout.pad(2))
        if (bits and NativeMachine.JOY_LEFT != 0) add(M20Layout.pad(4))
        if (bits and NativeMachine.JOY_RIGHT != 0) add(M20Layout.pad(6))
        if (bits and NativeMachine.JOY_FIRE != 0) add(M20Layout.SPACE)
    }
}

object TriplexProfile : MachineProfile() {
    override val family = "triplex"
    override val nativeId = NativeMachine.TRIPLEX
    override val familyName = "Torch Triple X"
    // The Caretaker ROM (16K), then a serial number (4 bytes) so that no key disc is needed.
    override val roms = listOf("triplex.rom")
    override val models = listOf(ModelInfo(1, "Torch Triple X", "68010, 2 MB, mouse and OpenTop desktop: Torch's Unix from a hard disc image (.IMG)"))
    // (.imd: key discs and floppies; .img: hard discs, and floppies of up to 1.44 MB)
    override val fileTypes = setOf("img", "imd")
    override val hasMouse = true
    override val stickMouseByDefault = true
    /** A Triple X hard disc: Torch's partition table. */
    fun isTriplexDisk(d: ByteArray) = d.size > 13 && String(d, 2, 11, Charsets.ISO_8859_1) == "XpArTiTiOnS"
    override fun layoutFor(model: Int) = TriplexLayout.layout
    private val KEYS: Map<Int, Int> by lazy {
        val m = HashMap<Int, Int>()
        for ((row, first) in listOf("QWERTYUIOP" to 16, "ASDFGHJKL" to 30, "ZXCVBNM" to 44))
            row.forEachIndexed { i, ch -> m[KeyEvent.KEYCODE_A + (ch - 'A')] = first + i }
        for (d in 0..9) m[KeyEvent.KEYCODE_0 + d] = if (d == 0) 11 else d + 1
        for (f in 0..9) m[KeyEvent.KEYCODE_F1 + f] = TriplexLayout.F1 + f
        m[KeyEvent.KEYCODE_F11] = TriplexLayout.HELP; m[KeyEvent.KEYCODE_F12] = TriplexLayout.DIAMOND
        m[KeyEvent.KEYCODE_ALT_LEFT] = TriplexLayout.DIAMOND; m[KeyEvent.KEYCODE_ALT_RIGHT] = TriplexLayout.DIAMOND
        m[KeyEvent.KEYCODE_ESCAPE] = TriplexLayout.ESC; m[KeyEvent.KEYCODE_MINUS] = 12; m[KeyEvent.KEYCODE_EQUALS] = 13
        m[KeyEvent.KEYCODE_DEL] = TriplexLayout.BACKSPACE; m[KeyEvent.KEYCODE_FORWARD_DEL] = 82; m[KeyEvent.KEYCODE_TAB] = TriplexLayout.TAB
        m[KeyEvent.KEYCODE_LEFT_BRACKET] = 26; m[KeyEvent.KEYCODE_RIGHT_BRACKET] = 27; m[KeyEvent.KEYCODE_ENTER] = TriplexLayout.RETURN
        m[KeyEvent.KEYCODE_CTRL_LEFT] = TriplexLayout.CTRL; m[KeyEvent.KEYCODE_CTRL_RIGHT] = TriplexLayout.CTRL
        m[KeyEvent.KEYCODE_SEMICOLON] = 39; m[KeyEvent.KEYCODE_APOSTROPHE] = 40; m[KeyEvent.KEYCODE_GRAVE] = 41; m[KeyEvent.KEYCODE_BACKSLASH] = 43
        m[KeyEvent.KEYCODE_SHIFT_LEFT] = TriplexLayout.LSHIFT; m[KeyEvent.KEYCODE_SHIFT_RIGHT] = TriplexLayout.RSHIFT
        m[KeyEvent.KEYCODE_COMMA] = 51; m[KeyEvent.KEYCODE_PERIOD] = 52; m[KeyEvent.KEYCODE_SLASH] = 53
        m[KeyEvent.KEYCODE_SPACE] = TriplexLayout.SPACE; m[KeyEvent.KEYCODE_CAPS_LOCK] = TriplexLayout.CAPS
        m[KeyEvent.KEYCODE_DPAD_UP] = TriplexLayout.UP; m[KeyEvent.KEYCODE_DPAD_DOWN] = TriplexLayout.DOWN
        m[KeyEvent.KEYCODE_DPAD_LEFT] = TriplexLayout.LEFT; m[KeyEvent.KEYCODE_DPAD_RIGHT] = TriplexLayout.RIGHT
        val pad = intArrayOf(83, 79, 80, 81, 75, 76, 77, 71, 72, 73)
        for (d in 0..9) m[KeyEvent.KEYCODE_NUMPAD_0 + d] = pad[d]
        m[KeyEvent.KEYCODE_NUMPAD_SUBTRACT] = 74; m[KeyEvent.KEYCODE_NUMPAD_ADD] = 78; m[KeyEvent.KEYCODE_NUMPAD_DOT] = 82
        m[KeyEvent.KEYCODE_NUMPAD_ENTER] = 84; m[KeyEvent.KEYCODE_NUMPAD_MULTIPLY] = 85; m[KeyEvent.KEYCODE_NUMPAD_DIVIDE] = 86
        m
    }
    override fun physicalKey(keyCode: Int, model: Int): IntArray? = KEYS[keyCode]?.let { intArrayOf(it) }
    override fun defaultAction(b: PadButton) = when (b) {
        PadButton.A -> "mouseL"
        PadButton.B -> "key:${TriplexLayout.RETURN}"
        PadButton.X -> "key:${TriplexLayout.SPACE}"
        PadButton.Y -> "key:${TriplexLayout.ESC}"
        PadButton.L2 -> "mouse"
        else -> commonDefault(b)
    }
}

object Osborne1Profile : MachineProfile() {
    override val family = "osborne1"
    override val nativeId = NativeMachine.OSBORNE1
    override val familyName = "Osborne 1"
    // The 4K boot ROM (1.44), then the 2K character generator.
    override val roms = listOf("osborne1.rom")
    override val models = listOf(ModelInfo(1, "Osborne 1", "Z80, 64K, 52-column window on a 128 x 32 screen; CP/M 2.2 from single- or double-density floppies (TD0, IMD, IMG)"))
    override val fileTypes = setOf("td0", "imd", "img")
    override fun layoutFor(model: Int) = OsborneLayout.layout
    override fun physicalKey(keyCode: Int, model: Int): IntArray? = osborneKey(keyCode) ?: byLabel(keyCode, OsborneLayout.layout)
    override fun defaultAction(b: PadButton) = when (b) {
        PadButton.A -> "key:${OsborneLayout.RETURN}"
        PadButton.B -> "key:${OsborneLayout.LEFT}"
        PadButton.X -> "key:${OsborneLayout.ESC}"
        PadButton.Y -> "key:${OsborneLayout.SPACE}"
        else -> commonDefault(b)
    }
    override val joystickTypes = listOf(JoystickType.LK201_ARROWS)
    override fun joystickKeys(type: JoystickType, bits: Int): List<Int> = osborneJoystick(bits)
}

object OsborneExecProfile : MachineProfile() {
    override val family = "osbexec"
    override val nativeId = NativeMachine.OSBEXEC
    override val familyName = "Osborne Executive"
    // The 8K boot ROM (V1.2); the character set comes from it.
    override val roms = listOf("osbexec.rom")
    override val models = listOf(ModelInfo(1, "Osborne Executive", "Z80, 128K, 80-column screen with attributes; CP/M 3 or CP/M 2.2 from Osborne floppies (TD0, IMD, IMG)"))
    override val fileTypes = setOf("td0", "imd", "img")
    override fun layoutFor(model: Int) = OsborneLayout.execLayout
    override fun physicalKey(keyCode: Int, model: Int): IntArray? = osborneKey(keyCode) ?: byLabel(keyCode, OsborneLayout.execLayout)
    override fun defaultAction(b: PadButton) = Osborne1Profile.defaultAction(b)
    override val joystickTypes = listOf(JoystickType.LK201_ARROWS)
    override fun joystickKeys(type: JoystickType, bits: Int): List<Int> = osborneJoystick(bits)
}

private fun osborneKey(keyCode: Int): IntArray? = when (keyCode) {
    KeyEvent.KEYCODE_ENTER, KeyEvent.KEYCODE_NUMPAD_ENTER -> intArrayOf(OsborneLayout.RETURN)
    KeyEvent.KEYCODE_SPACE -> intArrayOf(OsborneLayout.SPACE)
    KeyEvent.KEYCODE_SHIFT_LEFT, KeyEvent.KEYCODE_SHIFT_RIGHT -> intArrayOf(OsborneLayout.SHIFT)
    KeyEvent.KEYCODE_CTRL_LEFT, KeyEvent.KEYCODE_CTRL_RIGHT -> intArrayOf(OsborneLayout.CTRL)
    KeyEvent.KEYCODE_CAPS_LOCK -> intArrayOf(OsborneLayout.ALPHA_LOCK)
    KeyEvent.KEYCODE_ESCAPE -> intArrayOf(OsborneLayout.ESC)
    KeyEvent.KEYCODE_TAB -> intArrayOf(OsborneLayout.TAB)
    KeyEvent.KEYCODE_DEL, KeyEvent.KEYCODE_DPAD_LEFT -> intArrayOf(OsborneLayout.LEFT)
    KeyEvent.KEYCODE_DPAD_UP -> intArrayOf(OsborneLayout.UP)
    KeyEvent.KEYCODE_DPAD_DOWN -> intArrayOf(OsborneLayout.DOWN)
    KeyEvent.KEYCODE_DPAD_RIGHT -> intArrayOf(OsborneLayout.RIGHT)
    KeyEvent.KEYCODE_MINUS -> intArrayOf(50)
    KeyEvent.KEYCODE_EQUALS -> intArrayOf(55)
    KeyEvent.KEYCODE_LEFT_BRACKET -> intArrayOf(7)
    KeyEvent.KEYCODE_BACKSLASH -> intArrayOf(53)
    KeyEvent.KEYCODE_SEMICOLON -> intArrayOf(52)
    KeyEvent.KEYCODE_APOSTROPHE -> intArrayOf(6)
    KeyEvent.KEYCODE_COMMA -> intArrayOf(47)
    KeyEvent.KEYCODE_PERIOD -> intArrayOf(20)
    KeyEvent.KEYCODE_SLASH -> intArrayOf(51)
    KeyEvent.KEYCODE_F12 -> intArrayOf(OsborneLayout.RESET)
    else -> null
}

private fun osborneJoystick(bits: Int): List<Int> = buildList {
    if (bits and NativeMachine.JOY_UP != 0) add(OsborneLayout.UP)
    if (bits and NativeMachine.JOY_DOWN != 0) add(OsborneLayout.DOWN)
    if (bits and NativeMachine.JOY_LEFT != 0) add(OsborneLayout.LEFT)
    if (bits and NativeMachine.JOY_RIGHT != 0) add(OsborneLayout.RIGHT)
    if (bits and NativeMachine.JOY_FIRE != 0) add(OsborneLayout.SPACE)
}

object KayproProfile : MachineProfile() {
    override val family = "kaypro"
    override val nativeId = NativeMachine.KAYPRO
    override val familyName = "Kaypro II"
    // The boot ROM in a 4K slot (81-149C, 2K, padded), then the 81-146 character generator.
    override val roms = listOf("kayproii.rom")
    override val models = listOf(ModelInfo(1, "Kaypro II", "Z80, 64K, 80 x 24 green screen; CP/M 2.2 from single-sided double-density floppies (TD0, IMD, IMG)"))
    override val fileTypes = setOf("td0", "imd", "img")
    override fun layoutFor(model: Int) = KayproLayout.layout
    override fun physicalKey(keyCode: Int, model: Int): IntArray? = when (keyCode) {
        KeyEvent.KEYCODE_ENTER, KeyEvent.KEYCODE_NUMPAD_ENTER -> intArrayOf(KayproLayout.RETURN)
        KeyEvent.KEYCODE_SPACE -> intArrayOf(KayproLayout.SPACE)
        KeyEvent.KEYCODE_SHIFT_LEFT, KeyEvent.KEYCODE_SHIFT_RIGHT -> intArrayOf(KayproLayout.SHIFT)
        KeyEvent.KEYCODE_CTRL_LEFT, KeyEvent.KEYCODE_CTRL_RIGHT -> intArrayOf(KayproLayout.CTRL)
        KeyEvent.KEYCODE_CAPS_LOCK -> intArrayOf(KayproLayout.CAPS)
        KeyEvent.KEYCODE_ESCAPE -> intArrayOf(KayproLayout.ESC)
        KeyEvent.KEYCODE_TAB -> intArrayOf(KayproLayout.TAB)
        KeyEvent.KEYCODE_DEL -> intArrayOf(KayproLayout.BACKSPACE)
        KeyEvent.KEYCODE_FORWARD_DEL -> intArrayOf(KayproLayout.DELETE)
        KeyEvent.KEYCODE_DPAD_UP -> intArrayOf(KayproLayout.UP)
        KeyEvent.KEYCODE_DPAD_DOWN -> intArrayOf(KayproLayout.DOWN)
        KeyEvent.KEYCODE_DPAD_LEFT -> intArrayOf(KayproLayout.LEFT)
        KeyEvent.KEYCODE_DPAD_RIGHT -> intArrayOf(KayproLayout.RIGHT)
        KeyEvent.KEYCODE_MINUS -> intArrayOf('-'.code)
        KeyEvent.KEYCODE_EQUALS -> intArrayOf('='.code)
        KeyEvent.KEYCODE_LEFT_BRACKET -> intArrayOf('['.code)
        KeyEvent.KEYCODE_RIGHT_BRACKET -> intArrayOf(']'.code)
        KeyEvent.KEYCODE_BACKSLASH -> intArrayOf('\\'.code)
        KeyEvent.KEYCODE_SEMICOLON -> intArrayOf(';'.code)
        KeyEvent.KEYCODE_APOSTROPHE -> intArrayOf('\''.code)
        KeyEvent.KEYCODE_GRAVE -> intArrayOf('`'.code)
        KeyEvent.KEYCODE_COMMA -> intArrayOf(','.code)
        KeyEvent.KEYCODE_PERIOD -> intArrayOf('.'.code)
        KeyEvent.KEYCODE_SLASH -> intArrayOf('/'.code)
        else -> byLabel(keyCode, KayproLayout.layout)
    }
    override fun defaultAction(b: PadButton) = when (b) {
        PadButton.A -> "key:${KayproLayout.RETURN}"
        PadButton.B -> "key:${KayproLayout.BACKSPACE}"
        PadButton.X -> "key:${KayproLayout.ESC}"
        PadButton.Y -> "key:${KayproLayout.SPACE}"
        else -> commonDefault(b)
    }
    override val joystickTypes = listOf(JoystickType.LK201_ARROWS)
    override fun joystickKeys(type: JoystickType, bits: Int): List<Int> = buildList {
        if (bits and NativeMachine.JOY_UP != 0) add(KayproLayout.UP)
        if (bits and NativeMachine.JOY_DOWN != 0) add(KayproLayout.DOWN)
        if (bits and NativeMachine.JOY_LEFT != 0) add(KayproLayout.LEFT)
        if (bits and NativeMachine.JOY_RIGHT != 0) add(KayproLayout.RIGHT)
        if (bits and NativeMachine.JOY_FIRE != 0) add(KayproLayout.SPACE)
    }
}

object Rm380zProfile : MachineProfile() {
    override val family = "rm380z"
    override val nativeId = NativeMachine.RM380Z
    override val familyName = "RM 380Z"
    // COS 4.0 (4K at E000h, 1K at F600h, 512 bytes at 1C00h) and the VDU-80 character generator, one after the other.
    override val roms = listOf("rm380z.rom")
    override val models = listOf(ModelInfo(1, "RM 380Z", "Z80, 56K, COS 4.0, 80-column VDU; CP/M from FDS/MDS floppies (IMD, IMG)"))
    override val fileTypes = setOf("imd", "img")
    override fun layoutFor(model: Int) = Rm380zLayout.layout
    override fun physicalKey(keyCode: Int, model: Int): IntArray? = when (keyCode) {
        KeyEvent.KEYCODE_ENTER, KeyEvent.KEYCODE_NUMPAD_ENTER -> intArrayOf(Rm380zLayout.RETURN)
        KeyEvent.KEYCODE_SPACE -> intArrayOf(Rm380zLayout.SPACE)
        KeyEvent.KEYCODE_SHIFT_LEFT, KeyEvent.KEYCODE_SHIFT_RIGHT -> intArrayOf(Rm380zLayout.SHIFT)
        KeyEvent.KEYCODE_CTRL_LEFT, KeyEvent.KEYCODE_CTRL_RIGHT -> intArrayOf(Rm380zLayout.CTRL)
        KeyEvent.KEYCODE_CAPS_LOCK -> intArrayOf(Rm380zLayout.CAPS)
        KeyEvent.KEYCODE_ESCAPE -> intArrayOf(Rm380zLayout.ESC)
        KeyEvent.KEYCODE_TAB -> intArrayOf(Rm380zLayout.TAB)
        KeyEvent.KEYCODE_DEL -> intArrayOf(Rm380zLayout.DELETE)
        KeyEvent.KEYCODE_FORWARD_DEL -> intArrayOf(Rm380zLayout.DELETE)
        KeyEvent.KEYCODE_DPAD_UP -> intArrayOf(Rm380zLayout.UP)
        KeyEvent.KEYCODE_DPAD_DOWN -> intArrayOf(Rm380zLayout.DOWN)
        KeyEvent.KEYCODE_DPAD_LEFT -> intArrayOf(Rm380zLayout.LEFT)
        KeyEvent.KEYCODE_DPAD_RIGHT -> intArrayOf(Rm380zLayout.RIGHT)
        KeyEvent.KEYCODE_MINUS -> intArrayOf('-'.code)
        KeyEvent.KEYCODE_EQUALS -> intArrayOf('='.code)
        KeyEvent.KEYCODE_LEFT_BRACKET -> intArrayOf('['.code)
        KeyEvent.KEYCODE_RIGHT_BRACKET -> intArrayOf(']'.code)
        KeyEvent.KEYCODE_BACKSLASH -> intArrayOf('\\'.code)
        KeyEvent.KEYCODE_SEMICOLON -> intArrayOf(';'.code)
        KeyEvent.KEYCODE_APOSTROPHE -> intArrayOf('\''.code)
        KeyEvent.KEYCODE_COMMA -> intArrayOf(','.code)
        KeyEvent.KEYCODE_PERIOD -> intArrayOf('.'.code)
        KeyEvent.KEYCODE_SLASH -> intArrayOf('/'.code)
        else -> byLabel(keyCode, Rm380zLayout.layout)
    }
    override fun defaultAction(b: PadButton) = when (b) {
        PadButton.A -> "key:${Rm380zLayout.RETURN}"
        PadButton.B -> "key:${Rm380zLayout.DELETE}"
        PadButton.X -> "key:${Rm380zLayout.ESC}"
        PadButton.Y -> "key:${Rm380zLayout.SPACE}"
        else -> commonDefault(b)
    }
    override val joystickTypes = listOf(JoystickType.LK201_ARROWS)
    override fun joystickKeys(type: JoystickType, bits: Int): List<Int> = buildList {
        if (bits and NativeMachine.JOY_UP != 0) add(Rm380zLayout.UP)
        if (bits and NativeMachine.JOY_DOWN != 0) add(Rm380zLayout.DOWN)
        if (bits and NativeMachine.JOY_LEFT != 0) add(Rm380zLayout.LEFT)
        if (bits and NativeMachine.JOY_RIGHT != 0) add(Rm380zLayout.RIGHT)
        if (bits and NativeMachine.JOY_FIRE != 0) add(Rm380zLayout.SPACE)
    }
}

object Rm480zProfile : MachineProfile() {
    override val family = "rm480z"
    override val nativeId = NativeMachine.RM480Z
    override val familyName = "RM LINK 480Z"
    // ROS 2.2's two 16K ROMs and the 8K character generator; then the MQ2 disc unit's 8K ROM.
    override val roms = listOf("rm480z.rom", "rm480z-mq2.rom")
    override val models = listOf(ModelInfo(1, "RM LINK 480Z", "Z80, 256K, ROS 2.2 with BASIC; CP/M on an MQ2 dual drive (IMD, IMG)"))
    override val fileTypes = setOf("imd", "img")
    override fun layoutFor(model: Int) = Rm480zLayout.layout
    override fun physicalKey(keyCode: Int, model: Int): IntArray? = when (keyCode) {
        KeyEvent.KEYCODE_ENTER, KeyEvent.KEYCODE_NUMPAD_ENTER -> intArrayOf(Rm480zLayout.RETURN)
        KeyEvent.KEYCODE_SPACE -> intArrayOf(Rm480zLayout.SPACE)
        KeyEvent.KEYCODE_SHIFT_LEFT, KeyEvent.KEYCODE_SHIFT_RIGHT -> intArrayOf(Rm480zLayout.SHIFT)
        KeyEvent.KEYCODE_CTRL_LEFT, KeyEvent.KEYCODE_CTRL_RIGHT -> intArrayOf(Rm480zLayout.CTRL)
        KeyEvent.KEYCODE_CAPS_LOCK -> intArrayOf(Rm480zLayout.CAPS)
        KeyEvent.KEYCODE_ESCAPE -> intArrayOf(Rm480zLayout.ESC)
        KeyEvent.KEYCODE_DEL, KeyEvent.KEYCODE_FORWARD_DEL -> intArrayOf(Rm480zLayout.DELETE)
        KeyEvent.KEYCODE_DPAD_UP -> intArrayOf(Rm480zLayout.UP)
        KeyEvent.KEYCODE_DPAD_DOWN -> intArrayOf(Rm480zLayout.DOWN)
        KeyEvent.KEYCODE_DPAD_LEFT -> intArrayOf(Rm480zLayout.LEFT)
        KeyEvent.KEYCODE_DPAD_RIGHT -> intArrayOf(Rm480zLayout.RIGHT)
        KeyEvent.KEYCODE_F1 -> intArrayOf(Rm480zLayout.F1)
        KeyEvent.KEYCODE_F2 -> intArrayOf(Rm480zLayout.F2)
        KeyEvent.KEYCODE_F3 -> intArrayOf(Rm480zLayout.F3)
        KeyEvent.KEYCODE_F4 -> intArrayOf(Rm480zLayout.F4)
        KeyEvent.KEYCODE_MINUS -> intArrayOf(59)
        KeyEvent.KEYCODE_EQUALS -> intArrayOf(62)
        KeyEvent.KEYCODE_LEFT_BRACKET -> intArrayOf(26)
        KeyEvent.KEYCODE_RIGHT_BRACKET -> intArrayOf(28)
        KeyEvent.KEYCODE_BACKSLASH -> intArrayOf(27)
        KeyEvent.KEYCODE_SEMICOLON -> intArrayOf(60)
        KeyEvent.KEYCODE_APOSTROPHE -> intArrayOf(61)
        KeyEvent.KEYCODE_GRAVE -> intArrayOf(63)
        KeyEvent.KEYCODE_COMMA -> intArrayOf(1)
        KeyEvent.KEYCODE_PERIOD -> intArrayOf(56)
        KeyEvent.KEYCODE_SLASH -> intArrayOf(57)
        else -> byLabel(keyCode, Rm480zLayout.layout)
    }
    override fun defaultAction(b: PadButton) = when (b) {
        PadButton.A -> "key:${Rm480zLayout.RETURN}"
        PadButton.B -> "key:${Rm480zLayout.DELETE}"
        PadButton.X -> "key:${Rm480zLayout.ESC}"
        PadButton.Y -> "key:${Rm480zLayout.SPACE}"
        else -> commonDefault(b)
    }
    override val joystickTypes = listOf(JoystickType.LK201_ARROWS)
    override fun joystickKeys(type: JoystickType, bits: Int): List<Int> = buildList {
        if (bits and NativeMachine.JOY_UP != 0) add(Rm480zLayout.UP)
        if (bits and NativeMachine.JOY_DOWN != 0) add(Rm480zLayout.DOWN)
        if (bits and NativeMachine.JOY_LEFT != 0) add(Rm480zLayout.LEFT)
        if (bits and NativeMachine.JOY_RIGHT != 0) add(Rm480zLayout.RIGHT)
        if (bits and NativeMachine.JOY_FIRE != 0) add(Rm480zLayout.SPACE)
    }
}

/** An RM Nimbus floppy: an MS-DOS boot sector with RM's "RML" OEM name (after a .FLP header). */
fun isNimbusDisk(data: ByteArray?): Boolean {
    if (data == null || data.size < 600) return false
    val o = if (data[0] == 'P'.code.toByte() && data[1] == 'C'.code.toByte() && data[2] == 'M'.code.toByte()) 13 else 0
    return data[o + 3] == 'R'.code.toByte() && data[o + 4] == 'M'.code.toByte() && data[o + 5] == 'L'.code.toByte()
}

object NimbusProfile : MachineProfile() {
    override val family = "nimbus"
    override val nativeId = NativeMachine.NIMBUS
    override val familyName = "RM Nimbus"
    // The BIOS (SYS1 then SYS2, 32K each), the 8031's HEXEC ROM, and the configuration EEPROM's defaults.
    override val roms = listOf("nimbus.rom", "nimbus-hexec.rom", "nimbus-eeprom.bin")
    override val models = listOf(ModelInfo(1, "RM Nimbus PC-186", "80186, 1 MB; MS-DOS from 3.5-inch 720K floppies (IMG, IMD)"))
    override val fileTypes = setOf("img", "imd", "flp")
    override fun layoutFor(model: Int) = NimbusLayout.layout
    override fun physicalKey(keyCode: Int, model: Int): IntArray? = when (keyCode) {
        KeyEvent.KEYCODE_ENTER, KeyEvent.KEYCODE_NUMPAD_ENTER -> intArrayOf(NimbusLayout.RETURN)
        KeyEvent.KEYCODE_SPACE -> intArrayOf(NimbusLayout.SPACE)
        KeyEvent.KEYCODE_SHIFT_LEFT -> intArrayOf(NimbusLayout.LSHIFT)
        KeyEvent.KEYCODE_SHIFT_RIGHT -> intArrayOf(NimbusLayout.RSHIFT)
        KeyEvent.KEYCODE_CTRL_LEFT, KeyEvent.KEYCODE_CTRL_RIGHT -> intArrayOf(NimbusLayout.CTRL)
        KeyEvent.KEYCODE_ALT_LEFT, KeyEvent.KEYCODE_ALT_RIGHT -> intArrayOf(NimbusLayout.ALT)
        KeyEvent.KEYCODE_CAPS_LOCK -> intArrayOf(NimbusLayout.CAPS)
        KeyEvent.KEYCODE_ESCAPE -> intArrayOf(NimbusLayout.ESC)
        KeyEvent.KEYCODE_TAB -> intArrayOf(NimbusLayout.TAB)
        KeyEvent.KEYCODE_DEL -> intArrayOf(NimbusLayout.BACKSPACE)
        KeyEvent.KEYCODE_FORWARD_DEL -> intArrayOf(0x53)
        KeyEvent.KEYCODE_DPAD_UP -> intArrayOf(NimbusLayout.UP)
        KeyEvent.KEYCODE_DPAD_DOWN -> intArrayOf(NimbusLayout.DOWN)
        KeyEvent.KEYCODE_DPAD_LEFT -> intArrayOf(NimbusLayout.LEFT)
        KeyEvent.KEYCODE_DPAD_RIGHT -> intArrayOf(NimbusLayout.RIGHT)
        in KeyEvent.KEYCODE_F1..KeyEvent.KEYCODE_F5 -> intArrayOf(NimbusLayout.F1 + keyCode - KeyEvent.KEYCODE_F1)
        in KeyEvent.KEYCODE_F6..KeyEvent.KEYCODE_F10 -> intArrayOf(NimbusLayout.F6 + keyCode - KeyEvent.KEYCODE_F6)
        KeyEvent.KEYCODE_MINUS -> intArrayOf(0x0C)
        KeyEvent.KEYCODE_EQUALS -> intArrayOf(0x0D)
        KeyEvent.KEYCODE_LEFT_BRACKET -> intArrayOf(0x1A)
        KeyEvent.KEYCODE_RIGHT_BRACKET -> intArrayOf(0x1B)
        KeyEvent.KEYCODE_SEMICOLON -> intArrayOf(0x27)
        KeyEvent.KEYCODE_APOSTROPHE -> intArrayOf(0x28)
        KeyEvent.KEYCODE_POUND -> intArrayOf(0x29)
        KeyEvent.KEYCODE_BACKSLASH -> intArrayOf(0x2B)
        KeyEvent.KEYCODE_COMMA -> intArrayOf(0x33)
        KeyEvent.KEYCODE_PERIOD -> intArrayOf(0x34)
        KeyEvent.KEYCODE_SLASH -> intArrayOf(0x35)
        KeyEvent.KEYCODE_NUM_LOCK -> intArrayOf(0x45)
        KeyEvent.KEYCODE_SCROLL_LOCK -> intArrayOf(0x46)
        else -> byLabel(keyCode, NimbusLayout.layout)
    }
    override fun defaultAction(b: PadButton) = when (b) {
        PadButton.A -> "key:${NimbusLayout.RETURN}"
        PadButton.B -> "key:${NimbusLayout.BACKSPACE}"
        PadButton.X -> "key:${NimbusLayout.ESC}"
        PadButton.Y -> "key:${NimbusLayout.SPACE}"
        else -> commonDefault(b)
    }
    override val joystickTypes = listOf(JoystickType.LK201_ARROWS)
    override fun joystickKeys(type: JoystickType, bits: Int): List<Int> = buildList {
        if (bits and NativeMachine.JOY_UP != 0) add(NimbusLayout.UP)
        if (bits and NativeMachine.JOY_DOWN != 0) add(NimbusLayout.DOWN)
        if (bits and NativeMachine.JOY_LEFT != 0) add(NimbusLayout.LEFT)
        if (bits and NativeMachine.JOY_RIGHT != 0) add(NimbusLayout.RIGHT)
        if (bits and NativeMachine.JOY_FIRE != 0) add(NimbusLayout.SPACE)
    }
}

object Max80Profile : MachineProfile() {
    override val family = "max80"
    override val nativeId = NativeMachine.MAX80
    override val familyName = "LOBO MAX-80"
    override val roms = listOf("max80-boot.rom")
    override val models = listOf(ModelInfo(1, "LOBO MAX-80", "128K; CP/M 2.2 and 3, LDOS, MAXDOS, DOSPLUS, MultiDOS from IMD/DMK floppies"))
    override val fileTypes = setOf("imd", "dmk")
    override fun layoutFor(model: Int) = Max80Layout.layout
    override fun physicalKey(keyCode: Int, model: Int): IntArray? = when (keyCode) {
        KeyEvent.KEYCODE_ENTER, KeyEvent.KEYCODE_NUMPAD_ENTER -> intArrayOf(Max80Layout.ENTER)
        KeyEvent.KEYCODE_SPACE -> intArrayOf(Max80Layout.SPACE)
        KeyEvent.KEYCODE_SHIFT_LEFT, KeyEvent.KEYCODE_SHIFT_RIGHT -> intArrayOf(Max80Layout.SHIFT)
        KeyEvent.KEYCODE_CTRL_LEFT, KeyEvent.KEYCODE_CTRL_RIGHT -> intArrayOf(Max80Layout.CTRL)
        KeyEvent.KEYCODE_ESCAPE -> intArrayOf(Max80Layout.ESC)
        KeyEvent.KEYCODE_DEL -> intArrayOf(Max80Layout.CLEAR)
        KeyEvent.KEYCODE_BREAK -> intArrayOf(Max80Layout.BREAK)
        KeyEvent.KEYCODE_DPAD_UP -> intArrayOf(Max80Layout.UP)
        KeyEvent.KEYCODE_DPAD_DOWN -> intArrayOf(Max80Layout.DOWN)
        KeyEvent.KEYCODE_DPAD_LEFT -> intArrayOf(Max80Layout.LEFT)
        KeyEvent.KEYCODE_DPAD_RIGHT -> intArrayOf(Max80Layout.RIGHT)
        in KeyEvent.KEYCODE_F1..KeyEvent.KEYCODE_F4 -> intArrayOf(Max80Layout.F1 + keyCode - KeyEvent.KEYCODE_F1)
        KeyEvent.KEYCODE_SEMICOLON -> intArrayOf(43)
        KeyEvent.KEYCODE_COMMA -> intArrayOf(44)
        KeyEvent.KEYCODE_MINUS -> intArrayOf(45)
        KeyEvent.KEYCODE_PERIOD -> intArrayOf(46)
        KeyEvent.KEYCODE_SLASH -> intArrayOf(47)
        KeyEvent.KEYCODE_LEFT_BRACKET -> intArrayOf(27)
        KeyEvent.KEYCODE_RIGHT_BRACKET -> intArrayOf(29)
        KeyEvent.KEYCODE_BACKSLASH -> intArrayOf(28)
        KeyEvent.KEYCODE_AT -> intArrayOf(0)
        else -> byLabel(keyCode, Max80Layout.layout)
    }
    override fun defaultAction(b: PadButton) = when (b) {
        PadButton.A -> "key:${Max80Layout.SPACE}"
        PadButton.B -> "key:${Max80Layout.ENTER}"
        PadButton.X -> "key:${Max80Layout.ESC}"
        PadButton.Y -> "key:${Max80Layout.BREAK}"
        else -> commonDefault(b)
    }
    override val joystickTypes = listOf(JoystickType.BBC_CURSOR)
    override fun joystickKeys(type: JoystickType, bits: Int): List<Int> = buildList {
        if (bits and NativeMachine.JOY_UP != 0) add(Max80Layout.UP)
        if (bits and NativeMachine.JOY_DOWN != 0) add(Max80Layout.DOWN)
        if (bits and NativeMachine.JOY_LEFT != 0) add(Max80Layout.LEFT)
        if (bits and NativeMachine.JOY_RIGHT != 0) add(Max80Layout.RIGHT)
        if (bits and NativeMachine.JOY_FIRE != 0) add(Max80Layout.SPACE)
    }
}

object AtomProfile : MachineProfile() {
    override val family = "atom"
    override val nativeId = NativeMachine.ATOM
    override val familyName = "Acorn Atom"
    // BASIC, floating point, the disc pack's DOS, and the kernel (4K each); then the Econet
    // NFS for the utility socket at #A000, if you have it (it isn't included).
    override val roms = listOf("atom-basic.rom", "atom-float.rom", "atom-dos.rom", "atom-kernel.rom", "atom-nfs.rom")
    override val models = listOf(ModelInfo(1, "Acorn Atom", "fully expanded, with the disc pack; UEF/ATM tapes and disks"))
    override val fileTypes = setOf("uef", "atm", "tap", "dsk", "40t", "atd")
    override fun layoutFor(model: Int) = AtomLayout.layout
    override val joystickTypes = listOf(JoystickType.BBC_ZX_SPACE, JoystickType.BBC_ZX_RETURN, JoystickType.BBC_CURSOR)
    override fun joystickKeys(type: JoystickType, bits: Int): List<Int> {
        val keys = ArrayList<Int>(6)
        val zx = type != JoystickType.BBC_CURSOR
        if (bits and NativeMachine.JOY_UP != 0) keys += if (zx) listOf(3 * 8 + 2) else listOf(AtomLayout.SHIFT, AtomLayout.UPDOWN)
        if (bits and NativeMachine.JOY_DOWN != 0) keys += if (zx) listOf(8 * 8 + 3) else listOf(AtomLayout.UPDOWN)
        if (bits and NativeMachine.JOY_LEFT != 0) keys += if (zx) listOf(1 * 8 + 5) else listOf(AtomLayout.SHIFT, AtomLayout.LEFTRIGHT)
        if (bits and NativeMachine.JOY_RIGHT != 0) keys += if (zx) listOf(3 * 8 + 5) else listOf(AtomLayout.LEFTRIGHT)
        if (bits and NativeMachine.JOY_FIRE != 0) keys += if (type == JoystickType.BBC_ZX_RETURN) AtomLayout.RETURN else AtomLayout.SPACE
        return keys
    }
    override fun physicalKey(keyCode: Int, model: Int): IntArray? = when (keyCode) {
        KeyEvent.KEYCODE_ENTER, KeyEvent.KEYCODE_NUMPAD_ENTER -> intArrayOf(AtomLayout.RETURN)
        KeyEvent.KEYCODE_SPACE -> intArrayOf(AtomLayout.SPACE)
        KeyEvent.KEYCODE_SHIFT_LEFT, KeyEvent.KEYCODE_SHIFT_RIGHT -> intArrayOf(AtomLayout.SHIFT)
        KeyEvent.KEYCODE_CTRL_LEFT, KeyEvent.KEYCODE_CTRL_RIGHT -> intArrayOf(AtomLayout.CTRL)
        KeyEvent.KEYCODE_ESCAPE -> intArrayOf(AtomLayout.ESC)
        KeyEvent.KEYCODE_DEL -> intArrayOf(AtomLayout.DELETE)
        KeyEvent.KEYCODE_TAB -> intArrayOf(AtomLayout.COPY)
        KeyEvent.KEYCODE_DPAD_DOWN -> intArrayOf(AtomLayout.UPDOWN)
        KeyEvent.KEYCODE_DPAD_UP -> intArrayOf(AtomLayout.SHIFT, AtomLayout.UPDOWN)
        KeyEvent.KEYCODE_DPAD_RIGHT -> intArrayOf(AtomLayout.LEFTRIGHT)
        KeyEvent.KEYCODE_DPAD_LEFT -> intArrayOf(AtomLayout.SHIFT, AtomLayout.LEFTRIGHT)
        KeyEvent.KEYCODE_F12 -> intArrayOf(AtomLayout.BREAK)
        else -> byLabel(keyCode, AtomLayout.layout)
    }
    override fun defaultAction(b: PadButton) = when (b) {
        PadButton.B -> "key:${AtomLayout.SPACE}"
        PadButton.X -> "key:${AtomLayout.RETURN}"
        PadButton.Y -> "key:${AtomLayout.ESC}"
        else -> commonDefault(b)
    }
}

object AcornSystemProfile : MachineProfile() {
    override val family = "acornsys"
    override val nativeId = NativeMachine.ACORNSYS
    override val familyName = "Acorn System"
    // The System 3's DOS and the System 5's (4K each), the 80-column character ROM, System BASIC
    // and its floating point; the teletext characters are the BBC's.
    override val roms = listOf("acornsys-dos3.rom", "acornsys-dos5.rom", "acornsys-char80.rom", "acornsys-basic.rom", "acornsys-float.rom", "bbc-teletext.rom")
    override val models = listOf(
        ModelInfo(3, "Acorn System 3", "the 1980 rack computer: 6502 at 1 MHz, teletext screen, Acorn DOS (GO C2B2 for BASIC)"),
        ModelInfo(5, "Acorn System 5", "the last of them, 1982: 6502A at 2 MHz, 80 columns, Acorn DOS (GO C2B2 for BASIC)"),
    )
    override val fileTypes = setOf("ssd")
    override fun layoutFor(model: Int) = AcornSystemLayout.layout
    override fun physicalKey(keyCode: Int, model: Int): IntArray? = when (keyCode) {
        KeyEvent.KEYCODE_ENTER, KeyEvent.KEYCODE_NUMPAD_ENTER -> intArrayOf(AcornSystemLayout.RETURN)
        KeyEvent.KEYCODE_SPACE -> intArrayOf(AcornSystemLayout.SPACE)
        KeyEvent.KEYCODE_SHIFT_LEFT, KeyEvent.KEYCODE_SHIFT_RIGHT -> intArrayOf(AcornSystemLayout.SHIFT)
        KeyEvent.KEYCODE_CTRL_LEFT, KeyEvent.KEYCODE_CTRL_RIGHT -> intArrayOf(AcornSystemLayout.CTRL)
        KeyEvent.KEYCODE_CAPS_LOCK -> intArrayOf(AcornSystemLayout.CAPS)
        KeyEvent.KEYCODE_ESCAPE -> intArrayOf(AcornSystemLayout.ESC)
        KeyEvent.KEYCODE_DEL -> intArrayOf(AcornSystemLayout.DELETE)
        KeyEvent.KEYCODE_TAB -> intArrayOf(AcornSystemLayout.TAB)
        KeyEvent.KEYCODE_MOVE_END -> intArrayOf(AcornSystemLayout.COPY)
        KeyEvent.KEYCODE_DPAD_UP -> intArrayOf(AcornSystemLayout.UP)
        KeyEvent.KEYCODE_DPAD_DOWN -> intArrayOf(AcornSystemLayout.DOWN)
        KeyEvent.KEYCODE_DPAD_LEFT -> intArrayOf(AcornSystemLayout.LEFT)
        KeyEvent.KEYCODE_DPAD_RIGHT -> intArrayOf(AcornSystemLayout.RIGHT)
        KeyEvent.KEYCODE_F12 -> intArrayOf(AcornSystemLayout.BREAK)
        else -> byLabel(keyCode, AcornSystemLayout.layout)
    }
    override fun defaultAction(b: PadButton) = when (b) {
        PadButton.B -> "key:${AcornSystemLayout.SPACE}"
        PadButton.X -> "key:${AcornSystemLayout.RETURN}"
        PadButton.Y -> "key:${AcornSystemLayout.ESC}"
        else -> commonDefault(b)
    }
    /** An Acorn DOS disc by its catalogue: something that starts at System BASIC's entry, &C2B2. */
    fun isSystemDisc(d: ByteArray): Boolean {
        if (d.size < 512 || d[0x105].toInt() and 7 != 0) return false
        return (0 until (d[0x105].toInt() and 0xFF) / 8).any { d[0x10A + it * 8] == 0xB2.toByte() && d[0x10B + it * 8] == 0xC2.toByte() }
    }
}

object OricProfile : MachineProfile() {
    override val family = "oric"
    override val nativeId = NativeMachine.ORIC
    override val familyName = "Oric"
    override val roms = listOf("oric-atmos.rom", "oric1.rom", "oric-microdisc.rom")
    override val models = listOf(
        ModelInfo(1, "Oric Atmos", "48K, BASIC 1.1; TAP tapes, Microdisc DSK disks"),
        ModelInfo(2, "Oric-1", "48K, BASIC 1.0"),
    )
    override val fileTypes = setOf("tap", "dsk")
    override fun layoutFor(model: Int) = if (model == 2) OricLayout.oric1 else OricLayout.layout
    override val joystickTypes = listOf(JoystickType.BBC_CURSOR)
    override fun joystickKeys(type: JoystickType, bits: Int): List<Int> {
        val keys = ArrayList<Int>(5)
        if (bits and NativeMachine.JOY_UP != 0) keys += OricLayout.UP
        if (bits and NativeMachine.JOY_DOWN != 0) keys += OricLayout.DOWN
        if (bits and NativeMachine.JOY_LEFT != 0) keys += OricLayout.LEFT
        if (bits and NativeMachine.JOY_RIGHT != 0) keys += OricLayout.RIGHT
        if (bits and NativeMachine.JOY_FIRE != 0) keys += OricLayout.SPACE
        return keys
    }
    override fun physicalKey(keyCode: Int, model: Int): IntArray? = when (keyCode) {
        KeyEvent.KEYCODE_ENTER, KeyEvent.KEYCODE_NUMPAD_ENTER -> intArrayOf(OricLayout.RETURN)
        KeyEvent.KEYCODE_SPACE -> intArrayOf(OricLayout.SPACE)
        KeyEvent.KEYCODE_SHIFT_LEFT -> intArrayOf(OricLayout.LSHIFT)
        KeyEvent.KEYCODE_SHIFT_RIGHT -> intArrayOf(OricLayout.RSHIFT)
        KeyEvent.KEYCODE_CTRL_LEFT, KeyEvent.KEYCODE_CTRL_RIGHT -> intArrayOf(OricLayout.CTRL)
        KeyEvent.KEYCODE_ALT_LEFT, KeyEvent.KEYCODE_ALT_RIGHT -> intArrayOf(OricLayout.FUNCT)
        KeyEvent.KEYCODE_ESCAPE -> intArrayOf(OricLayout.ESC)
        KeyEvent.KEYCODE_DEL -> intArrayOf(OricLayout.DEL)
        KeyEvent.KEYCODE_DPAD_UP -> intArrayOf(OricLayout.UP)
        KeyEvent.KEYCODE_DPAD_DOWN -> intArrayOf(OricLayout.DOWN)
        KeyEvent.KEYCODE_DPAD_LEFT -> intArrayOf(OricLayout.LEFT)
        KeyEvent.KEYCODE_DPAD_RIGHT -> intArrayOf(OricLayout.RIGHT)
        KeyEvent.KEYCODE_MINUS -> intArrayOf(27)
        KeyEvent.KEYCODE_EQUALS -> intArrayOf(63)
        KeyEvent.KEYCODE_BACKSLASH -> intArrayOf(30)
        KeyEvent.KEYCODE_LEFT_BRACKET -> intArrayOf(47)
        KeyEvent.KEYCODE_RIGHT_BRACKET -> intArrayOf(46)
        KeyEvent.KEYCODE_SEMICOLON -> intArrayOf(26)
        KeyEvent.KEYCODE_APOSTROPHE -> intArrayOf(31)
        KeyEvent.KEYCODE_COMMA -> intArrayOf(33)
        KeyEvent.KEYCODE_PERIOD -> intArrayOf(34)
        KeyEvent.KEYCODE_SLASH -> intArrayOf(59)
        else -> byLabel(keyCode, OricLayout.layout)
    }
    override fun defaultAction(b: PadButton) = when (b) {
        PadButton.B -> "key:${OricLayout.SPACE}"
        PadButton.X -> "key:${OricLayout.RETURN}"
        PadButton.Y -> "key:${OricLayout.ESC}"
        else -> commonDefault(b)
    }
}

object DragonProfile : MachineProfile() {
    override val family = "dragon"
    override val nativeId = NativeMachine.DRAGON
    override val familyName = "Dragon"
    override val roms = listOf("dragon32.rom", "dragon64.rom", "dragondos.rom")
    override val models = listOf(
        ModelInfo(32, "Dragon 32", "32K; CAS tapes and ROM cartridges"),
        ModelInfo(64, "Dragon 64", "64K; type EXEC for the 64K BASIC"),
    )
    override val fileTypes = setOf("cas", "ccc", "vdk", "dsk")
    override fun layoutFor(model: Int) = if (model == 64) DragonLayout.layout64 else DragonLayout.layout
    override fun physicalKey(keyCode: Int, model: Int): IntArray? = when (keyCode) {
        KeyEvent.KEYCODE_ENTER, KeyEvent.KEYCODE_NUMPAD_ENTER -> intArrayOf(DragonLayout.ENTER)
        KeyEvent.KEYCODE_SPACE -> intArrayOf(DragonLayout.SPACE)
        KeyEvent.KEYCODE_SHIFT_LEFT, KeyEvent.KEYCODE_SHIFT_RIGHT -> intArrayOf(DragonLayout.SHIFT)
        KeyEvent.KEYCODE_ESCAPE -> intArrayOf(DragonLayout.BREAK)
        KeyEvent.KEYCODE_DEL -> intArrayOf(DragonLayout.LEFT)
        KeyEvent.KEYCODE_HOME -> intArrayOf(DragonLayout.CLEAR)
        KeyEvent.KEYCODE_DPAD_UP -> intArrayOf(DragonLayout.UP)
        KeyEvent.KEYCODE_DPAD_DOWN -> intArrayOf(DragonLayout.DOWN)
        KeyEvent.KEYCODE_DPAD_LEFT -> intArrayOf(DragonLayout.LEFT)
        KeyEvent.KEYCODE_DPAD_RIGHT -> intArrayOf(DragonLayout.RIGHT)
        KeyEvent.KEYCODE_SEMICOLON -> intArrayOf(11)
        KeyEvent.KEYCODE_COMMA -> intArrayOf(12)
        KeyEvent.KEYCODE_MINUS -> intArrayOf(13)
        KeyEvent.KEYCODE_PERIOD -> intArrayOf(14)
        KeyEvent.KEYCODE_SLASH -> intArrayOf(15)
        KeyEvent.KEYCODE_AT -> intArrayOf(16)
        else -> byLabel(keyCode, DragonLayout.layout)
    }
    override fun defaultAction(b: PadButton) = when (b) {
        PadButton.B -> "key:${DragonLayout.SPACE}"
        PadButton.X -> "key:${DragonLayout.ENTER}"
        PadButton.Y -> "key:${DragonLayout.BREAK}"
        else -> commonDefault(b)
    }
}

object CocoProfile : MachineProfile() {
    override val family = "coco"
    override val nativeId = NativeMachine.COCO
    override val familyName = "CoCo"
    override val roms = listOf("coco2.rom", "coco-disk.rom")
    override val models = listOf(
        ModelInfo(2, "Tandy Color Computer 2", "64K Extended Color BASIC; CAS tapes and ROM cartridges"),
    )
    override val fileTypes = setOf("cas", "ccc", "dsk")
    override fun layoutFor(model: Int) = CocoLayout.layout
    override fun physicalKey(keyCode: Int, model: Int): IntArray? = when (keyCode) {
        KeyEvent.KEYCODE_ENTER, KeyEvent.KEYCODE_NUMPAD_ENTER -> intArrayOf(CocoLayout.ENTER)
        KeyEvent.KEYCODE_SPACE -> intArrayOf(CocoLayout.SPACE)
        KeyEvent.KEYCODE_SHIFT_LEFT, KeyEvent.KEYCODE_SHIFT_RIGHT -> intArrayOf(CocoLayout.SHIFT)
        KeyEvent.KEYCODE_ESCAPE -> intArrayOf(CocoLayout.BREAK)
        KeyEvent.KEYCODE_DEL -> intArrayOf(CocoLayout.LEFT)
        KeyEvent.KEYCODE_HOME -> intArrayOf(CocoLayout.CLEAR)
        KeyEvent.KEYCODE_DPAD_UP -> intArrayOf(CocoLayout.UP)
        KeyEvent.KEYCODE_DPAD_DOWN -> intArrayOf(CocoLayout.DOWN)
        KeyEvent.KEYCODE_DPAD_LEFT -> intArrayOf(CocoLayout.LEFT)
        KeyEvent.KEYCODE_DPAD_RIGHT -> intArrayOf(CocoLayout.RIGHT)
        KeyEvent.KEYCODE_SEMICOLON -> intArrayOf(43)
        KeyEvent.KEYCODE_COMMA -> intArrayOf(44)
        KeyEvent.KEYCODE_MINUS -> intArrayOf(45)
        KeyEvent.KEYCODE_PERIOD -> intArrayOf(46)
        KeyEvent.KEYCODE_SLASH -> intArrayOf(47)
        KeyEvent.KEYCODE_AT -> intArrayOf(0)
        else -> byLabel(keyCode, CocoLayout.layout)
    }
    override fun defaultAction(b: PadButton) = when (b) {
        PadButton.B -> "key:${CocoLayout.SPACE}"
        PadButton.X -> "key:${CocoLayout.ENTER}"
        PadButton.Y -> "key:${CocoLayout.BREAK}"
        else -> commonDefault(b)
    }
}

object PcProfile : MachineProfile() {
    override val family = "pc"
    override val nativeId = NativeMachine.PC
    override val familyName = "PC"
    // IBM XT BIOS + BASIC, Tandy 1000 SX BIOS, CGA character set, FreeDOS boot floppy.
    override val roms = listOf("pcxt.rom", "tandy1000.rom", "cga-font.rom", "pc-freedos.img")
    override val models = listOf(
        ModelInfo(1, "IBM PC/XT", "8088 with CGA graphics and the PC speaker"),
        ModelInfo(2, "Tandy 1000 SX", "16-colour graphics and 3-voice sound"),
    )
    override val fileTypes = setOf("img", "ima", "vfd", "flp", "hdd", "vhd", "hdf")
    // A Microsoft serial mouse on COM1, with CuteMouse loaded by FreeDOS.
    override val hasMouse = true
    override fun layoutFor(model: Int) = if (model == 2) PcLayout.tandyCompact else PcLayout.xtCompact
    override fun classicLayoutFor(model: Int) = if (model == 2) PcLayout.tandy else PcLayout.xt
    override val joystickTypes = listOf(JoystickType.BBC_CURSOR, JoystickType.BBC_ANALOGUE)
    override fun joystickKeys(type: JoystickType, bits: Int): List<Int> {
        if (type != JoystickType.BBC_CURSOR) return emptyList()
        val keys = ArrayList<Int>(5)
        if (bits and NativeMachine.JOY_UP != 0) keys += PcLayout.UP
        if (bits and NativeMachine.JOY_DOWN != 0) keys += PcLayout.DOWN
        if (bits and NativeMachine.JOY_LEFT != 0) keys += PcLayout.LEFT
        if (bits and NativeMachine.JOY_RIGHT != 0) keys += PcLayout.RIGHT
        if (bits and NativeMachine.JOY_FIRE != 0) keys += PcLayout.SPACE
        return keys
    }
    private val KEYS: Map<Int, Int> by lazy {
        val m = HashMap<Int, Int>()
        val letters = "QWERTYUIOP" to 0x10
        letters.first.forEachIndexed { i, ch -> m[KeyEvent.KEYCODE_A + (ch - 'A')] = letters.second + i }
        "ASDFGHJKL".forEachIndexed { i, ch -> m[KeyEvent.KEYCODE_A + (ch - 'A')] = 0x1E + i }
        "ZXCVBNM".forEachIndexed { i, ch -> m[KeyEvent.KEYCODE_A + (ch - 'A')] = 0x2C + i }
        for (d in 1..9) m[KeyEvent.KEYCODE_0 + d] = 0x01 + d
        m[KeyEvent.KEYCODE_0] = 0x0B
        for (n in 1..10) m[KeyEvent.KEYCODE_F1 + n - 1] = 0x3A + n
        m[KeyEvent.KEYCODE_F11] = 0x157; m[KeyEvent.KEYCODE_F12] = 0x158
        m[KeyEvent.KEYCODE_ESCAPE] = 0x01; m[KeyEvent.KEYCODE_MINUS] = 0x0C; m[KeyEvent.KEYCODE_EQUALS] = 0x0D
        m[KeyEvent.KEYCODE_DEL] = 0x0E; m[KeyEvent.KEYCODE_TAB] = 0x0F; m[KeyEvent.KEYCODE_LEFT_BRACKET] = 0x1A
        m[KeyEvent.KEYCODE_RIGHT_BRACKET] = 0x1B; m[KeyEvent.KEYCODE_ENTER] = 0x1C; m[KeyEvent.KEYCODE_NUMPAD_ENTER] = 0x11C
        m[KeyEvent.KEYCODE_CTRL_LEFT] = 0x1D; m[KeyEvent.KEYCODE_CTRL_RIGHT] = 0x1D
        m[KeyEvent.KEYCODE_SEMICOLON] = 0x27; m[KeyEvent.KEYCODE_APOSTROPHE] = 0x28; m[KeyEvent.KEYCODE_GRAVE] = 0x29
        m[KeyEvent.KEYCODE_SHIFT_LEFT] = 0x2A; m[KeyEvent.KEYCODE_BACKSLASH] = 0x2B; m[KeyEvent.KEYCODE_COMMA] = 0x33
        m[KeyEvent.KEYCODE_PERIOD] = 0x34; m[KeyEvent.KEYCODE_SLASH] = 0x35; m[KeyEvent.KEYCODE_SHIFT_RIGHT] = 0x36
        m[KeyEvent.KEYCODE_NUMPAD_MULTIPLY] = 0x37; m[KeyEvent.KEYCODE_ALT_LEFT] = 0x38; m[KeyEvent.KEYCODE_ALT_RIGHT] = 0x38
        m[KeyEvent.KEYCODE_SPACE] = 0x39; m[KeyEvent.KEYCODE_CAPS_LOCK] = 0x3A; m[KeyEvent.KEYCODE_NUM_LOCK] = 0x45
        m[KeyEvent.KEYCODE_SCROLL_LOCK] = 0x46
        m[KeyEvent.KEYCODE_NUMPAD_7] = 0x47; m[KeyEvent.KEYCODE_NUMPAD_8] = 0x48; m[KeyEvent.KEYCODE_NUMPAD_9] = 0x49
        m[KeyEvent.KEYCODE_NUMPAD_SUBTRACT] = 0x4A; m[KeyEvent.KEYCODE_NUMPAD_4] = 0x4B; m[KeyEvent.KEYCODE_NUMPAD_5] = 0x4C
        m[KeyEvent.KEYCODE_NUMPAD_6] = 0x4D; m[KeyEvent.KEYCODE_NUMPAD_ADD] = 0x4E; m[KeyEvent.KEYCODE_NUMPAD_1] = 0x4F
        m[KeyEvent.KEYCODE_NUMPAD_2] = 0x50; m[KeyEvent.KEYCODE_NUMPAD_3] = 0x51; m[KeyEvent.KEYCODE_NUMPAD_0] = 0x52
        m[KeyEvent.KEYCODE_NUMPAD_DOT] = 0x53
        m[KeyEvent.KEYCODE_MOVE_HOME] = 0x147; m[KeyEvent.KEYCODE_DPAD_UP] = 0x148; m[KeyEvent.KEYCODE_PAGE_UP] = 0x149
        m[KeyEvent.KEYCODE_DPAD_LEFT] = 0x14B; m[KeyEvent.KEYCODE_DPAD_RIGHT] = 0x14D; m[KeyEvent.KEYCODE_MOVE_END] = 0x14F
        m[KeyEvent.KEYCODE_DPAD_DOWN] = 0x150; m[KeyEvent.KEYCODE_PAGE_DOWN] = 0x151; m[KeyEvent.KEYCODE_INSERT] = 0x152
        m[KeyEvent.KEYCODE_FORWARD_DEL] = 0x153; m[KeyEvent.KEYCODE_SYSRQ] = 0x37
        m
    }
    override fun physicalKey(keyCode: Int, model: Int): IntArray? = KEYS[keyCode]?.let { intArrayOf(it) }
    override fun defaultAction(b: PadButton) = when (b) {
        PadButton.B -> "key:${PcLayout.ENTER}"
        PadButton.X -> "key:${PcLayout.ESC}"
        PadButton.Y -> "key:${PcLayout.ALT}"
        else -> commonDefault(b)
    }
}

object Pc1512Profile : MachineProfile() {
    override val family = "pc1512"
    override val nativeId = NativeMachine.PC1512
    override val familyName = "Amstrad PC1512"
    // The 16K BIOS (40044 and 40043 interleaved) + the 8K 40045 character ROM; the FreeDOS boot floppy.
    override val roms = listOf("pc1512.rom", "pc-freedos.img")
    override val models = listOf(ModelInfo(1, "PC1512", "8086 at 8 MHz, 512K, CGA plus 640 x 200 in 16 colours, the Amstrad mouse and joystick"))
    override val fileTypes = PcProfile.fileTypes
    // The Amstrad mouse, on its own port.
    override val hasMouse = true
    private val compact by lazy { PcLayout.xtCompact.rebranded(Themes.AMSTRAD_PC1512, "Amstrad PC1512") }
    private val classic by lazy { PcLayout.xt.rebranded(Themes.AMSTRAD_PC1512, "Amstrad PC1512") }
    override fun layoutFor(model: Int) = compact
    override fun classicLayoutFor(model: Int) = classic
    override val joystickTypes = listOf(JoystickType.AMSTRAD_PC, JoystickType.BBC_CURSOR)
    override fun joystickKeys(type: JoystickType, bits: Int): List<Int> = PcProfile.joystickKeys(type, bits)
    override fun physicalKey(keyCode: Int, model: Int): IntArray? = PcProfile.physicalKey(keyCode, 1)
    override fun defaultAction(b: PadButton) = PcProfile.defaultAction(b)
}

object Pc1640Profile : MachineProfile() {
    override val family = "pc1640"
    override val nativeId = NativeMachine.PC1640
    override val familyName = "Amstrad PC1640"
    // The 16K BIOS (40044 and 40043 interleaved) + the IGA's 32K EGA BIOS (40100); the FreeDOS boot floppy.
    override val roms = listOf("pc1640.rom", "pc-freedos.img")
    override val models = listOf(ModelInfo(1, "PC1640", "8086 at 8 MHz, 640K, EGA (the Paradise IGA), the Amstrad mouse and joystick"))
    override val fileTypes = PcProfile.fileTypes
    override val hasMouse = true
    private val compact by lazy { PcLayout.xtCompact.rebranded(Themes.AMSTRAD_PC1640, "Amstrad PC1640") }
    private val classic by lazy { PcLayout.xt.rebranded(Themes.AMSTRAD_PC1640, "Amstrad PC1640") }
    override fun layoutFor(model: Int) = compact
    override fun classicLayoutFor(model: Int) = classic
    override val joystickTypes = Pc1512Profile.joystickTypes
    override fun joystickKeys(type: JoystickType, bits: Int): List<Int> = PcProfile.joystickKeys(type, bits)
    override fun physicalKey(keyCode: Int, model: Int): IntArray? = PcProfile.physicalKey(keyCode, 1)
    override fun defaultAction(b: PadButton) = PcProfile.defaultAction(b)
}

object Pc486Profile : MachineProfile() {
    override val family = "pc486"
    override val nativeId = NativeMachine.PC486
    override val familyName = "486 PC"
    // SeaBIOS and SeaVGABIOS (both LGPL), then the FreeDOS floppy the hard disks are made from.
    override val roms = listOf("seabios.bin", "vgabios-stdvga.bin")
    override val models = listOf(
        ModelInfo(66, "486DX2-66 PC", "SVGA, Sound Blaster 16, CD-ROM, 32 MB"),
        ModelInfo(100, "486DX4-100 PC", "The fastest 486: the same PC with a 100 MHz CPU"),
        ModelInfo(33, "486DX-33 PC", "The same PC at 33 MHz, for games that run too fast"),
    )
    override val fileTypes = setOf("img", "ima", "vfd", "flp", "hdd", "vhd", "hdf", "iso", "cue")
    // A PS/2 mouse, with CuteMouse loaded by FreeDOS.
    override val hasMouse = true
    override fun layoutFor(model: Int) = PcLayout.at101Compact
    override fun classicLayoutFor(model: Int) = PcLayout.at101
    override val joystickTypes = listOf(JoystickType.BBC_CURSOR, JoystickType.BBC_ANALOGUE)
    override fun joystickKeys(type: JoystickType, bits: Int): List<Int> {
        if (type != JoystickType.BBC_CURSOR) return emptyList()
        val keys = ArrayList<Int>(5)
        if (bits and NativeMachine.JOY_UP != 0) keys += PcLayout.UP
        if (bits and NativeMachine.JOY_DOWN != 0) keys += PcLayout.DOWN
        if (bits and NativeMachine.JOY_LEFT != 0) keys += PcLayout.LEFT
        if (bits and NativeMachine.JOY_RIGHT != 0) keys += PcLayout.RIGHT
        if (bits and NativeMachine.JOY_FIRE != 0) keys += PcLayout.CTRL
        return keys
    }
    private val KEYS: Map<Int, Int> by lazy {
        val m = HashMap<Int, Int>()
        "QWERTYUIOP".forEachIndexed { i, ch -> m[KeyEvent.KEYCODE_A + (ch - 'A')] = 0x10 + i }
        "ASDFGHJKL".forEachIndexed { i, ch -> m[KeyEvent.KEYCODE_A + (ch - 'A')] = 0x1E + i }
        "ZXCVBNM".forEachIndexed { i, ch -> m[KeyEvent.KEYCODE_A + (ch - 'A')] = 0x2C + i }
        for (d in 1..9) m[KeyEvent.KEYCODE_0 + d] = 0x01 + d
        m[KeyEvent.KEYCODE_0] = 0x0B
        for (n in 1..10) m[KeyEvent.KEYCODE_F1 + n - 1] = 0x3A + n
        m[KeyEvent.KEYCODE_F11] = 0x57; m[KeyEvent.KEYCODE_F12] = 0x58
        m[KeyEvent.KEYCODE_ESCAPE] = 0x01; m[KeyEvent.KEYCODE_MINUS] = 0x0C; m[KeyEvent.KEYCODE_EQUALS] = 0x0D
        m[KeyEvent.KEYCODE_DEL] = 0x0E; m[KeyEvent.KEYCODE_TAB] = 0x0F; m[KeyEvent.KEYCODE_LEFT_BRACKET] = 0x1A
        m[KeyEvent.KEYCODE_RIGHT_BRACKET] = 0x1B; m[KeyEvent.KEYCODE_ENTER] = 0x1C; m[KeyEvent.KEYCODE_NUMPAD_ENTER] = 0x11C
        m[KeyEvent.KEYCODE_CTRL_LEFT] = 0x1D; m[KeyEvent.KEYCODE_CTRL_RIGHT] = 0x11D
        m[KeyEvent.KEYCODE_SEMICOLON] = 0x27; m[KeyEvent.KEYCODE_APOSTROPHE] = 0x28; m[KeyEvent.KEYCODE_GRAVE] = 0x29
        m[KeyEvent.KEYCODE_SHIFT_LEFT] = 0x2A; m[KeyEvent.KEYCODE_BACKSLASH] = 0x2B; m[KeyEvent.KEYCODE_COMMA] = 0x33
        m[KeyEvent.KEYCODE_PERIOD] = 0x34; m[KeyEvent.KEYCODE_SLASH] = 0x35; m[KeyEvent.KEYCODE_SHIFT_RIGHT] = 0x36
        m[KeyEvent.KEYCODE_NUMPAD_MULTIPLY] = 0x37; m[KeyEvent.KEYCODE_ALT_LEFT] = 0x38; m[KeyEvent.KEYCODE_ALT_RIGHT] = 0x138
        m[KeyEvent.KEYCODE_SPACE] = 0x39; m[KeyEvent.KEYCODE_CAPS_LOCK] = 0x3A; m[KeyEvent.KEYCODE_NUM_LOCK] = 0x45
        m[KeyEvent.KEYCODE_SCROLL_LOCK] = 0x46; m[KeyEvent.KEYCODE_NUMPAD_DIVIDE] = 0x135
        m[KeyEvent.KEYCODE_NUMPAD_7] = 0x47; m[KeyEvent.KEYCODE_NUMPAD_8] = 0x48; m[KeyEvent.KEYCODE_NUMPAD_9] = 0x49
        m[KeyEvent.KEYCODE_NUMPAD_SUBTRACT] = 0x4A; m[KeyEvent.KEYCODE_NUMPAD_4] = 0x4B; m[KeyEvent.KEYCODE_NUMPAD_5] = 0x4C
        m[KeyEvent.KEYCODE_NUMPAD_6] = 0x4D; m[KeyEvent.KEYCODE_NUMPAD_ADD] = 0x4E; m[KeyEvent.KEYCODE_NUMPAD_1] = 0x4F
        m[KeyEvent.KEYCODE_NUMPAD_2] = 0x50; m[KeyEvent.KEYCODE_NUMPAD_3] = 0x51; m[KeyEvent.KEYCODE_NUMPAD_0] = 0x52
        m[KeyEvent.KEYCODE_NUMPAD_DOT] = 0x53
        m[KeyEvent.KEYCODE_MOVE_HOME] = 0x147; m[KeyEvent.KEYCODE_DPAD_UP] = 0x148; m[KeyEvent.KEYCODE_PAGE_UP] = 0x149
        m[KeyEvent.KEYCODE_DPAD_LEFT] = 0x14B; m[KeyEvent.KEYCODE_DPAD_RIGHT] = 0x14D; m[KeyEvent.KEYCODE_MOVE_END] = 0x14F
        m[KeyEvent.KEYCODE_DPAD_DOWN] = 0x150; m[KeyEvent.KEYCODE_PAGE_DOWN] = 0x151; m[KeyEvent.KEYCODE_INSERT] = 0x152
        m[KeyEvent.KEYCODE_FORWARD_DEL] = 0x153; m[KeyEvent.KEYCODE_SYSRQ] = 0x201; m[KeyEvent.KEYCODE_BREAK] = 0x200
        m[KeyEvent.KEYCODE_META_LEFT] = 0x15B; m[KeyEvent.KEYCODE_META_RIGHT] = 0x15C
        m
    }
    override fun physicalKey(keyCode: Int, model: Int): IntArray? = KEYS[keyCode]?.let { intArrayOf(it) }
    override fun defaultAction(b: PadButton) = when (b) {
        PadButton.B -> "key:${PcLayout.ENTER}"
        PadButton.X -> "key:${PcLayout.ESC}"
        PadButton.Y -> "key:${PcLayout.ALT}"
        else -> commonDefault(b)
    }
    /** A hard disk image, by size (floppies are at most 2.88 MB). */
    fun isHardDisk(ext: String, size: Long) = ext in setOf("hdd", "vhd", "hdf") || (ext in setOf("img", "ima") && size > 2949120)
    fun isCd(ext: String) = ext == "iso" || ext == "cue"
}

/** The same board a few years on, with the 486 PC's keys, controls and disks. */
object PentiumProfile : MachineProfile() {
    override val family = "pentium"
    override val nativeId = NativeMachine.PENTIUM
    override val familyName = "Pentium PC"
    // SeaBIOS and its video BIOS for the Cirrus card (both LGPL).
    override val roms = listOf("seabios.bin", "vgabios-cirrus.bin")
    override val models = listOf(
        ModelInfo(233, "Pentium 233 MMX", "PCI graphics, Sound Blaster 16, CD-ROM, 16 to 256 MB, 75 to 233 MHz"),
    )
    override val fileTypes = Pc486Profile.fileTypes
    override val hasMouse = true
    override fun layoutFor(model: Int) = PcLayout.at104Compact
    override fun classicLayoutFor(model: Int) = PcLayout.at104
    override val joystickTypes = Pc486Profile.joystickTypes
    override fun joystickKeys(type: JoystickType, bits: Int): List<Int> = Pc486Profile.joystickKeys(type, bits)
    override fun physicalKey(keyCode: Int, model: Int): IntArray? = if (keyCode == KeyEvent.KEYCODE_MENU) intArrayOf(0x15D) else Pc486Profile.physicalKey(keyCode, 66)
    override fun defaultAction(b: PadButton) = Pc486Profile.defaultAction(b)
    val SPEEDS = intArrayOf(233, 200, 166, 150, 133, 120, 100, 90, 75)
    val MEMORY = intArrayOf(16, 32, 64, 128, 256)
}

object AtariStProfile : MachineProfile() {
    override val family = "atarist"
    override val nativeId = NativeMachine.ATARIST
    override val familyName = "Atari ST"
    // UK TOS 1.00, 1.02 and 1.04, then EmuTOS, in the order the native side expects.
    override val roms = listOf("tos100uk.img", "tos102uk.img", "tos104uk.img", "emutos-192uk.img")
    override val models = listOf(
        ModelInfo(104, "Atari 1040 STF (TOS 1.04)", "1 MB; the most compatible TOS"),
        ModelInfo(102, "Atari 520 STFM (TOS 1.02)", "for games that want the Mega ST TOS"),
        ModelInfo(100, "Atari 520 ST (TOS 1.00)", "the original ROM TOS, for older games"),
        ModelInfo(200, "Atari 1040 STF (EmuTOS)", "1 MB; the free TOS, which uses ACSI hard disks by itself"),
    )
    override val fileTypes = setOf("st", "msa", "hd")
    override val hasMouse = true
    private fun stTheme(model: Int) = Themes.ATARI_ST.copy(brandAccent = when (model) { 102 -> "520 STFM"; 100 -> "520 ST"; else -> "1040 STF" })
    private val compactFor = ModelLayouts { m -> if (m == 104 || m == 200) AtariStLayout.compact else AtariStLayout.compact.rebranded(stTheme(m)) }
    private val fullFor = ModelLayouts { m -> if (m == 104 || m == 200) AtariStLayout.full else AtariStLayout.full.rebranded(stTheme(m)) }
    override fun layoutFor(model: Int) = compactFor[model]
    override fun classicLayoutFor(model: Int) = fullFor[model]
    private val KEYS: Map<Int, Int> by lazy {
        val m = HashMap<Int, Int>()
        "QWERTYUIOP".forEachIndexed { i, ch -> m[KeyEvent.KEYCODE_A + (ch - 'A')] = 0x10 + i }
        "ASDFGHJKL".forEachIndexed { i, ch -> m[KeyEvent.KEYCODE_A + (ch - 'A')] = 0x1E + i }
        "ZXCVBNM".forEachIndexed { i, ch -> m[KeyEvent.KEYCODE_A + (ch - 'A')] = 0x2C + i }
        for (d in 1..9) m[KeyEvent.KEYCODE_0 + d] = 0x01 + d
        m[KeyEvent.KEYCODE_0] = 0x0B
        for (n in 1..10) m[KeyEvent.KEYCODE_F1 + n - 1] = 0x3A + n
        m[KeyEvent.KEYCODE_F11] = AtariStLayout.HELP; m[KeyEvent.KEYCODE_F12] = AtariStLayout.UNDO
        m[KeyEvent.KEYCODE_ESCAPE] = 0x01; m[KeyEvent.KEYCODE_MINUS] = 0x0C; m[KeyEvent.KEYCODE_EQUALS] = 0x0D
        m[KeyEvent.KEYCODE_GRAVE] = 0x29; m[KeyEvent.KEYCODE_DEL] = 0x0E; m[KeyEvent.KEYCODE_TAB] = 0x0F
        m[KeyEvent.KEYCODE_LEFT_BRACKET] = 0x1A; m[KeyEvent.KEYCODE_RIGHT_BRACKET] = 0x1B
        m[KeyEvent.KEYCODE_ENTER] = 0x1C; m[KeyEvent.KEYCODE_FORWARD_DEL] = 0x53
        m[KeyEvent.KEYCODE_CTRL_LEFT] = 0x1D; m[KeyEvent.KEYCODE_CTRL_RIGHT] = 0x1D
        m[KeyEvent.KEYCODE_SEMICOLON] = 0x27; m[KeyEvent.KEYCODE_APOSTROPHE] = 0x28; m[KeyEvent.KEYCODE_BACKSLASH] = 0x2B
        m[KeyEvent.KEYCODE_SHIFT_LEFT] = 0x2A; m[KeyEvent.KEYCODE_SHIFT_RIGHT] = 0x36
        m[KeyEvent.KEYCODE_COMMA] = 0x33; m[KeyEvent.KEYCODE_PERIOD] = 0x34; m[KeyEvent.KEYCODE_SLASH] = 0x35
        m[KeyEvent.KEYCODE_ALT_LEFT] = 0x38; m[KeyEvent.KEYCODE_ALT_RIGHT] = 0x38
        m[KeyEvent.KEYCODE_SPACE] = 0x39; m[KeyEvent.KEYCODE_CAPS_LOCK] = 0x3A
        m[KeyEvent.KEYCODE_INSERT] = 0x52; m[KeyEvent.KEYCODE_MOVE_HOME] = 0x47
        m[KeyEvent.KEYCODE_PAGE_UP] = AtariStLayout.HELP; m[KeyEvent.KEYCODE_PAGE_DOWN] = AtariStLayout.UNDO
        m[KeyEvent.KEYCODE_DPAD_UP] = 0x48; m[KeyEvent.KEYCODE_DPAD_DOWN] = 0x50
        m[KeyEvent.KEYCODE_DPAD_LEFT] = 0x4B; m[KeyEvent.KEYCODE_DPAD_RIGHT] = 0x4D
        m[KeyEvent.KEYCODE_NUMPAD_LEFT_PAREN] = 0x63; m[KeyEvent.KEYCODE_NUMPAD_RIGHT_PAREN] = 0x64
        m[KeyEvent.KEYCODE_NUMPAD_DIVIDE] = 0x65; m[KeyEvent.KEYCODE_NUMPAD_MULTIPLY] = 0x66
        m[KeyEvent.KEYCODE_NUMPAD_7] = 0x67; m[KeyEvent.KEYCODE_NUMPAD_8] = 0x68; m[KeyEvent.KEYCODE_NUMPAD_9] = 0x69
        m[KeyEvent.KEYCODE_NUMPAD_SUBTRACT] = 0x4A; m[KeyEvent.KEYCODE_NUMPAD_4] = 0x6A; m[KeyEvent.KEYCODE_NUMPAD_5] = 0x6B
        m[KeyEvent.KEYCODE_NUMPAD_6] = 0x6C; m[KeyEvent.KEYCODE_NUMPAD_ADD] = 0x4E; m[KeyEvent.KEYCODE_NUMPAD_1] = 0x6D
        m[KeyEvent.KEYCODE_NUMPAD_2] = 0x6E; m[KeyEvent.KEYCODE_NUMPAD_3] = 0x6F; m[KeyEvent.KEYCODE_NUMPAD_0] = 0x70
        m[KeyEvent.KEYCODE_NUMPAD_DOT] = 0x71; m[KeyEvent.KEYCODE_NUMPAD_ENTER] = 0x72
        m
    }
    override fun physicalKey(keyCode: Int, model: Int): IntArray? = KEYS[keyCode]?.let { intArrayOf(it) }
    override fun defaultAction(b: PadButton) = when (b) {
        PadButton.B -> "mouseR"
        PadButton.X -> "key:${AtariStLayout.SPACE}"
        PadButton.Y -> "key:${AtariStLayout.RETURN}"
        PadButton.L2 -> "mouse"
        else -> commonDefault(b)
    }
}

object MacProfile : MachineProfile() {
    override val family = "mac"
    override val nativeId = NativeMachine.MAC
    override val familyName = "Macintosh"
    // The Plus ROM, then the bundled System 6.0.8 and System 3.0 disks.
    override val roms = listOf("macplus.rom", "mac-system608.img", "mac-system3.img")
    override val models = listOf(
        ModelInfo(1, "Macintosh Plus", "4 MB; System 6.0.8 in the internal drive, SCSI hard disk"),
        ModelInfo(2, "Macintosh 512Ke", "512K; System 3.0, for early software"),
    )
    override val fileTypes = setOf("dsk", "img", "image", "dc42", "diskcopy", "dc", "hda")
    /** A SCSI hard disk image: .HDA, or anything bigger than a floppy with Apple's partition map. */
    fun isHardDisk(ext: String, head: ByteArray, size: Long) =
        ext == "hda" || (size > 1474560 && head.size >= 2 && head[0] == 'E'.code.toByte() && head[1] == 'R'.code.toByte())
    override val hasMouse = true
    override val stickMouseByDefault = true
    override fun layoutFor(model: Int) = if (model == 2) MacLayout.mac512 else MacLayout.plus
    private val KEYS: Map<Int, Int> by lazy {
        val m = HashMap<Int, Int>()
        val letters = mapOf('A' to 0x00, 'S' to 0x01, 'D' to 0x02, 'F' to 0x03, 'H' to 0x04, 'G' to 0x05, 'Z' to 0x06,
            'X' to 0x07, 'C' to 0x08, 'V' to 0x09, 'B' to 0x0B, 'Q' to 0x0C, 'W' to 0x0D, 'E' to 0x0E, 'R' to 0x0F,
            'Y' to 0x10, 'T' to 0x11, 'O' to 0x1F, 'U' to 0x20, 'I' to 0x22, 'P' to 0x23, 'L' to 0x25, 'J' to 0x26,
            'K' to 0x28, 'N' to 0x2D, 'M' to 0x2E)
        for ((ch, code) in letters) m[KeyEvent.KEYCODE_A + (ch - 'A')] = code
        val digits = intArrayOf(0x1D, 0x12, 0x13, 0x14, 0x15, 0x17, 0x16, 0x1A, 0x1C, 0x19)
        for (d in 0..9) m[KeyEvent.KEYCODE_0 + d] = digits[d]
        m[KeyEvent.KEYCODE_EQUALS] = 0x18; m[KeyEvent.KEYCODE_MINUS] = 0x1B; m[KeyEvent.KEYCODE_RIGHT_BRACKET] = 0x1E
        m[KeyEvent.KEYCODE_LEFT_BRACKET] = 0x21; m[KeyEvent.KEYCODE_ENTER] = 0x24; m[KeyEvent.KEYCODE_APOSTROPHE] = 0x27
        m[KeyEvent.KEYCODE_SEMICOLON] = 0x29; m[KeyEvent.KEYCODE_BACKSLASH] = 0x2A; m[KeyEvent.KEYCODE_COMMA] = 0x2B
        m[KeyEvent.KEYCODE_SLASH] = 0x2C; m[KeyEvent.KEYCODE_PERIOD] = 0x2F; m[KeyEvent.KEYCODE_TAB] = 0x30
        m[KeyEvent.KEYCODE_SPACE] = 0x31; m[KeyEvent.KEYCODE_GRAVE] = 0x32; m[KeyEvent.KEYCODE_DEL] = 0x33
        m[KeyEvent.KEYCODE_FORWARD_DEL] = 0x33
        m[KeyEvent.KEYCODE_META_LEFT] = 0x37; m[KeyEvent.KEYCODE_META_RIGHT] = 0x37
        m[KeyEvent.KEYCODE_CTRL_LEFT] = 0x37; m[KeyEvent.KEYCODE_CTRL_RIGHT] = 0x37
        m[KeyEvent.KEYCODE_SHIFT_LEFT] = 0x38; m[KeyEvent.KEYCODE_SHIFT_RIGHT] = 0x38
        m[KeyEvent.KEYCODE_CAPS_LOCK] = 0x39; m[KeyEvent.KEYCODE_ALT_LEFT] = 0x3A; m[KeyEvent.KEYCODE_ALT_RIGHT] = 0x3A
        m[KeyEvent.KEYCODE_DPAD_UP] = MacLayout.UP; m[KeyEvent.KEYCODE_DPAD_DOWN] = MacLayout.DOWN
        m[KeyEvent.KEYCODE_DPAD_LEFT] = MacLayout.LEFT; m[KeyEvent.KEYCODE_DPAD_RIGHT] = MacLayout.RIGHT
        m[KeyEvent.KEYCODE_NUM_LOCK] = 0x47; m[KeyEvent.KEYCODE_NUMPAD_EQUALS] = 0x51
        m[KeyEvent.KEYCODE_NUMPAD_DIVIDE] = 0x4B; m[KeyEvent.KEYCODE_NUMPAD_MULTIPLY] = 0x43
        m[KeyEvent.KEYCODE_NUMPAD_SUBTRACT] = 0x4E; m[KeyEvent.KEYCODE_NUMPAD_ADD] = 0x45
        m[KeyEvent.KEYCODE_NUMPAD_ENTER] = 0x4C; m[KeyEvent.KEYCODE_NUMPAD_DOT] = 0x41
        val kp = intArrayOf(0x52, 0x53, 0x54, 0x55, 0x56, 0x57, 0x58, 0x59, 0x5B, 0x5C)
        for (d in 0..9) m[KeyEvent.KEYCODE_NUMPAD_0 + d] = kp[d]
        m
    }
    override fun physicalKey(keyCode: Int, model: Int): IntArray? = KEYS[keyCode]?.let { intArrayOf(it) }
    override fun defaultAction(b: PadButton) = when (b) {
        PadButton.A -> "mouseL"
        PadButton.B -> "key:${MacLayout.RETURN}"
        PadButton.X -> "key:${MacLayout.SPACE}"
        PadButton.Y -> "key:${MacLayout.COMMAND}"
        PadButton.L2 -> "mouse"
        else -> commonDefault(b)
    }
}

/** The slot-loading iMac. The models are its colours: the same computer in each. */
object IMacProfile : MachineProfile() {
    override val family = "imac"
    override val nativeId = NativeMachine.IMAC
    override val familyName = "iMac G3"
    // OpenBIOS, and the driver Mac OS uses for its screen (both GPL v2).
    override val roms = listOf("openbios-ppc.elf", "imac-video.ndrv")
    override val models = listOf(
        ModelInfo(1, "iMac G3 (Blueberry)", "PowerPC G3, 64 to 512 MB, hard disk, CD-ROM; bring your own Mac OS 9 CD"),
        ModelInfo(2, "iMac G3 (Grape)", "the same computer, in purple"),
        ModelInfo(3, "iMac G3 (Tangerine)", "the same computer, in orange"),
        ModelInfo(4, "iMac G3 (Lime)", "the same computer, in green"),
        ModelInfo(5, "iMac G3 (Strawberry)", "the same computer, in red"),
        ModelInfo(6, "iMac G3 (Graphite)", "the same computer, in smoky grey"),
    )
    override val fileTypes = setOf("iso", "cue", "toast", "cdr", "img", "hdd", "hda")
    /** CD images: a Mac's are often .toast or .cdr, which are the same as .iso. */
    fun isCd(ext: String) = ext == "iso" || ext == "cue" || ext == "toast" || ext == "cdr"
    fun isHardDisk(ext: String, size: Long) = ext in setOf("img", "hdd", "hda") && size > 2949120
    override val hasMouse = true
    override val stickMouseByDefault = true
    private val compactFor = ModelLayouts { m -> IMacLayout.compact.rebranded(Themes.imac(m)) }
    private val fullFor = ModelLayouts { m -> IMacLayout.full.rebranded(Themes.imac(m)) }
    override fun layoutFor(model: Int) = compactFor[model]
    override fun classicLayoutFor(model: Int) = fullFor[model]
    // The older Macintosh's codes, but for the arrows and what its keyboard hadn't got.
    private val KEYS: Map<Int, Int> by lazy {
        val m = HashMap<Int, Int>()
        val fn = intArrayOf(0x7A, 0x78, 0x63, 0x76, 0x60, 0x61, 0x62, 0x64, 0x65, 0x6D, 0x67, 0x6F)
        for (n in 0..11) m[KeyEvent.KEYCODE_F1 + n] = fn[n]
        m[KeyEvent.KEYCODE_ESCAPE] = IMacLayout.ESC; m[KeyEvent.KEYCODE_FORWARD_DEL] = 0x75; m[KeyEvent.KEYCODE_INSERT] = 0x72
        m[KeyEvent.KEYCODE_MOVE_HOME] = 0x73; m[KeyEvent.KEYCODE_MOVE_END] = 0x77; m[KeyEvent.KEYCODE_PAGE_UP] = 0x74; m[KeyEvent.KEYCODE_PAGE_DOWN] = 0x79
        m[KeyEvent.KEYCODE_CTRL_LEFT] = IMacLayout.CONTROL; m[KeyEvent.KEYCODE_CTRL_RIGHT] = IMacLayout.CONTROL
        m[KeyEvent.KEYCODE_DPAD_UP] = IMacLayout.UP; m[KeyEvent.KEYCODE_DPAD_DOWN] = IMacLayout.DOWN
        m[KeyEvent.KEYCODE_DPAD_LEFT] = IMacLayout.LEFT; m[KeyEvent.KEYCODE_DPAD_RIGHT] = IMacLayout.RIGHT
        m
    }
    override fun physicalKey(keyCode: Int, model: Int): IntArray? = KEYS[keyCode]?.let { intArrayOf(it) } ?: MacProfile.physicalKey(keyCode, 1)
    override fun defaultAction(b: PadButton) = MacProfile.defaultAction(b)
    val MEMORY = intArrayOf(64, 128, 256, 512)
    val SPEEDS = intArrayOf(233, 266, 333, 350, 400, 500, 600)
}

object AmigaProfile : MachineProfile() {
    override val family = "amiga"
    override val nativeId = NativeMachine.AMIGA
    override val familyName = "Amiga"
    override val roms = listOf("kick13.rom", "kick204.rom", "kick31.rom")
    override val models = listOf(
        ModelInfo(500, "Amiga 500", "Kickstart 1.3, 512K + 512K; the classic games machine"),
        ModelInfo(501, "Amiga 500+", "Kickstart 2.04, 1 MB chip RAM; for later games"),
        ModelInfo(1200, "Amiga 1200", "68020, AGA, 2 MB chip RAM, Kickstart 3.1; IDE hard files (HDF)"),
    )
    override val fileTypes = setOf("adf", "adz", "dms", "hdf")

    /** An Amiga hard file: a Rigid Disk Block near the start, or a bare DOS partition. */
    fun isAmigaHardFile(data: ByteArray): Boolean {
        if (data.size < 65536) return false
        for (b in 0 until 16) if (String(data, b * 512, 4, Charsets.ISO_8859_1) == "RDSK") return true
        val t = String(data, 0, 3, Charsets.ISO_8859_1)
        return t == "DOS" || t == "PFS" || t == "SFS"
    }
    override val hasMouse = true
    private fun amigaTheme(model: Int) = Themes.AMIGA500.copy(brandAccent = if (model == 1200) "1200" else "500 Plus")
    private val compactFor = ModelLayouts { m -> if (m == 500) AmigaLayout.a500 else AmigaLayout.a500.rebranded(amigaTheme(m)) }
    private val fullFor = ModelLayouts { m -> if (m == 500) AmigaLayout.a500Full else AmigaLayout.a500Full.rebranded(amigaTheme(m)) }
    override fun layoutFor(model: Int) = compactFor[model]
    override fun classicLayoutFor(model: Int) = fullFor[model]
    private val KEYS: Map<Int, Int> by lazy {
        val m = HashMap<Int, Int>()
        "QWERTYUIOP".forEachIndexed { i, ch -> m[KeyEvent.KEYCODE_A + (ch - 'A')] = 0x10 + i }
        "ASDFGHJKL".forEachIndexed { i, ch -> m[KeyEvent.KEYCODE_A + (ch - 'A')] = 0x20 + i }
        "ZXCVBNM".forEachIndexed { i, ch -> m[KeyEvent.KEYCODE_A + (ch - 'A')] = 0x31 + i }
        for (d in 1..9) m[KeyEvent.KEYCODE_0 + d] = d
        m[KeyEvent.KEYCODE_0] = 0x0A
        for (n in 0..9) m[KeyEvent.KEYCODE_F1 + n] = 0x50 + n
        m[KeyEvent.KEYCODE_GRAVE] = 0x00; m[KeyEvent.KEYCODE_MINUS] = 0x0B; m[KeyEvent.KEYCODE_EQUALS] = 0x0C
        m[KeyEvent.KEYCODE_BACKSLASH] = 0x0D; m[KeyEvent.KEYCODE_DEL] = 0x41; m[KeyEvent.KEYCODE_FORWARD_DEL] = 0x46
        m[KeyEvent.KEYCODE_TAB] = 0x42; m[KeyEvent.KEYCODE_LEFT_BRACKET] = 0x1A; m[KeyEvent.KEYCODE_RIGHT_BRACKET] = 0x1B
        m[KeyEvent.KEYCODE_ENTER] = 0x44; m[KeyEvent.KEYCODE_SEMICOLON] = 0x29; m[KeyEvent.KEYCODE_APOSTROPHE] = 0x2A
        m[KeyEvent.KEYCODE_COMMA] = 0x38; m[KeyEvent.KEYCODE_PERIOD] = 0x39; m[KeyEvent.KEYCODE_SLASH] = 0x3A
        m[KeyEvent.KEYCODE_SPACE] = 0x40; m[KeyEvent.KEYCODE_CTRL_LEFT] = 0x63; m[KeyEvent.KEYCODE_CTRL_RIGHT] = 0x63
        m[KeyEvent.KEYCODE_CAPS_LOCK] = 0x62; m[KeyEvent.KEYCODE_SHIFT_LEFT] = 0x60; m[KeyEvent.KEYCODE_SHIFT_RIGHT] = 0x61
        m[KeyEvent.KEYCODE_ALT_LEFT] = 0x64; m[KeyEvent.KEYCODE_ALT_RIGHT] = 0x65
        m[KeyEvent.KEYCODE_META_LEFT] = 0x66; m[KeyEvent.KEYCODE_META_RIGHT] = 0x67
        m[KeyEvent.KEYCODE_INSERT] = 0x5F; m[KeyEvent.KEYCODE_MOVE_HOME] = 0x5F
        m[KeyEvent.KEYCODE_DPAD_UP] = AmigaLayout.UP; m[KeyEvent.KEYCODE_DPAD_DOWN] = AmigaLayout.DOWN
        m[KeyEvent.KEYCODE_DPAD_LEFT] = AmigaLayout.LEFT; m[KeyEvent.KEYCODE_DPAD_RIGHT] = AmigaLayout.RIGHT
        m[KeyEvent.KEYCODE_NUMPAD_LEFT_PAREN] = 0x5A; m[KeyEvent.KEYCODE_NUMPAD_RIGHT_PAREN] = 0x5B
        m[KeyEvent.KEYCODE_NUMPAD_DIVIDE] = 0x5C; m[KeyEvent.KEYCODE_NUMPAD_MULTIPLY] = 0x5D
        m[KeyEvent.KEYCODE_NUMPAD_SUBTRACT] = 0x4A; m[KeyEvent.KEYCODE_NUMPAD_ADD] = 0x5E
        m[KeyEvent.KEYCODE_NUMPAD_ENTER] = 0x43; m[KeyEvent.KEYCODE_NUMPAD_DOT] = 0x3C
        val kp = intArrayOf(0x0F, 0x1D, 0x1E, 0x1F, 0x2D, 0x2E, 0x2F, 0x3D, 0x3E, 0x3F)
        for (d in 0..9) m[KeyEvent.KEYCODE_NUMPAD_0 + d] = kp[d]
        m
    }
    override fun physicalKey(keyCode: Int, model: Int): IntArray? = KEYS[keyCode]?.let { intArrayOf(it) }
    override fun defaultAction(b: PadButton) = when (b) {
        PadButton.B -> "key:${AmigaLayout.SPACE}"
        PadButton.X -> "key:${AmigaLayout.RETURN}"
        PadButton.Y -> "key:${AmigaLayout.F1}"
        PadButton.L2 -> "mouse"
        else -> commonDefault(b)
    }
}

object MsxProfile : MachineProfile() {
    override val family = "msx"
    override val nativeId = NativeMachine.MSX
    override val familyName = "MSX"
    // MSX BIOS + BASIC 1.0 (international, 50 Hz), the Disk BASIC ROM, and the
    // MSX2 BIOS + BASIC 2.1 with its sub-ROM.
    override val roms = listOf("msx1-bios.rom", "msx-disk.rom", "msx2-bios.rom", "msx2-sub.rom", "msx-rs232.rom")
    override val models = listOf(
        ModelInfo(1, "MSX1", "64K with Disk BASIC; cartridges, tapes and disks"),
        ModelInfo(2, "MSX2", "128K RAM, 128K VRAM (V9938); for MSX2 software"),
    )
    override val fileTypes = setOf("rom", "mx1", "mx2", "dsk", "cas")
    private val msx2 by lazy { MsxLayout.layout.rebranded(Themes.MSX.copy(brand = "MSX2 "), "MSX2") }
    override fun layoutFor(model: Int) = if (model == 2) msx2 else MsxLayout.layout
    private val KEYS: Map<Int, Int> by lazy {
        val m = HashMap<Int, Int>()
        for (d in 0..7) m[KeyEvent.KEYCODE_0 + d] = d
        m[KeyEvent.KEYCODE_8] = 8; m[KeyEvent.KEYCODE_9] = 9
        m[KeyEvent.KEYCODE_MINUS] = 10; m[KeyEvent.KEYCODE_EQUALS] = 11; m[KeyEvent.KEYCODE_BACKSLASH] = 12
        m[KeyEvent.KEYCODE_LEFT_BRACKET] = 13; m[KeyEvent.KEYCODE_RIGHT_BRACKET] = 14; m[KeyEvent.KEYCODE_SEMICOLON] = 15
        m[KeyEvent.KEYCODE_APOSTROPHE] = 16; m[KeyEvent.KEYCODE_GRAVE] = 17; m[KeyEvent.KEYCODE_COMMA] = 18
        m[KeyEvent.KEYCODE_PERIOD] = 19; m[KeyEvent.KEYCODE_SLASH] = 20
        for (c in 'A'..'Z') m[KeyEvent.KEYCODE_A + (c - 'A')] = 22 + (c - 'A')
        m[KeyEvent.KEYCODE_SHIFT_LEFT] = MsxLayout.SHIFT; m[KeyEvent.KEYCODE_SHIFT_RIGHT] = MsxLayout.SHIFT
        m[KeyEvent.KEYCODE_CTRL_LEFT] = 49; m[KeyEvent.KEYCODE_CTRL_RIGHT] = 49
        m[KeyEvent.KEYCODE_ALT_LEFT] = 50; m[KeyEvent.KEYCODE_CAPS_LOCK] = 51; m[KeyEvent.KEYCODE_ALT_RIGHT] = 52
        for (n in 0..4) m[KeyEvent.KEYCODE_F1 + n] = 53 + n
        m[KeyEvent.KEYCODE_TAB] = 59; m[KeyEvent.KEYCODE_BREAK] = 60; m[KeyEvent.KEYCODE_F6] = 60
        m[KeyEvent.KEYCODE_DEL] = 61; m[KeyEvent.KEYCODE_F7] = 62; m[KeyEvent.KEYCODE_ENTER] = MsxLayout.RETURN
        m[KeyEvent.KEYCODE_SPACE] = MsxLayout.SPACE; m[KeyEvent.KEYCODE_MOVE_HOME] = 65; m[KeyEvent.KEYCODE_INSERT] = 66
        m[KeyEvent.KEYCODE_FORWARD_DEL] = 67
        m[KeyEvent.KEYCODE_DPAD_LEFT] = 68; m[KeyEvent.KEYCODE_DPAD_UP] = 69
        m[KeyEvent.KEYCODE_DPAD_DOWN] = 70; m[KeyEvent.KEYCODE_DPAD_RIGHT] = 71
        m[KeyEvent.KEYCODE_NUMPAD_MULTIPLY] = 72; m[KeyEvent.KEYCODE_NUMPAD_ADD] = 73; m[KeyEvent.KEYCODE_NUMPAD_DIVIDE] = 74
        for (d in 0..4) m[KeyEvent.KEYCODE_NUMPAD_0 + d] = 75 + d
        for (d in 5..9) m[KeyEvent.KEYCODE_NUMPAD_0 + d] = 80 + d - 5
        m[KeyEvent.KEYCODE_NUMPAD_SUBTRACT] = 85; m[KeyEvent.KEYCODE_NUMPAD_COMMA] = 86; m[KeyEvent.KEYCODE_NUMPAD_DOT] = 87
        m[KeyEvent.KEYCODE_NUMPAD_ENTER] = MsxLayout.RETURN
        m
    }
    override fun physicalKey(keyCode: Int, model: Int): IntArray? = KEYS[keyCode]?.let { intArrayOf(it) }
    override fun defaultAction(b: PadButton) = when (b) {
        PadButton.B -> "key:${MsxLayout.SPACE}"
        PadButton.X -> "key:${MsxLayout.RETURN}"
        PadButton.Y -> "key:${MsxLayout.F1}"
        else -> commonDefault(b)
    }
}

object Trs80Profile : MachineProfile() {
    override val family = "trs80"
    override val nativeId = NativeMachine.TRS80
    override val familyName = "TRS-80"
    override val roms = listOf("trs80-model1.rom", "trs80-model3.rom")
    override val models = listOf(
        ModelInfo(1, "TRS-80 Model I", "Level II BASIC, 48K; CAS tapes, CMD programs"),
        ModelInfo(3, "TRS-80 Model III", "48K; CAS tapes, CMD programs"),
    )
    override val fileTypes = setOf("cas", "cmd", "dsk", "jv1", "jv3")
    override fun layoutFor(model: Int) = if (model == 3) Trs80Layout.model3 else Trs80Layout.model1
    override val joystickTypes = listOf(JoystickType.BBC_CURSOR)
    override fun joystickKeys(type: JoystickType, bits: Int): List<Int> {
        val keys = ArrayList<Int>(5)
        if (bits and NativeMachine.JOY_UP != 0) keys += Trs80Layout.UP
        if (bits and NativeMachine.JOY_DOWN != 0) keys += Trs80Layout.DOWN
        if (bits and NativeMachine.JOY_LEFT != 0) keys += Trs80Layout.LEFT
        if (bits and NativeMachine.JOY_RIGHT != 0) keys += Trs80Layout.RIGHT
        if (bits and NativeMachine.JOY_FIRE != 0) keys += Trs80Layout.SPACE
        return keys
    }
    override fun physicalKey(keyCode: Int, model: Int): IntArray? = when (keyCode) {
        KeyEvent.KEYCODE_ENTER, KeyEvent.KEYCODE_NUMPAD_ENTER -> intArrayOf(Trs80Layout.ENTER)
        KeyEvent.KEYCODE_SPACE -> intArrayOf(Trs80Layout.SPACE)
        KeyEvent.KEYCODE_SHIFT_LEFT -> intArrayOf(Trs80Layout.SHIFT)
        KeyEvent.KEYCODE_SHIFT_RIGHT -> intArrayOf(if (model == 3) Trs80Layout.RSHIFT else Trs80Layout.SHIFT)
        KeyEvent.KEYCODE_ESCAPE -> intArrayOf(Trs80Layout.BREAK)
        KeyEvent.KEYCODE_DEL -> intArrayOf(Trs80Layout.LEFT)
        KeyEvent.KEYCODE_HOME -> intArrayOf(Trs80Layout.CLEAR)
        KeyEvent.KEYCODE_DPAD_UP -> intArrayOf(Trs80Layout.UP)
        KeyEvent.KEYCODE_DPAD_DOWN -> intArrayOf(Trs80Layout.DOWN)
        KeyEvent.KEYCODE_DPAD_LEFT -> intArrayOf(Trs80Layout.LEFT)
        KeyEvent.KEYCODE_DPAD_RIGHT -> intArrayOf(Trs80Layout.RIGHT)
        KeyEvent.KEYCODE_SEMICOLON -> intArrayOf(43)
        KeyEvent.KEYCODE_COMMA -> intArrayOf(44)
        KeyEvent.KEYCODE_MINUS -> intArrayOf(45)
        KeyEvent.KEYCODE_PERIOD -> intArrayOf(46)
        KeyEvent.KEYCODE_SLASH -> intArrayOf(47)
        KeyEvent.KEYCODE_AT -> intArrayOf(0)
        else -> byLabel(keyCode, Trs80Layout.model1)
    }
    override fun defaultAction(b: PadButton) = when (b) {
        PadButton.B -> "key:${Trs80Layout.SPACE}"
        PadButton.X -> "key:${Trs80Layout.ENTER}"
        PadButton.Y -> "key:${Trs80Layout.BREAK}"
        else -> commonDefault(b)
    }
}

private fun commonDefault(b: PadButton) = when (b) {
    PadButton.A -> "fire"
    PadButton.L1 -> "save"
    PadButton.R1 -> "load"
    PadButton.R2 -> "ff"
    PadButton.START -> "menu"
    PadButton.SELECT -> "kbd"
    else -> "none"
}

object C64Profile : MachineProfile() {
    override val hasTvStandard = true
    override val family = "c64"
    override val nativeId = NativeMachine.C64
    override val familyName = "Commodore 64"
    // Original Commodore ROMs: BASIC, KERNAL, character set, then the 1541 drive DOS.
    override val roms = listOf("c64-basic.rom", "c64-kernal.rom", "c64-chargen.rom", "c64-1541.rom")
    override val models = listOf(ModelInfo(64, "Commodore 64", "PAL; PRG, T64, D64, NIB, G64 and TAP files"))
    override val fileTypes = setOf("prg", "t64", "d64", "nib", "g64", "tap", "crt")
    override val joystickPorts = listOf(2, 1)
    override fun layoutFor(model: Int) = C64Layout.layout
    override fun physicalKey(keyCode: Int, model: Int): IntArray? = when (keyCode) {
        KeyEvent.KEYCODE_ENTER, KeyEvent.KEYCODE_NUMPAD_ENTER -> intArrayOf(C64Layout.RETURN)
        KeyEvent.KEYCODE_SPACE -> intArrayOf(C64Layout.SPACE)
        KeyEvent.KEYCODE_SHIFT_LEFT -> intArrayOf(C64Layout.LSHIFT)
        KeyEvent.KEYCODE_SHIFT_RIGHT -> intArrayOf(C64Layout.RSHIFT)
        KeyEvent.KEYCODE_CTRL_LEFT, KeyEvent.KEYCODE_CTRL_RIGHT -> intArrayOf(C64Layout.CTRL)
        KeyEvent.KEYCODE_ALT_LEFT, KeyEvent.KEYCODE_ALT_RIGHT -> intArrayOf(C64Layout.COMMODORE)
        KeyEvent.KEYCODE_DEL -> intArrayOf(0)
        KeyEvent.KEYCODE_TAB -> intArrayOf(63)
        KeyEvent.KEYCODE_F1 -> intArrayOf(4)
        KeyEvent.KEYCODE_F3 -> intArrayOf(5)
        KeyEvent.KEYCODE_F5 -> intArrayOf(6)
        KeyEvent.KEYCODE_F7 -> intArrayOf(3)
        else -> byLabel(keyCode, C64Layout.layout)
    }
    override fun defaultAction(b: PadButton) = when (b) {
        PadButton.B -> "key:${C64Layout.SPACE}"
        PadButton.X -> "key:${C64Layout.RETURN}"
        PadButton.Y -> "key:4"
        else -> commonDefault(b)
    }
}

object C128Profile : MachineProfile() {
    override val family = "c128"
    override val nativeId = NativeMachine.C128
    override val familyName = "Commodore 128"
    // C64 BASIC and KERNAL (C64 mode), the character ROM, C128 BASIC 7.0 (low, high) and KERNAL.
    override val roms = listOf("c64-basic.rom", "c64-kernal.rom", "c128-chargen.rom", "c128-basic.rom", "c128-kernal.rom")
    override val models = listOf(ModelInfo(128, "Commodore 128", "BASIC 7.0, 40 and 80 columns (the 40/80 key), C64 mode"))
    override val fileTypes = setOf("prg", "t64", "d64")
    override val joystickPorts = listOf(2, 1)
    override fun layoutFor(model: Int) = C128Layout.layout
    override fun physicalKey(keyCode: Int, model: Int): IntArray? = when (keyCode) {
        KeyEvent.KEYCODE_ESCAPE -> intArrayOf(80)
        KeyEvent.KEYCODE_TAB -> intArrayOf(75)
        KeyEvent.KEYCODE_CAPS_LOCK -> intArrayOf(C128Layout.CAPS)
        KeyEvent.KEYCODE_DPAD_UP -> intArrayOf(91)
        KeyEvent.KEYCODE_DPAD_DOWN -> intArrayOf(92)
        KeyEvent.KEYCODE_DPAD_LEFT -> intArrayOf(93)
        KeyEvent.KEYCODE_DPAD_RIGHT -> intArrayOf(94)
        KeyEvent.KEYCODE_F12 -> intArrayOf(C128Layout.KEY_4080)
        KeyEvent.KEYCODE_NUMPAD_ENTER -> intArrayOf(84)
        else -> C64Profile.physicalKey(keyCode, 64)
    }
    override fun defaultAction(b: PadButton) = C64Profile.defaultAction(b)
}

object Vic20Profile : MachineProfile() {
    override val hasTvStandard = true
    override val family = "vic20"
    override val nativeId = NativeMachine.VIC20
    override val familyName = "VIC-20"
    override val roms = listOf("vic20-basic.rom", "vic20-kernal.rom", "vic20-chargen.rom", "c64-1541.rom", "vic20-kernal-ntsc.rom")
    // The model is the RAM expansion fitted (in K).
    override val models = listOf(
        ModelInfo(16, "VIC-20 + 16K", "16K RAM pack: most expanded games"),
        ModelInfo(0, "VIC-20 unexpanded", "for games that need the plain 5K machine"),
        ModelInfo(3, "VIC-20 + 3K", "3K RAM cartridge"),
        ModelInfo(8, "VIC-20 + 8K", "8K RAM pack"),
        ModelInfo(24, "VIC-20 + 24K", "maximum expansion"),
    )
    override val fileTypes = setOf("prg", "tap", "d64", "nib", "g64", "crt", "a0", "bin")
    override fun layoutFor(model: Int) = Vic20Layout.layout
    override fun physicalKey(keyCode: Int, model: Int): IntArray? = when (keyCode) {
        KeyEvent.KEYCODE_ENTER, KeyEvent.KEYCODE_NUMPAD_ENTER -> intArrayOf(Vic20Layout.RETURN)
        KeyEvent.KEYCODE_SPACE -> intArrayOf(Vic20Layout.SPACE)
        KeyEvent.KEYCODE_SHIFT_LEFT -> intArrayOf(Vic20Layout.LSHIFT)
        KeyEvent.KEYCODE_SHIFT_RIGHT -> intArrayOf(Vic20Layout.RSHIFT)
        KeyEvent.KEYCODE_CTRL_LEFT, KeyEvent.KEYCODE_CTRL_RIGHT -> intArrayOf(Vic20Layout.CTRL)
        KeyEvent.KEYCODE_ALT_LEFT, KeyEvent.KEYCODE_ALT_RIGHT -> intArrayOf(Vic20Layout.COMMODORE)
        KeyEvent.KEYCODE_DEL -> intArrayOf(Vic20Layout.DEL)
        KeyEvent.KEYCODE_TAB -> intArrayOf(Vic20Layout.STOP)
        KeyEvent.KEYCODE_F1 -> intArrayOf(60)
        KeyEvent.KEYCODE_F3 -> intArrayOf(61)
        KeyEvent.KEYCODE_F5 -> intArrayOf(62)
        KeyEvent.KEYCODE_F7 -> intArrayOf(63)
        KeyEvent.KEYCODE_DPAD_RIGHT -> intArrayOf(58)
        KeyEvent.KEYCODE_DPAD_DOWN -> intArrayOf(59)
        else -> byLabel(keyCode, Vic20Layout.layout)
    }
    override fun defaultAction(b: PadButton) = when (b) {
        PadButton.B -> "key:${Vic20Layout.SPACE}"
        PadButton.X -> "key:${Vic20Layout.RETURN}"
        PadButton.Y -> "key:60"
        else -> commonDefault(b)
    }
}

object BbcProfile : MachineProfile() {
    override val family = "bbc"
    override val nativeId = NativeMachine.BBC
    override val familyName = "BBC Micro"
    // MOS 1.20, BASIC II, Acorn 1770 DFS 2.26, SAA5050 teletext font.
    // Then the Master 128's MOS 3.20 (the MOS and ROMs 9-15) and its default CMOS settings,
    // and ADFS 1.30 for the Model B (fitted while a Winchester is attached); then the network
    // ROMs for the Econet module: DNFS, ANFS 4.25, and Amcom's E-Net clients for the B and Master;
    // and the 6502 Second Processor's 2K Tube OS (optional: without it there is no second processor);
    // the B+'s MOS, the Compact's, and the 32016 Second Processor's Pandora with the Business
    // Computer's MOS for the Cambridge Workstation; and the Z80 Second Processor's 4K ROM;
    // the Torch Z80 Communicator's ROM and its MCP for the B, the B+ and the Master;
    // SJ Research's ZNOS (freeware), for the Z80 on Econet; and the 80186's BIOS (the Master 512).
    override val roms = listOf("bbc-os12.rom", "bbc-basic2.rom", "bbc-dfs226.rom", "bbc-teletext.rom",
        "bbcmaster-mos320.rom", "bbcmaster-mos320.cmos", "bbc-adfs130.rom",
        "bbc-dnfs.rom", "bbcmaster-anfs425.rom", "amcom-enet614b.rom", "amcom-enet623m.rom", "bbc-tube6502.rom", "bbcbplus-mos200.rom", "bbcmc-mos510.rom",
        "bbc-pandora200.rom", "bbcabc-mos200.rom", "bbc-tubez80.rom",
        "bbctorch-cccp102.rom", "bbctorch-mcp121abl.rom", "bbctorch-mcp121abw.rom", "bbctorch-mcp122abm.rom", "bbc-znos101.rom", "bbc-m512bios.rom", "bbc-ats30.rom",
        "bbc-dfs8271.rom", "bbc-tube65c102.rom", "bbc-armeval101.rom")
    override val models = listOf(
        ModelInfo(1, "BBC Micro Model B", "32K with disc drive; SSD, DSD and UEF files"),
        ModelInfo(2, "BBC Micro Model A", "16K, modes 4 to 7; cassettes (UEF), or discs"),
        ModelInfo(3, "BBC Micro Model B+", "64K with shadow screen RAM; MOS 2.00 (bbcbplus-mos200.rom)"),
        ModelInfo(4, "BBC Micro Model B+ 128", "The B+ with 64K of sideways RAM in banks 0, 1, 12 and 13"),
        ModelInfo(129, "BBC Master Compact", "MOS 5.10 with ADFS on 3.5\" discs (ADL, ADF); bbcmc-mos510.rom"),
        ModelInfo(6, "Torch CF240", "A Model B with Torch's Z80 card, starting CPN; bbctorch-cccp102.rom, bbctorch-mcp121abw.rom"),
        ModelInfo(5, "Acorn Cambridge Workstation", "A 32016 with 4MB running Panos from its hard disc; bbc-pandora200.rom, bbcabc-mos200.rom"),
        ModelInfo(128, "BBC Master 128", "MOS 3.20, BASIC IV, shadow screen, 1770 DFS and ADFS"),
    )
    override val fileTypes = setOf("ssd", "dsd", "adl", "adf", "uef", "imd", "t42")
    // The Master's keyboard (it came from the ABC's, so the Cambridge Workstation shares it);
    // the Compact's has no keypad; the Torch CF240 has the Model B's.
    private val master by lazy { BbcLayout.layout.rebranded(Themes.BBC_MASTER, "BBC Master 128") }
    private val compact by lazy { BbcLayout.layout.rebranded(Themes.BBC_COMPACT, "BBC Master Compact") }
    private val compactClassic by lazy { BbcLayout.classic.rebranded(Themes.BBC_COMPACT, "BBC Master Compact") }
    private val acw by lazy { BbcLayout.layout.rebranded(Themes.ACORN_ACW, "Acorn Cambridge Workstation") }
    private val acwClassic by lazy { BbcLayout.master.rebranded(Themes.ACORN_ACW, "Acorn Cambridge Workstation") }
    private val torch by lazy { BbcLayout.layout.rebranded(Themes.TORCH, "Torch CF240") }
    private val torchClassic by lazy { BbcLayout.classic.rebranded(Themes.TORCH, "Torch CF240") }
    override fun layoutFor(model: Int) = when (model) { 128 -> master; 129 -> compact; 5 -> acw; 6 -> torch; else -> BbcLayout.layout }
    override fun classicLayoutFor(model: Int) = when (model) { 128 -> BbcLayout.master; 129 -> compactClassic; 5 -> acwClassic; 6 -> torchClassic; else -> BbcLayout.classic }
    override val joystickTypes = listOf(JoystickType.BBC_ZX_RETURN, JoystickType.BBC_ZX_SPACE, JoystickType.BBC_CURSOR, JoystickType.BBC_ANALOGUE)
    override fun joystickKeys(type: JoystickType, bits: Int): List<Int> {
        val (up, down, left, right, fire) = when (type) {
            JoystickType.BBC_ZX_RETURN -> listOf(0x48, 0x68, 0x61, 0x42, BbcLayout.RETURN)
            JoystickType.BBC_ZX_SPACE -> listOf(0x48, 0x68, 0x61, 0x42, BbcLayout.SPACE)
            JoystickType.BBC_CURSOR -> listOf(0x39, 0x29, 0x19, 0x79, BbcLayout.SPACE)
            else -> return emptyList()
        }
        val keys = ArrayList<Int>(5)
        if (bits and NativeMachine.JOY_UP != 0) keys += up
        if (bits and NativeMachine.JOY_DOWN != 0) keys += down
        if (bits and NativeMachine.JOY_LEFT != 0) keys += left
        if (bits and NativeMachine.JOY_RIGHT != 0) keys += right
        if (bits and NativeMachine.JOY_FIRE != 0) keys += fire
        return keys
    }
    override fun physicalKey(keyCode: Int, model: Int): IntArray? = when (keyCode) {
        KeyEvent.KEYCODE_ENTER, KeyEvent.KEYCODE_NUMPAD_ENTER -> intArrayOf(BbcLayout.RETURN)
        KeyEvent.KEYCODE_SPACE -> intArrayOf(BbcLayout.SPACE)
        KeyEvent.KEYCODE_SHIFT_LEFT, KeyEvent.KEYCODE_SHIFT_RIGHT -> intArrayOf(BbcLayout.SHIFT)
        KeyEvent.KEYCODE_CTRL_LEFT, KeyEvent.KEYCODE_CTRL_RIGHT -> intArrayOf(BbcLayout.CTRL)
        KeyEvent.KEYCODE_ESCAPE -> intArrayOf(BbcLayout.ESCAPE)
        KeyEvent.KEYCODE_DEL -> intArrayOf(BbcLayout.DELETE)
        KeyEvent.KEYCODE_TAB -> intArrayOf(0x60)
        KeyEvent.KEYCODE_CAPS_LOCK -> intArrayOf(0x40)
        KeyEvent.KEYCODE_DPAD_UP -> intArrayOf(0x39)
        KeyEvent.KEYCODE_DPAD_DOWN -> intArrayOf(0x29)
        KeyEvent.KEYCODE_DPAD_LEFT -> intArrayOf(0x19)
        KeyEvent.KEYCODE_DPAD_RIGHT -> intArrayOf(0x79)
        KeyEvent.KEYCODE_F1 -> intArrayOf(0x71)
        KeyEvent.KEYCODE_F2 -> intArrayOf(0x72)
        KeyEvent.KEYCODE_F3 -> intArrayOf(0x73)
        KeyEvent.KEYCODE_F4 -> intArrayOf(0x14)
        KeyEvent.KEYCODE_F5 -> intArrayOf(0x74)
        KeyEvent.KEYCODE_F6 -> intArrayOf(0x75)
        KeyEvent.KEYCODE_F7 -> intArrayOf(0x16)
        KeyEvent.KEYCODE_F8 -> intArrayOf(0x76)
        KeyEvent.KEYCODE_F9 -> intArrayOf(0x77)
        KeyEvent.KEYCODE_F10 -> intArrayOf(0x20)
        KeyEvent.KEYCODE_F12 -> intArrayOf(BbcLayout.BREAK)
        // BBC keys a PC or Mac keyboard has no matching label for, by position:
        // ' is where the BBC's : (and * shifted) is, = is ^ (~), and ` (§ on a Mac) is @
        KeyEvent.KEYCODE_APOSTROPHE -> intArrayOf(0x48)
        KeyEvent.KEYCODE_EQUALS -> intArrayOf(0x18)
        KeyEvent.KEYCODE_GRAVE -> intArrayOf(0x47)
        else -> if (model == 128) MASTER_PAD[keyCode]?.let { intArrayOf(it) } ?: byLabel(keyCode, BbcLayout.layout)
            else byLabel(keyCode, BbcLayout.layout)
    }
    override fun defaultAction(b: PadButton) = when (b) {
        PadButton.B -> "key:${BbcLayout.SPACE}"
        PadButton.X -> "key:${BbcLayout.RETURN}"
        PadButton.Y -> "key:${BbcLayout.ESCAPE}"
        else -> commonDefault(b)
    }
}

// The Master's numeric keypad, for real keyboards.
private val MASTER_PAD = mapOf(
    KeyEvent.KEYCODE_NUMPAD_0 to 0x6A, KeyEvent.KEYCODE_NUMPAD_1 to 0x6B, KeyEvent.KEYCODE_NUMPAD_2 to 0x7C,
    KeyEvent.KEYCODE_NUMPAD_3 to 0x6C, KeyEvent.KEYCODE_NUMPAD_4 to 0x7A, KeyEvent.KEYCODE_NUMPAD_5 to 0x7B,
    KeyEvent.KEYCODE_NUMPAD_6 to 0x1A, KeyEvent.KEYCODE_NUMPAD_7 to 0x1B, KeyEvent.KEYCODE_NUMPAD_8 to 0x2A,
    KeyEvent.KEYCODE_NUMPAD_9 to 0x2B, KeyEvent.KEYCODE_NUMPAD_ADD to 0x3A, KeyEvent.KEYCODE_NUMPAD_SUBTRACT to 0x3B,
    KeyEvent.KEYCODE_NUMPAD_DIVIDE to 0x4A, KeyEvent.KEYCODE_NUMPAD_MULTIPLY to 0x5B, KeyEvent.KEYCODE_NUMPAD_COMMA to 0x5C,
    KeyEvent.KEYCODE_NUMPAD_DOT to 0x4C,
)

object Apple2Profile : MachineProfile() {
    override val family = "apple2"
    override val nativeId = NativeMachine.APPLE2
    override val familyName = "Apple II"
    // ][ (Integer BASIC), ][+, //e, enhanced //e, Disk II boot ROM, character ROMs.
    override val roms = listOf("apple2.rom", "apple2plus.rom", "apple2e.rom", "apple2e-enh.rom",
        "apple2-disk2.rom", "apple2-video.rom", "apple2e-video.rom", "apple2-ssc.rom")
    override val models = listOf(
        ModelInfo(6, "Apple //e enhanced", "128K, 65C02: runs nearly everything"),
        ModelInfo(5, "Apple //e", "the original //e (6502)"),
        ModelInfo(3, "Apple ][ plus", "48K + language card, Applesoft"),
        ModelInfo(2, "Apple ][", "the original, with Integer BASIC"),
        ModelInfo(7, "Apple //c", "needs your own //c ROM file"),
    )
    override val fileTypes = setOf("dsk", "do", "po", "nib", "woz", "hdv", "2mg", "2img")
    /** A ProDOS hard disk volume for the slot 7 card: .HDV, or a .PO/.2MG bigger than an 800K disk. */
    fun isHardDisk(ext: String, size: Long) = ext == "hdv" || (ext in setOf("po", "2mg", "2img") && size > 819264)
    private val original by lazy { Apple2Layout.plus.rebranded(Themes.APPLE2PLUS.copy(brandAccent = "]["), "Apple ][") }
    private val iic by lazy { Apple2Layout.iie.rebranded(Themes.APPLE2E.copy(brandAccent = "//c"), "Apple //c") }
    override fun layoutFor(model: Int) = when (model) { 2 -> original; 3 -> Apple2Layout.plus; 7 -> iic; else -> Apple2Layout.iie }
    override fun physicalKey(keyCode: Int, model: Int): IntArray? = when (keyCode) {
        KeyEvent.KEYCODE_ENTER, KeyEvent.KEYCODE_NUMPAD_ENTER -> intArrayOf(Apple2Layout.RETURN)
        KeyEvent.KEYCODE_SPACE -> intArrayOf(Apple2Layout.SPACE)
        KeyEvent.KEYCODE_SHIFT_LEFT, KeyEvent.KEYCODE_SHIFT_RIGHT -> intArrayOf(Apple2Layout.SHIFT)
        KeyEvent.KEYCODE_CTRL_LEFT, KeyEvent.KEYCODE_CTRL_RIGHT -> intArrayOf(Apple2Layout.CTRL)
        KeyEvent.KEYCODE_ALT_LEFT -> intArrayOf(Apple2Layout.OPEN_APPLE)
        KeyEvent.KEYCODE_ALT_RIGHT -> intArrayOf(Apple2Layout.SOLID_APPLE)
        KeyEvent.KEYCODE_ESCAPE -> intArrayOf(Apple2Layout.ESC)
        KeyEvent.KEYCODE_DEL -> intArrayOf(if (model <= 3) Apple2Layout.LEFT else Apple2Layout.DELETE)
        KeyEvent.KEYCODE_TAB -> intArrayOf(9)
        KeyEvent.KEYCODE_CAPS_LOCK -> intArrayOf(Apple2Layout.CAPS)
        KeyEvent.KEYCODE_DPAD_LEFT -> intArrayOf(Apple2Layout.LEFT)
        KeyEvent.KEYCODE_DPAD_RIGHT -> intArrayOf(Apple2Layout.RIGHT)
        KeyEvent.KEYCODE_DPAD_UP -> intArrayOf(Apple2Layout.UP)
        KeyEvent.KEYCODE_DPAD_DOWN -> intArrayOf(Apple2Layout.DOWN)
        KeyEvent.KEYCODE_F12 -> intArrayOf(Apple2Layout.RESET)
        else -> byLabel(keyCode, layoutFor(model))
    }
    override fun defaultAction(b: PadButton) = when (b) {
        PadButton.B -> "key:${Apple2Layout.SPACE}"
        PadButton.X -> "key:${Apple2Layout.RETURN}"
        PadButton.Y -> "key:${Apple2Layout.ESC}"
        else -> commonDefault(b)
    }
}

object Apple2gsProfile : MachineProfile() {
    override val family = "apple2gs"
    override val nativeId = NativeMachine.APPLE2GS
    override val familyName = "Apple IIGS"
    // ROM 03 (256K, banks FC-FF), then the 4K character generator.
    override val roms = listOf("apple2gs.rom", "apple2gs.chr")
    override val models = listOf(ModelInfo(3, "Apple IIGS", "65C816, 4 MB, ROM 3; GS/OS and ProDOS volumes (PO, 2MG, HDV) and 5.25-inch disks"))
    override val fileTypes = setOf("2mg", "2img", "hdv", "po", "dsk", "do", "nib", "woz")
    override val hasMouse = true
    override val stickMouseByDefault = true
    override fun layoutFor(model: Int) = Apple2gsLayout.layout
    private val KEYS: Map<Int, Int> by lazy {
        val m = HashMap<Int, Int>()
        val letters = mapOf('A' to 0x00, 'S' to 0x01, 'D' to 0x02, 'F' to 0x03, 'H' to 0x04, 'G' to 0x05, 'Z' to 0x06,
            'X' to 0x07, 'C' to 0x08, 'V' to 0x09, 'B' to 0x0B, 'Q' to 0x0C, 'W' to 0x0D, 'E' to 0x0E, 'R' to 0x0F,
            'Y' to 0x10, 'T' to 0x11, 'O' to 0x1F, 'U' to 0x20, 'I' to 0x22, 'P' to 0x23, 'L' to 0x25, 'J' to 0x26,
            'K' to 0x28, 'N' to 0x2D, 'M' to 0x2E)
        for ((ch, code) in letters) m[KeyEvent.KEYCODE_A + (ch - 'A')] = code
        val digits = intArrayOf(0x1D, 0x12, 0x13, 0x14, 0x15, 0x17, 0x16, 0x1A, 0x1C, 0x19)
        for (d in 0..9) m[KeyEvent.KEYCODE_0 + d] = digits[d]
        m[KeyEvent.KEYCODE_EQUALS] = 0x18; m[KeyEvent.KEYCODE_MINUS] = 0x1B; m[KeyEvent.KEYCODE_RIGHT_BRACKET] = 0x1E
        m[KeyEvent.KEYCODE_LEFT_BRACKET] = 0x21; m[KeyEvent.KEYCODE_ENTER] = 0x24; m[KeyEvent.KEYCODE_APOSTROPHE] = 0x27
        m[KeyEvent.KEYCODE_SEMICOLON] = 0x29; m[KeyEvent.KEYCODE_BACKSLASH] = 0x2A; m[KeyEvent.KEYCODE_COMMA] = 0x2B
        m[KeyEvent.KEYCODE_SLASH] = 0x2C; m[KeyEvent.KEYCODE_PERIOD] = 0x2F; m[KeyEvent.KEYCODE_TAB] = 0x30
        m[KeyEvent.KEYCODE_SPACE] = 0x31; m[KeyEvent.KEYCODE_GRAVE] = 0x32; m[KeyEvent.KEYCODE_DEL] = 0x33
        m[KeyEvent.KEYCODE_FORWARD_DEL] = 0x33; m[KeyEvent.KEYCODE_ESCAPE] = Apple2gsLayout.ESC
        m[KeyEvent.KEYCODE_CTRL_LEFT] = Apple2gsLayout.CTRL; m[KeyEvent.KEYCODE_CTRL_RIGHT] = Apple2gsLayout.CTRL
        m[KeyEvent.KEYCODE_META_LEFT] = Apple2gsLayout.COMMAND; m[KeyEvent.KEYCODE_META_RIGHT] = Apple2gsLayout.COMMAND
        m[KeyEvent.KEYCODE_ALT_LEFT] = Apple2gsLayout.COMMAND; m[KeyEvent.KEYCODE_ALT_RIGHT] = Apple2gsLayout.OPTION
        m[KeyEvent.KEYCODE_SHIFT_LEFT] = Apple2gsLayout.SHIFT; m[KeyEvent.KEYCODE_SHIFT_RIGHT] = Apple2gsLayout.SHIFT
        m[KeyEvent.KEYCODE_CAPS_LOCK] = Apple2gsLayout.CAPS
        m[KeyEvent.KEYCODE_DPAD_UP] = Apple2gsLayout.UP; m[KeyEvent.KEYCODE_DPAD_DOWN] = Apple2gsLayout.DOWN
        m[KeyEvent.KEYCODE_DPAD_LEFT] = Apple2gsLayout.LEFT; m[KeyEvent.KEYCODE_DPAD_RIGHT] = Apple2gsLayout.RIGHT
        m[KeyEvent.KEYCODE_F12] = Apple2gsLayout.RESET; m[KeyEvent.KEYCODE_BREAK] = Apple2gsLayout.RESET
        m[KeyEvent.KEYCODE_NUM_LOCK] = 0x47; m[KeyEvent.KEYCODE_NUMPAD_EQUALS] = 0x51
        m[KeyEvent.KEYCODE_NUMPAD_DIVIDE] = 0x4B; m[KeyEvent.KEYCODE_NUMPAD_MULTIPLY] = 0x43
        m[KeyEvent.KEYCODE_NUMPAD_SUBTRACT] = 0x4E; m[KeyEvent.KEYCODE_NUMPAD_ADD] = 0x45
        m[KeyEvent.KEYCODE_NUMPAD_ENTER] = 0x4C; m[KeyEvent.KEYCODE_NUMPAD_DOT] = 0x41
        val kp = intArrayOf(0x52, 0x53, 0x54, 0x55, 0x56, 0x57, 0x58, 0x59, 0x5B, 0x5C)
        for (d in 0..9) m[KeyEvent.KEYCODE_NUMPAD_0 + d] = kp[d]
        m
    }
    override fun physicalKey(keyCode: Int, model: Int): IntArray? = KEYS[keyCode]?.let { intArrayOf(it) }
    override fun defaultAction(b: PadButton) = when (b) {
        PadButton.A -> "mouseL"
        PadButton.B -> "key:${Apple2gsLayout.RETURN}"
        PadButton.X -> "key:${Apple2gsLayout.SPACE}"
        PadButton.Y -> "key:${Apple2gsLayout.ESC}"
        PadButton.L2 -> "mouse"
        else -> commonDefault(b)
    }
    /** Volumes kept as the hard disk (written back in place): HDV files and anything over 1.6 MB. */
    fun isHardDisk(ext: String, size: Int) = ext == "hdv" || (ext in setOf("2mg", "2img", "po") && size > 1638400)

    /** A volume for the SmartPort card rather than a 140K 5.25-inch disk. */
    fun isVolume(ext: String, size: Int) = ext == "2mg" || ext == "2img" || ext == "hdv" || (ext == "po" && size != 143360)
}

object Ti99Profile : MachineProfile() {
    override val family = "ti99"
    override val nativeId = NativeMachine.TI99
    override val familyName = "TI-99"
    // For each of the 99/4A and the 99/4: console ROM, the three console GROMs, the disk controller's DSR.
    override val roms = listOf("ti99.rom", "ti99-rs232.rom")
    override val models = listOf(
        ModelInfo(2, "TI-99/4A", "32K expansion, disk drive; cartridges (RPK, BIN) and V9T9 disks"),
        ModelInfo(1, "TI-99/4", "The original (1979): calculator keyboard, TMS9918; 32K expansion, disk drive"),
    )
    override val fileTypes = setOf("rpk", "bin", "dsk")
    override val keyNames = mapOf(65 to "ENTER", 66 to "SPACE", 67 to "1")
    override fun layoutFor(model: Int) = if (model == 1) Ti99Layout.layout4 else Ti99Layout.layout4a
    private val LETTERS_4A = mapOf('A' to 45, 'B' to 39, 'C' to 23, 'D' to 21, 'E' to 22, 'F' to 29, 'G' to 37, 'H' to 33,
        'I' to 18, 'J' to 25, 'K' to 17, 'L' to 9, 'M' to 24, 'N' to 32, 'O' to 10, 'P' to 42, 'Q' to 46, 'R' to 30,
        'S' to 13, 'T' to 38, 'U' to 26, 'V' to 31, 'W' to 14, 'X' to 15, 'Y' to 34, 'Z' to 47)
    private val LETTERS_4 = mapOf('A' to 13, 'B' to 32, 'C' to 28, 'D' to 29, 'E' to 22, 'F' to 37, 'G' to 33, 'H' to 25,
        'I' to 18, 'J' to 17, 'K' to 9, 'L' to 1, 'M' to 16, 'N' to 24, 'O' to 10, 'P' to 2, 'Q' to 6, 'R' to 30,
        'S' to 21, 'T' to 38, 'U' to 26, 'V' to 36, 'W' to 14, 'X' to 20, 'Y' to 34, 'Z' to 12)
    private val DIGITS_4A = intArrayOf(43, 44, 12, 20, 28, 36, 35, 27, 19, 11)
    private val DIGITS_4 = intArrayOf(3, 7, 15, 23, 31, 39, 35, 27, 19, 11)
    override fun physicalKey(keyCode: Int, model: Int): IntArray? {
        val four = model == 1
        val L = if (four) LETTERS_4 else LETTERS_4A
        val fn = if (four) Ti99Layout.SHIFT4 else Ti99Layout.FCTN
        if (keyCode in KeyEvent.KEYCODE_A..KeyEvent.KEYCODE_Z) return intArrayOf(L.getValue('A' + (keyCode - KeyEvent.KEYCODE_A)))
        if (keyCode in KeyEvent.KEYCODE_0..KeyEvent.KEYCODE_9) return intArrayOf((if (four) DIGITS_4 else DIGITS_4A)[keyCode - KeyEvent.KEYCODE_0])
        return when (keyCode) {
            KeyEvent.KEYCODE_ENTER, KeyEvent.KEYCODE_NUMPAD_ENTER -> intArrayOf(if (four) Ti99Layout.ENTER4 else Ti99Layout.ENTER)
            KeyEvent.KEYCODE_SPACE -> intArrayOf(if (four) Ti99Layout.SPACE4 else Ti99Layout.SPACE)
            KeyEvent.KEYCODE_SHIFT_LEFT, KeyEvent.KEYCODE_SHIFT_RIGHT -> intArrayOf(if (four) Ti99Layout.SHIFT4 else Ti99Layout.SHIFT)
            KeyEvent.KEYCODE_CTRL_LEFT, KeyEvent.KEYCODE_CTRL_RIGHT -> if (four) null else intArrayOf(Ti99Layout.CTRL)
            KeyEvent.KEYCODE_ALT_LEFT, KeyEvent.KEYCODE_ALT_RIGHT -> intArrayOf(fn)
            KeyEvent.KEYCODE_CAPS_LOCK -> if (four) null else intArrayOf(Ti99Layout.ALPHA_LOCK)
            KeyEvent.KEYCODE_DPAD_UP -> intArrayOf(fn, L.getValue('E'))
            KeyEvent.KEYCODE_DPAD_DOWN -> intArrayOf(fn, L.getValue('X'))
            KeyEvent.KEYCODE_DPAD_LEFT, KeyEvent.KEYCODE_DEL -> intArrayOf(fn, L.getValue('S'))
            KeyEvent.KEYCODE_DPAD_RIGHT -> intArrayOf(fn, L.getValue('D'))
            KeyEvent.KEYCODE_ESCAPE -> intArrayOf(fn, if (four) L.getValue('Z') else 11)          // BACK
            KeyEvent.KEYCODE_FORWARD_DEL -> intArrayOf(fn, if (four) L.getValue('F') else 44)     // DEL
            KeyEvent.KEYCODE_INSERT -> intArrayOf(fn, if (four) L.getValue('G') else 12)          // INS
            KeyEvent.KEYCODE_PERIOD -> intArrayOf(8)
            KeyEvent.KEYCODE_COMMA -> if (four) intArrayOf(Ti99Layout.SHIFT4, 8) else intArrayOf(16)
            KeyEvent.KEYCODE_EQUALS -> if (four) intArrayOf(Ti99Layout.SHIFT4, 1) else intArrayOf(0)
            KeyEvent.KEYCODE_SLASH -> if (four) intArrayOf(Ti99Layout.SHIFT4, 9) else intArrayOf(40)
            KeyEvent.KEYCODE_SEMICOLON -> if (four) intArrayOf(Ti99Layout.SHIFT4, 16) else intArrayOf(41)
            KeyEvent.KEYCODE_MINUS -> if (four) intArrayOf(Ti99Layout.SHIFT4, 18) else intArrayOf(Ti99Layout.SHIFT, 40)
            KeyEvent.KEYCODE_APOSTROPHE -> if (four) intArrayOf(Ti99Layout.SHIFT4, 2) else intArrayOf(Ti99Layout.FCTN, 42)
            else -> null
        }
    }
    override fun defaultAction(b: PadButton) = when (b) {
        // Codes the core maps to ENTER, SPACE and 1 on either keyboard (see keyNames).
        PadButton.B -> "key:65"
        PadButton.X -> "key:66"
        PadButton.Y -> "key:67"
        else -> commonDefault(b)
    }

    /** A TI disk: a V9T9 sector dump with "DSK" in its volume header. */
    fun isTiDisk(d: ByteArray) = d.size >= 92160 && d.size % 256 == 0 &&
        d[0x0D] == 'D'.code.toByte() && d[0x0E] == 'S'.code.toByte() && d[0x0F] == 'K'.code.toByte()

    /**
     * The part of a cartridge a .bin file holds, from its name: TI's C/D/G
     * files, 8 (or 3) for banked ROMs, 9 for inverted banking. The native side
     * gets it as the file type.
     */
    fun binType(name: String): String {
        val base = name.substringBeforeLast('.').lowercase()
        return when (base.lastOrNull()) {
            'c' -> "binc"; 'd' -> "bind"; 'g' -> "bing"; '8', '3' -> "bin8"; '9' -> "bin9"
            else -> "bin"
        }
    }
}

object PetProfile : MachineProfile() {
    override val family = "pet"
    override val nativeId = NativeMachine.PET
    override val familyName = "PET"
    // BASIC 1, 2 and 4 with their editors, KERNALs and characters; the SuperPET's Waterloo ROMs.
    override val roms = listOf("pet.rom")
    override val models = listOf(
        ModelInfo(4032, "PET 4032", "BASIC 4, 40 columns, graphics keyboard; disks (D64, D80, D82), tapes, PRGs"),
        ModelInfo(8032, "CBM 8032", "BASIC 4, 80 columns, business keyboard"),
        ModelInfo(2001, "PET 2001", "The original (1977): BASIC 1, 8K"),
        ModelInfo(3032, "PET 3032", "BASIC 2, 32K, graphics keyboard"),
        ModelInfo(8096, "CBM 8096", "An 8032 with 64K more RAM in banks"),
        ModelInfo(8296, "CBM 8296", "BASIC 4, 80 columns; its extra RAM banked as on the 8096"),
        ModelInfo(9000, "SuperPET SP9000", "An 8032 with a 6809 and the Waterloo languages menu"),
    )
    override val fileTypes = setOf("prg", "p00", "t64", "tap", "d64", "d80", "d82")
    override fun layoutFor(model: Int) = PetLayout.bigLayoutFor(model)
    override fun classicLayoutFor(model: Int) = PetLayout.layoutFor(model)
    override val keyNames = mapOf(PetLayout.RETURN to "RETURN", PetLayout.SPACE to "SPACE", PetLayout.STOP to "RUN/STOP",
        PetLayout.SHIFT to "SHIFT", PetLayout.DOWN to "CRSR ▼", PetLayout.RIGHT to "CRSR ▶", PetLayout.DEL to "INST/DEL",
        PetLayout.HOME to "CLR/HOME", PetLayout.KP8 to "8 (keypad)", PetLayout.KP2 to "2 (keypad)",
        PetLayout.KP4 to "4 (keypad)", PetLayout.KP6 to "6 (keypad)", PetLayout.KP5 to "5 (keypad)", PetLayout.RVS to "RVS")
    override val joystickTypes = listOf(JoystickType.PET_KEYPAD, JoystickType.PET_USERPORT)
    override fun joystickKeys(type: JoystickType, bits: Int): List<Int> {
        if (type != JoystickType.PET_KEYPAD) return emptyList()
        val keys = ArrayList<Int>(5)
        if (bits and NativeMachine.JOY_UP != 0) keys += PetLayout.KP8
        if (bits and NativeMachine.JOY_DOWN != 0) keys += PetLayout.KP2
        if (bits and NativeMachine.JOY_LEFT != 0) keys += PetLayout.KP4
        if (bits and NativeMachine.JOY_RIGHT != 0) keys += PetLayout.KP6
        if (bits and NativeMachine.JOY_FIRE != 0) keys += PetLayout.SPACE
        return keys
    }
    override fun physicalKey(keyCode: Int, model: Int): IntArray? {
        val bus = PetLayout.isBusiness(model)
        val shift = if (bus) PetLayout.B_SHIFT else PetLayout.N_SHIFT
        val down = if (bus) PetLayout.B_DOWN else PetLayout.N_DOWN
        val right = if (bus) PetLayout.B_RIGHT else PetLayout.N_RIGHT
        return when (keyCode) {
            KeyEvent.KEYCODE_ENTER, KeyEvent.KEYCODE_NUMPAD_ENTER -> intArrayOf(if (bus) PetLayout.B_RETURN else PetLayout.N_RETURN)
            KeyEvent.KEYCODE_SPACE -> intArrayOf(PetLayout.SPACE)
            KeyEvent.KEYCODE_SHIFT_LEFT -> intArrayOf(shift)
            KeyEvent.KEYCODE_SHIFT_RIGHT -> intArrayOf(if (bus) 54 else 69)
            KeyEvent.KEYCODE_CAPS_LOCK -> intArrayOf(PetLayout.SHIFT_LOCK)
            KeyEvent.KEYCODE_DEL -> intArrayOf(if (bus) PetLayout.B_DEL else PetLayout.N_DEL)
            KeyEvent.KEYCODE_INSERT -> intArrayOf(shift, if (bus) PetLayout.B_DEL else PetLayout.N_DEL)
            KeyEvent.KEYCODE_MOVE_HOME -> intArrayOf(PetLayout.HOME)
            KeyEvent.KEYCODE_ESCAPE -> intArrayOf(if (bus) PetLayout.B_ESC else PetLayout.STOP)
            KeyEvent.KEYCODE_TAB -> intArrayOf(if (bus) PetLayout.B_TAB else PetLayout.RVS)
            KeyEvent.KEYCODE_BREAK, KeyEvent.KEYCODE_F1 -> intArrayOf(PetLayout.STOP)
            KeyEvent.KEYCODE_DPAD_DOWN -> intArrayOf(down)
            KeyEvent.KEYCODE_DPAD_UP -> intArrayOf(shift, down)
            KeyEvent.KEYCODE_DPAD_RIGHT -> intArrayOf(right)
            KeyEvent.KEYCODE_DPAD_LEFT -> intArrayOf(shift, right)
            KeyEvent.KEYCODE_NUMPAD_8 -> intArrayOf(PetLayout.KP8)
            KeyEvent.KEYCODE_NUMPAD_2 -> intArrayOf(PetLayout.KP2)
            KeyEvent.KEYCODE_NUMPAD_4 -> intArrayOf(PetLayout.KP4)
            KeyEvent.KEYCODE_NUMPAD_6 -> intArrayOf(PetLayout.KP6)
            KeyEvent.KEYCODE_NUMPAD_5 -> intArrayOf(PetLayout.KP5)
            else -> byLabel(keyCode, PetLayout.layoutFor(model))
        }
    }
    override fun defaultAction(b: PadButton) = when (b) {
        PadButton.B -> "key:${PetLayout.RETURN}"
        PadButton.X -> "key:${PetLayout.SPACE}"
        PadButton.Y -> "key:${PetLayout.STOP}"
        else -> commonDefault(b)
    }
}

object RainbowProfile : MachineProfile() {
    override val family = "rainbow"
    override val nativeId = NativeMachine.RAINBOW
    override val familyName = "Rainbow 100"
    // Boot ROM 23-022E5, language ROM 23-020E5, characters 23-037E3, then the stored Set-Up settings.
    override val roms = listOf("rainbow.rom")
    override val models = listOf(
        ModelInfo(256, "Rainbow 100-B", "256K; MS-DOS and CP/M-86/80 on RX50 disks (IMG, TD0, IMD)"),
        ModelInfo(896, "Rainbow 100-B (896K)", "Fully expanded memory"),
    )
    override val fileTypes = setOf("img", "td0", "imd")
    override fun layoutFor(model: Int) = Lk201Layout.big
    override fun classicLayoutFor(model: Int) = Lk201Layout.full
    override val joystickTypes = listOf(JoystickType.LK201_ARROWS)
    override fun joystickKeys(type: JoystickType, bits: Int): List<Int> {
        val keys = ArrayList<Int>(5)
        if (bits and NativeMachine.JOY_UP != 0) keys += Lk201Layout.UP
        if (bits and NativeMachine.JOY_DOWN != 0) keys += Lk201Layout.DOWN
        if (bits and NativeMachine.JOY_LEFT != 0) keys += Lk201Layout.LEFT
        if (bits and NativeMachine.JOY_RIGHT != 0) keys += Lk201Layout.RIGHT
        if (bits and NativeMachine.JOY_FIRE != 0) keys += Lk201Layout.SPACE
        return keys
    }
    override fun physicalKey(keyCode: Int, model: Int): IntArray? = when (keyCode) {
        KeyEvent.KEYCODE_ENTER -> intArrayOf(Lk201Layout.RETURN)
        KeyEvent.KEYCODE_NUMPAD_ENTER -> intArrayOf(0x95)
        KeyEvent.KEYCODE_SPACE -> intArrayOf(Lk201Layout.SPACE)
        KeyEvent.KEYCODE_DEL -> intArrayOf(Lk201Layout.DELETE)
        KeyEvent.KEYCODE_TAB -> intArrayOf(Lk201Layout.TAB)
        KeyEvent.KEYCODE_ESCAPE -> intArrayOf(Lk201Layout.ESC)
        KeyEvent.KEYCODE_SHIFT_LEFT, KeyEvent.KEYCODE_SHIFT_RIGHT -> intArrayOf(Lk201Layout.SHIFT)
        KeyEvent.KEYCODE_CTRL_LEFT, KeyEvent.KEYCODE_CTRL_RIGHT -> intArrayOf(Lk201Layout.CTRL)
        KeyEvent.KEYCODE_CAPS_LOCK -> intArrayOf(Lk201Layout.LOCK)
        KeyEvent.KEYCODE_ALT_LEFT, KeyEvent.KEYCODE_ALT_RIGHT -> intArrayOf(Lk201Layout.COMPOSE)
        KeyEvent.KEYCODE_DPAD_UP -> intArrayOf(Lk201Layout.UP)
        KeyEvent.KEYCODE_DPAD_DOWN -> intArrayOf(Lk201Layout.DOWN)
        KeyEvent.KEYCODE_DPAD_LEFT -> intArrayOf(Lk201Layout.LEFT)
        KeyEvent.KEYCODE_DPAD_RIGHT -> intArrayOf(Lk201Layout.RIGHT)
        KeyEvent.KEYCODE_F1 -> intArrayOf(0x56)
        KeyEvent.KEYCODE_F2 -> intArrayOf(0x57)
        KeyEvent.KEYCODE_F3 -> intArrayOf(0x58)
        KeyEvent.KEYCODE_F4 -> intArrayOf(0x59)
        KeyEvent.KEYCODE_F5 -> intArrayOf(0x5A)
        KeyEvent.KEYCODE_F6 -> intArrayOf(0x64)
        KeyEvent.KEYCODE_F7 -> intArrayOf(0x65)
        KeyEvent.KEYCODE_F8 -> intArrayOf(0x66)
        KeyEvent.KEYCODE_F9 -> intArrayOf(0x67)
        KeyEvent.KEYCODE_F10 -> intArrayOf(0x68)
        KeyEvent.KEYCODE_F11 -> intArrayOf(0x71)
        KeyEvent.KEYCODE_F12 -> intArrayOf(0x72)
        KeyEvent.KEYCODE_GRAVE -> intArrayOf(0xBF)
        KeyEvent.KEYCODE_APOSTROPHE -> intArrayOf(0xFB)
        else -> byLabel(keyCode, Lk201Layout.big)
    }
    override fun defaultAction(b: PadButton) = when (b) {
        PadButton.B -> "key:${Lk201Layout.RETURN}"
        PadButton.X -> "key:${Lk201Layout.SPACE}"
        PadButton.Y -> "key:${Lk201Layout.ESC}"
        else -> commonDefault(b)
    }
}

object QlProfile : MachineProfile() {
    override val family = "ql"
    override val nativeId = NativeMachine.QL
    override val familyName = "Sinclair QL"
    // QDOS JS, Minerva 1.98, Toolkit II (in the ROM port), then the IPC's 8049 firmware.
    override val roms = listOf("ql-js.rom", "ql-minerva.rom", "ql-tk2.rom", "ql-ipc.rom")
    override val models = listOf(
        ModelInfo(128, "Sinclair QL", "128K, QDOS (JS ROM), Microdrive cartridges (MDV)"),
        ModelInfo(640, "Sinclair QL + 512K", "Toolkit II too: for Pointer Environment software"),
        ModelInfo(98, "Sinclair QL (Minerva)", "Minerva 1.98, 640K and Toolkit II"),
    )
    override val fileTypes = setOf("mdv")
    override fun layoutFor(model: Int) = QlLayout.layout
    override val joystickTypes = listOf(JoystickType.QL_CTL2, JoystickType.QL_CTL1)
    override fun joystickKeys(type: JoystickType, bits: Int) = QlLayout.joystickKeys(type, bits)
    override fun physicalKey(keyCode: Int, model: Int): IntArray? = when (keyCode) {
        KeyEvent.KEYCODE_ENTER, KeyEvent.KEYCODE_NUMPAD_ENTER -> intArrayOf(QlLayout.ENTER)
        KeyEvent.KEYCODE_SPACE -> intArrayOf(QlLayout.SPACE)
        KeyEvent.KEYCODE_ESCAPE -> intArrayOf(QlLayout.ESC)
        KeyEvent.KEYCODE_TAB -> intArrayOf(QlLayout.TAB)
        KeyEvent.KEYCODE_SHIFT_LEFT, KeyEvent.KEYCODE_SHIFT_RIGHT -> intArrayOf(QlLayout.SHIFT)
        KeyEvent.KEYCODE_CTRL_LEFT, KeyEvent.KEYCODE_CTRL_RIGHT -> intArrayOf(QlLayout.CTRL)
        KeyEvent.KEYCODE_ALT_LEFT, KeyEvent.KEYCODE_ALT_RIGHT -> intArrayOf(QlLayout.ALT)
        KeyEvent.KEYCODE_CAPS_LOCK -> intArrayOf(QlLayout.CAPS)
        // The QL deletes with CTRL + left arrow.
        KeyEvent.KEYCODE_DEL -> intArrayOf(QlLayout.CTRL, QlLayout.LEFT)
        KeyEvent.KEYCODE_FORWARD_DEL -> intArrayOf(QlLayout.CTRL, QlLayout.RIGHT)
        KeyEvent.KEYCODE_DPAD_UP -> intArrayOf(QlLayout.UP)
        KeyEvent.KEYCODE_DPAD_DOWN -> intArrayOf(QlLayout.DOWN)
        KeyEvent.KEYCODE_DPAD_LEFT -> intArrayOf(QlLayout.LEFT)
        KeyEvent.KEYCODE_DPAD_RIGHT -> intArrayOf(QlLayout.RIGHT)
        KeyEvent.KEYCODE_F1 -> intArrayOf(QlLayout.F1)
        KeyEvent.KEYCODE_F2 -> intArrayOf(QlLayout.F2)
        KeyEvent.KEYCODE_F3 -> intArrayOf(QlLayout.F3)
        KeyEvent.KEYCODE_F4 -> intArrayOf(QlLayout.F4)
        KeyEvent.KEYCODE_F5 -> intArrayOf(QlLayout.F5)
        KeyEvent.KEYCODE_MINUS -> intArrayOf(45)
        KeyEvent.KEYCODE_EQUALS -> intArrayOf(29)
        KeyEvent.KEYCODE_LEFT_BRACKET -> intArrayOf(24)
        KeyEvent.KEYCODE_RIGHT_BRACKET -> intArrayOf(16)
        KeyEvent.KEYCODE_SEMICOLON -> intArrayOf(31)
        KeyEvent.KEYCODE_APOSTROPHE -> intArrayOf(23)
        KeyEvent.KEYCODE_COMMA -> intArrayOf(63)
        KeyEvent.KEYCODE_PERIOD -> intArrayOf(18)
        KeyEvent.KEYCODE_SLASH -> intArrayOf(61)
        KeyEvent.KEYCODE_BACKSLASH -> intArrayOf(13)
        else -> byLabel(keyCode, QlLayout.layout)
    }
    override fun defaultAction(b: PadButton) = when (b) {
        PadButton.B -> "key:${QlLayout.SPACE}"
        PadButton.X -> "key:${QlLayout.ENTER}"
        PadButton.Y -> "key:${QlLayout.ESC}"
        else -> commonDefault(b)
    }
}

object LisaProfile : MachineProfile() {
    override val family = "lisa"
    override val nativeId = NativeMachine.LISA
    override val familyName = "Lisa"
    // The boot ROM (Rev H) then the video state PROM. The Office System comes on a ProFile (lisa-office.dc42).
    override val roms = listOf("lisa.rom")
    override val models = listOf(ModelInfo(2, "Lisa 2/5", "68000, 2 MB, ProFile hard disk; the Lisa Office System"))
    override val fileTypes = setOf("dc42", "dc4", "dc", "image", "diskcopy")
    override val hasMouse = true
    override val stickMouseByDefault = true
    override fun layoutFor(model: Int) = LisaLayout.layout
    private val KEYS: Map<Int, Int> by lazy {
        val m = HashMap<Int, Int>()
        val letters = mapOf('A' to 0x70, 'B' to 0x6E, 'C' to 0x6D, 'D' to 0x7B, 'E' to 0x60, 'F' to 0x69, 'G' to 0x6A,
            'H' to 0x6B, 'I' to 0x53, 'J' to 0x54, 'K' to 0x55, 'L' to 0x59, 'M' to 0x58, 'N' to 0x6F, 'O' to 0x5F,
            'P' to 0x44, 'Q' to 0x75, 'R' to 0x65, 'S' to 0x76, 'T' to 0x66, 'U' to 0x52, 'V' to 0x6C, 'W' to 0x77,
            'X' to 0x7A, 'Y' to 0x67, 'Z' to 0x79)
        for ((ch, code) in letters) m[KeyEvent.KEYCODE_A + (ch - 'A')] = code
        val digits = intArrayOf(0x51, 0x74, 0x71, 0x72, 0x73, 0x64, 0x61, 0x62, 0x63, 0x50)
        for (d in 0..9) m[KeyEvent.KEYCODE_0 + d] = digits[d]
        m[KeyEvent.KEYCODE_GRAVE] = 0x68; m[KeyEvent.KEYCODE_MINUS] = 0x40; m[KeyEvent.KEYCODE_EQUALS] = 0x41
        m[KeyEvent.KEYCODE_DEL] = LisaLayout.BACKSPACE; m[KeyEvent.KEYCODE_FORWARD_DEL] = LisaLayout.BACKSPACE
        m[KeyEvent.KEYCODE_TAB] = 0x78; m[KeyEvent.KEYCODE_LEFT_BRACKET] = 0x56; m[KeyEvent.KEYCODE_RIGHT_BRACKET] = 0x57
        m[KeyEvent.KEYCODE_BACKSLASH] = 0x42; m[KeyEvent.KEYCODE_SEMICOLON] = 0x5A; m[KeyEvent.KEYCODE_APOSTROPHE] = 0x5B
        m[KeyEvent.KEYCODE_ENTER] = LisaLayout.RETURN; m[KeyEvent.KEYCODE_COMMA] = 0x5D; m[KeyEvent.KEYCODE_PERIOD] = 0x5E
        m[KeyEvent.KEYCODE_SLASH] = 0x4C; m[KeyEvent.KEYCODE_SPACE] = LisaLayout.SPACE
        m[KeyEvent.KEYCODE_SHIFT_LEFT] = LisaLayout.SHIFT; m[KeyEvent.KEYCODE_SHIFT_RIGHT] = LisaLayout.SHIFT
        m[KeyEvent.KEYCODE_CAPS_LOCK] = LisaLayout.CAPS
        m[KeyEvent.KEYCODE_ALT_LEFT] = LisaLayout.OPTION; m[KeyEvent.KEYCODE_ALT_RIGHT] = 0x4E
        m[KeyEvent.KEYCODE_META_LEFT] = LisaLayout.APPLE; m[KeyEvent.KEYCODE_META_RIGHT] = LisaLayout.APPLE
        m[KeyEvent.KEYCODE_CTRL_LEFT] = LisaLayout.APPLE; m[KeyEvent.KEYCODE_CTRL_RIGHT] = LisaLayout.APPLE
        m[KeyEvent.KEYCODE_DPAD_UP] = LisaLayout.UP; m[KeyEvent.KEYCODE_DPAD_DOWN] = LisaLayout.DOWN
        m[KeyEvent.KEYCODE_DPAD_LEFT] = LisaLayout.LEFT; m[KeyEvent.KEYCODE_DPAD_RIGHT] = LisaLayout.RIGHT
        m[KeyEvent.KEYCODE_NUM_LOCK] = 0x20; m[KeyEvent.KEYCODE_NUMPAD_SUBTRACT] = 0x21
        m[KeyEvent.KEYCODE_NUMPAD_ADD] = 0x22; m[KeyEvent.KEYCODE_NUMPAD_MULTIPLY] = 0x23
        m[KeyEvent.KEYCODE_NUMPAD_DIVIDE] = 0x27; m[KeyEvent.KEYCODE_NUMPAD_COMMA] = 0x2B
        m[KeyEvent.KEYCODE_NUMPAD_ENTER] = 0x2F; m[KeyEvent.KEYCODE_NUMPAD_DOT] = 0x2C
        val kp = intArrayOf(0x49, 0x4D, 0x2D, 0x2E, 0x28, 0x29, 0x2A, 0x24, 0x25, 0x26)
        for (d in 0..9) m[KeyEvent.KEYCODE_NUMPAD_0 + d] = kp[d]
        m
    }
    override fun physicalKey(keyCode: Int, model: Int): IntArray? = KEYS[keyCode]?.let { intArrayOf(it) }
    override fun defaultAction(b: PadButton) = when (b) {
        PadButton.A -> "mouseL"
        PadButton.B -> "key:${LisaLayout.RETURN}"
        PadButton.X -> "key:${LisaLayout.SPACE}"
        PadButton.Y -> "key:${LisaLayout.APPLE}"
        PadButton.L2 -> "mouse"
        else -> commonDefault(b)
    }

    /** A Lisa disk: a DiskCopy image with tags and no Macintosh volume, or a ProFile (5 or 10 MB). */
    fun isLisaDisk(d: ByteArray): Boolean {
        if (d.size < 0x54 || d[0x52] != 1.toByte() || d[0x53] != 0.toByte() || (d[0].toInt() and 0xFF) > 63) return false
        fun be(o: Int) = ((d[o].toInt() and 0xFF) shl 24) or ((d[o + 1].toInt() and 0xFF) shl 16) or
            ((d[o + 2].toInt() and 0xFF) shl 8) or (d[o + 3].toInt() and 0xFF)
        val size = be(0x40); val tags = be(0x44)
        if (size >= 4_000_000) return true
        if (size != 409600 && size != 819200 || tags == 0 || d.size < 0x54 + 1026) return false
        val sig = ((d[0x54 + 1024].toInt() and 0xFF) shl 8) or (d[0x54 + 1025].toInt() and 0xFF)
        return sig != 0x4244 && sig != 0xD2D7
    }

    /** A ProFile image (kept as the hard disk, written back in place). */
    fun isHardDisk(size: Long) = size > 1_000_000
}

object Machines {
    /**
     * Computers this build leaves out (the public phone build drops the ones
     * that are only interesting with their original software).
     */
    private val hidden: Set<String> = BuildConfig.HIDDEN_MACHINES.split(',').map { it.trim() }.filter { it.isNotEmpty() }.toSet()
    private val only: Set<String> = BuildConfig.ONLY_MACHINES.split(',').map { it.trim() }.filter { it.isNotEmpty() }.toSet()
    fun isAvailable(p: MachineProfile) = p.family !in hidden && (only.isEmpty() || p.family in only)

    val all: List<MachineProfile> get() = everything.filter(::isAvailable)
    // An ImageDisk image of an Acorn disc: its first track has 10 or 16 sectors of 256 bytes (DFS or ADFS).
    fun isAcornImd(d: ByteArray): Boolean {
        var p = d.indexOf(0x1A.toByte()) + 1
        if (p <= 0 || p + 5 > d.size) return false
        val ns = d[p + 3].toInt() and 0xFF
        val sz = d[p + 4].toInt()
        return sz == 1 && (ns == 10 || ns == 16)
    }

    private val everything: List<MachineProfile> = listOf(SpectrumProfile, CpcProfile, C64Profile, Vic20Profile, BbcProfile, Apple2Profile, Zx81Profile, AtariProfile, ElectronProfile, OricProfile, DragonProfile, CocoProfile, Trs80Profile, PcProfile, AtariStProfile, MacProfile, AmigaProfile, MsxProfile, AtomProfile, AcornSystemProfile, Plus4Profile, C128Profile, Victor9kProfile, Max80Profile, ApricotProfile, PlexusProfile, TriplexProfile, M20Profile, C900Profile, ArchimedesProfile, Apple2gsProfile, LisaProfile, Ti99Profile, PetProfile, RainbowProfile, QlProfile, Pc486Profile, PentiumProfile, IMacProfile, Rm380zProfile, Rm480zProfile, NimbusProfile, Osborne1Profile, OsborneExecProfile, KayproProfile, LynxProfile, NewBrainProfile, Pc1512Profile, Pc1640Profile, PcwProfile, AltairProfile, Sol20Profile, SorcererProfile)

    fun forFamily(family: String): MachineProfile = all.firstOrNull { it.family == family } ?: SpectrumProfile

    /** A manufacturer and its computers, for the Computer menu. */
    class Maker(val name: String, val lineup: String, val machines: List<Pair<MachineProfile, ModelInfo>>)

    private fun makerOf(p: MachineProfile, model: Int): String = when (p) {
        M20Profile -> "Olivetti"
        TriplexProfile -> "Torch"
        BbcProfile -> if (model == 6) "Torch" else "Acorn"
        ElectronProfile, AtomProfile, AcornSystemProfile, ArchimedesProfile -> "Acorn"
        CpcProfile -> "Amstrad"
        Apple2Profile, MacProfile, IMacProfile, Apple2gsProfile, LisaProfile -> "Apple"
        AtariProfile, AtariStProfile -> "Atari"
        C64Profile, Vic20Profile, AmigaProfile, Plus4Profile, C128Profile, PetProfile, C900Profile -> "Commodore"
        DragonProfile -> "Dragon Data"
        PcProfile -> if (model == 2) "Tandy" else "IBM"
        Pc486Profile, PentiumProfile -> "PC compatible"
        MsxProfile -> "MSX"
        Victor9kProfile -> "Victor"
        Max80Profile -> "Lobo"
        ApricotProfile -> "ACT"
        PlexusProfile -> "Plexus"
        OricProfile -> "Oric"
        SpectrumProfile -> if (model == 5) "Pentagon" else "Sinclair"
        Zx81Profile, QlProfile -> "Sinclair"
        Ti99Profile -> "Texas Instruments"
        RainbowProfile -> "DEC"
        Rm380zProfile, Rm480zProfile, NimbusProfile -> "Research Machines"
        Osborne1Profile, OsborneExecProfile -> "Osborne"
        KayproProfile -> "Kaypro"
        LynxProfile -> "Camputers"
        NewBrainProfile -> "Grundy"
        AltairProfile -> if (model == 2) "IMSAI" else "MITS"
        Sol20Profile -> "Processor Technology"
        SorcererProfile -> "Exidy"
        Pc1512Profile, Pc1640Profile, PcwProfile -> "Amstrad"
        else -> "Tandy"                                  // TRS-80, CoCo
    }

    private val LINEUPS = mapOf(
        "Acorn" to "Archimedes A3000, Atom, BBC Micro, BBC Master, Electron, System 3, System 5",
        "ACT" to "Apricot PC / Xi",
        "Amstrad" to "CPC 464, CPC 6128",
        "Apple" to "Apple II family, IIGS, Lisa, Macintosh, iMac G3",
        "Atari" to "800XL, ST",
        "Commodore" to "64, 128, VIC-20, 16, Plus/4, Amiga, PET / CBM, 900 (Unix-like Coherent)",
        "DEC" to "Rainbow 100",
        "Dragon Data" to "Dragon 32, Dragon 64",
        "Exidy" to "Sorcerer",
        "IBM" to "PC/XT",
        "IMSAI" to "IMSAI 8080",
        "Lobo" to "MAX-80",
        "MITS" to "Altair 8800",
        "MSX" to "MSX1, MSX2 (the shared standard)",
        "Oric" to "Atmos, Oric-1",
        "PC compatible" to "486 PC, Pentium PC (SVGA, Sound Blaster 16, CD-ROM)",
        "Plexus" to "P/20",
        "Processor Technology" to "Sol-20",
        "Research Machines" to "380Z, LINK 480Z, Nimbus PC-186",
        "Pentagon" to "Pentagon 128 (Spectrum clone with TR-DOS)",
        "Sinclair" to "ZX Spectrum 16K, 48K, 128K, +2, +2A, +3, ZX81, QL",
        "Victor" to "Victor 9000 (ACT Sirius 1)",
        "Tandy" to "TRS-80, Color Computer 2, Tandy 1000",
        "Texas Instruments" to "TI-99/4A, TI-99/4",
        "Olivetti" to "M20 (PCOS and CP/M-8000)",
        "Torch" to "CF240 (a BBC Micro with Torch's Z80, running CPN), Triple X (Unix)",
    )

    // (every edition now carries the Cambridge Workstation's and the Torch's ROMs)
    private fun modelShown(p: MachineProfile, model: Int) = true

    // Within a maker: families in this order, then each family's own model order.
    private val ORDER = listOf(ArchimedesProfile, AtomProfile, BbcProfile, ElectronProfile, AcornSystemProfile, CpcProfile, Apple2Profile, Apple2gsProfile, LisaProfile, MacProfile, IMacProfile, AtariProfile, AtariStProfile,
        C64Profile, C128Profile, Vic20Profile, Plus4Profile, PetProfile, AmigaProfile, DragonProfile, PcProfile, Pc1512Profile, Pc1640Profile, PcwProfile, Pc486Profile, PentiumProfile, MsxProfile, OricProfile, SpectrumProfile, Zx81Profile, QlProfile,
        Trs80Profile, CocoProfile, Ti99Profile, RainbowProfile, Victor9kProfile, Max80Profile, ApricotProfile, PlexusProfile, TriplexProfile, M20Profile, C900Profile, Rm380zProfile, Rm480zProfile, NimbusProfile,
        Osborne1Profile, OsborneExecProfile, KayproProfile, LynxProfile, NewBrainProfile, AltairProfile, Sol20Profile, SorcererProfile)

    /** Every computer grouped by manufacturer, alphabetically. */
    val makers: List<Maker> by lazy {
        ORDER.filter(::isAvailable).flatMap { p -> p.models.filter { modelShown(p, it.id) }.map { p to it } }
            .groupBy { makerOf(it.first, it.second.id) }
            .toSortedMap()
            .map { (name, list) -> Maker(name, (LINEUPS[name] ?: "").let { if (isAvailable(LisaProfile)) it else it.replace(", Lisa", "") }.let { if (Product.RETROBEEB && name == "Acorn") "BBC Micro, BBC Master, Electron, Atom, System 3, System 5" else it }, list) }
    }

    /** Which computer a file is for. .SNA is used by both, so look inside. */
    /**
     * Which computer a file is for. Several formats are shared, so look
     * inside; `hint` (the computer chosen in the browser, or running) decides
     * what the file itself can't.
     */
    fun forFile(ext: String, data: ByteArray, hint: MachineProfile? = null): MachineProfile? =
        forFileAny(ext, data, hint)?.takeIf(::isAvailable)

    /** A Spectrum .TAP: a header block (19 bytes, flag 0) or, for headerless loaders, any first block whose
     *  length fits the file and whose bytes XOR to nothing. */
    private fun isSpectrumTap(d: ByteArray, header: Boolean): Boolean {
        if (d.size < 4) return false
        val n = (d[0].toInt() and 0xFF) or ((d[1].toInt() and 0xFF) shl 8)
        if (n < 2 || n + 2 > d.size || (header && (n != 19 || d[2] != 0.toByte()))) return false
        var x = 0
        for (i in 0 until n) x = x xor d[2 + i].toInt()
        return (x and 0xFF) == 0
    }

    private fun forFileAny(ext: String, data: ByteArray, hint: MachineProfile?): MachineProfile? {
        val cbm = if (hint === Vic20Profile || hint === Plus4Profile || hint === C128Profile || hint === PetProfile) hint else C64Profile
        // Of RetroBeeb's computers, only the Atom has .DSK and .TAP; ADFS discs are the BBC's or the Electron's.
        if (Product.RETROBEEB) when (ext) {
            "dsk", "tap" -> return AtomProfile
            "adf", "adl" -> return if (hint === ElectronProfile) ElectronProfile else BbcProfile
        }
        return when (ext) {
            "sna" -> if (data.size >= 8 && String(data, 0, 8, Charsets.ISO_8859_1) == "MV - SNA") CpcProfile else SpectrumProfile
            // .DSK: Amstrad images have a header; Apple ones are plain 140K sector dumps.
            "rpk" -> Ti99Profile
            "vdk" -> DragonProfile
            "jv1", "jv3" -> Trs80Profile
            "dsk" -> if (hint === SorcererProfile || (SorcererProfile.isDisc(data.size) && !isCpcDsk(data))) SorcererProfile
                else if (hint === NewBrainProfile) NewBrainProfile
                else if (hint === AltairProfile || (AltairProfile.isAltairDisk(data.size) && !isCpcDsk(data))) AltairProfile
                else if (hint === PcwProfile || isPcwBootDisk(data)) PcwProfile
                else if (hint === MsxProfile || hint === AtomProfile || hint === ApricotProfile || hint === Ti99Profile || hint === DragonProfile || hint === CocoProfile || hint === Trs80Profile || hint === OricProfile) hint
                else if (isOricDisk(data)) OricProfile
                else if (Ti99Profile.isTiDisk(data)) Ti99Profile
                else if (data.size >= 22 && String(data, 0, 22, Charsets.ISO_8859_1) == "ACT Apricot disk image") ApricotProfile
                else if (isCpcDsk(data) && (hint === SpectrumProfile || (hint !== CpcProfile && isPlus3Disk(data)))) SpectrumProfile
                else if (hint === MacProfile || isMacDisk(data)) MacProfile
                else if (hint === PcProfile || isPcDisk(data)) PcProfile
                else if (data.size >= 8 && (String(data, 0, 8, Charsets.ISO_8859_1) == "MV - CPC" ||
                    String(data, 0, 8, Charsets.ISO_8859_1) == "EXTENDED")) CpcProfile
                else if (data.size == 143360 || data.size == 232960) (if (hint === Apple2gsProfile) Apple2gsProfile else Apple2Profile)
                else CpcProfile
            "2mg", "2img", "hdv" -> if (hint === Apple2Profile && Apple2Profile.isHardDisk(ext, data.size.toLong())) Apple2Profile else Apple2gsProfile
            "po" -> if (hint === Apple2Profile && Apple2Profile.isHardDisk(ext, data.size.toLong())) Apple2Profile
                else if (hint === Apple2gsProfile || Apple2gsProfile.isVolume(ext, data.size)) Apple2gsProfile else Apple2Profile
            "do", "woz" -> if (hint === Apple2gsProfile) Apple2gsProfile else Apple2Profile
            "atm", "40t", "atd" -> AtomProfile
            "ssd", "dsd" -> if (hint === ElectronProfile) ElectronProfile else if (ext == "ssd" && (hint === AcornSystemProfile || AcornSystemProfile.isSystemDisc(data))) AcornSystemProfile else BbcProfile
            "t42" -> BbcProfile
            // ADFS discs: the BBC's when a BBC is running
            "adf", "adl" -> if (hint === ElectronProfile) ElectronProfile
                else if (hint === BbcProfile) BbcProfile
                else if (ext == "adl") ArchimedesProfile
                else if (hint === ArchimedesProfile || (hint !== AmigaProfile && ArchimedesProfile.isArchimedesDisk(data.size))) ArchimedesProfile
                else AmigaProfile
            "ldf" -> LynxProfile
            "nbt" -> NewBrainProfile
            "hex" -> if (hint === Sol20Profile) Sol20Profile else AltairProfile
            // North Star discs: the Sol-20's usual drives, or an Altair's or IMSAI's
            "nsi" -> if (hint === AltairProfile) AltairProfile else Sol20Profile
            "svh" -> Sol20Profile
            "raw" -> if (Sol20Profile.isHeliosRaw(data)) Sol20Profile else null
            "bas", "dat" -> if (hint === NewBrainProfile || NewBrainProfile.isTapeFile(data)) NewBrainProfile else null
            "tap" -> when {
                // A tape that says what it is first, then the computer that's selected.
                data.size >= 14 && String(data, 0, 12, Charsets.ISO_8859_1) == "C64-TAPE-RAW" -> when {
                    hint === PetProfile -> PetProfile
                    data[13].toInt() == 1 -> Vic20Profile              // TAP platform byte
                    data[13].toInt() == 3 -> PetProfile
                    else -> cbm
                }
                isSpectrumTap(data, true) -> SpectrumProfile
                hint === LynxProfile || hint === AltairProfile || hint === AtomProfile -> hint
                hint === SpectrumProfile && isSpectrumTap(data, false) -> SpectrumProfile
                data.size > 1 && data[0] == 0x16.toByte() && data[1] == 0x16.toByte() -> OricProfile
                LynxProfile.isLynxTap(data) -> LynxProfile
                AltairProfile.isMitsTape(data) -> AltairProfile
                hint === SpectrumProfile || hint === OricProfile -> hint
                data.isNotEmpty() && data[0] == 0x16.toByte() && !isSpectrumTap(data, false) -> OricProfile
                else -> SpectrumProfile
            }
            "p00", "t64" -> cbm
            "prg" -> if (hint === Plus4Profile || hint === C128Profile || hint === PetProfile) hint else when (loadAddress(data)) {
                0x1C01 -> C128Profile
                0x0801 -> C64Profile
                0x1001, 0x0401, 0x1201, 0xA000 -> Vic20Profile
                else -> cbm
            }
            "d80", "d82" -> PetProfile
            "d64" -> if (hint === Plus4Profile || hint === C128Profile || hint === PetProfile) hint else when (firstFileAddress(data)) {
                0x1C01 -> C128Profile
                0x0801 -> C64Profile
                0x1001, 0x0401, 0x1201 -> Vic20Profile
                else -> cbm
            }
            "nib" -> if (hint === Apple2Profile || hint === Apple2gsProfile) hint else cbm
            "g64" -> cbm
            "td0" -> if (hint in cpmPortables || hint === PcwProfile || hint === NewBrainProfile) hint!! else RainbowProfile
            "toast", "cdr" -> IMacProfile
            "iso", "cue" -> if (hint === PentiumProfile || hint === IMacProfile) hint else Pc486Profile
            "img", "ima", "vfd", "flp", "hdd", "vhd", "hdf" -> when {
                hint === Pc486Profile || hint === PentiumProfile || (hint === IMacProfile && ext in IMacProfile.fileTypes) -> hint!!
                hint === Pc1512Profile || hint === Pc1640Profile -> hint!!
                hint === NimbusProfile && ext in setOf("img", "flp") -> NimbusProfile
                isNimbusDisk(data) -> NimbusProfile
                else -> forFileRest(ext, data, hint)
            }
            else -> forFileRest(ext, data, hint)
        }
    }

    // The Osborne and Kaypro floppies are only told apart by the browser tab.
    private val cpmPortables = setOf<MachineProfile?>(Osborne1Profile, OsborneExecProfile, KayproProfile)

    private fun forFileRest(ext: String, data: ByteArray, hint: MachineProfile?): MachineProfile? {
        val cbm = if (hint === Vic20Profile || hint === Plus4Profile || hint === C128Profile || hint === PetProfile) hint else C64Profile
        return when (ext) {
            "img", "ima" -> if (hint === Pc1512Profile || hint === Pc1640Profile) hint!!
                else if (ext == "img" && (hint === RainbowProfile || hint === Rm380zProfile || hint === Rm480zProfile || hint === NimbusProfile || hint in cpmPortables)) hint!!
                else if (ext == "img" && (hint === C900Profile || C900Profile.isDisc(data.size))) C900Profile
                else if (ext == "img" && (hint === M20Profile || M20Profile.isDisc(data.size) || data.size == M20Profile.HARD_DISC)) M20Profile
                else if (ext == "img" && (hint === TriplexProfile || TriplexProfile.isTriplexDisk(data))) TriplexProfile
                else if (ext == "img" && (hint === PlexusProfile || PlexusProfile.isPlexusDisk(data))) PlexusProfile
                else if ((hint === Victor9kProfile || hint === ApricotProfile) && ext == "img") hint
                else if (hint === MacProfile || isMacDisk(data) || MacProfile.isHardDisk(ext, data, data.size.toLong())) MacProfile else PcProfile
            "hda" -> if (hint === IMacProfile) IMacProfile else MacProfile
            "hd" -> AtariStProfile
            "image", "dc42", "dc4", "diskcopy", "dc" -> if (hint === LisaProfile || (hint !== MacProfile && LisaProfile.isLisaDisk(data))) LisaProfile else MacProfile
            "hdd" -> if (hint === C900Profile || data.size == C900Profile.HARD_DISC) C900Profile else if (hint === M20Profile || data.size == M20Profile.HARD_DISC) M20Profile else if (hint === Victor9kProfile || hint === ApricotProfile || hint === Pc1512Profile || hint === Pc1640Profile) hint else PcProfile
            "hdf" -> if (hint === AmigaProfile || (hint !== ArchimedesProfile && hint !== PcProfile && AmigaProfile.isAmigaHardFile(data))) AmigaProfile
                else if (hint === ArchimedesProfile || (hint !== PcProfile && ArchimedesProfile.isArchimedesHardDisc(data))) ArchimedesProfile
                else if (hint === Pc1512Profile || hint === Pc1640Profile) hint!!
                else PcProfile
            "imd" -> if (hint === TriplexProfile) hint else if (hint === PcwProfile || hint === NewBrainProfile) hint!!
                else if (hint === RainbowProfile || hint === Rm380zProfile || hint === Rm480zProfile || hint === NimbusProfile || hint in cpmPortables) hint!!
                else if (hint === BbcProfile || isAcornImd(data)) BbcProfile else Max80Profile
            "dmk" -> Max80Profile
            // Atari tapes have a "FUJI" header; Dragon ones are the raw tape bytes. Dragon and
            // CoCo tapes look the same, so only the browser's tab picks the CoCo.
            "cas" -> if (hint === MsxProfile || (data.size >= 4 && data[0] == 0x1F.toByte() && data[1] == 0xA6.toByte() &&
                    data[2] == 0xDE.toByte() && data[3] == 0xBA.toByte())) MsxProfile
                else if (hint === DragonProfile || hint === CocoProfile || hint === AtariProfile || hint === Trs80Profile) hint
                else if (data.size >= 4 && String(data, 0, 4, Charsets.ISO_8859_1) == "FUJI") AtariProfile
                else if (isTrs80Tape(data)) Trs80Profile else DragonProfile
            // MSX cartridges start "AB" (bigger MegaROMs may not, so the browser tab can decide).
            "rom" -> if (hint === DragonProfile || hint === CocoProfile || hint === MsxProfile || hint === SorcererProfile) hint
                else if (data.size >= 2 && data[0] == 'A'.code.toByte() && data[1] == 'B'.code.toByte()) MsxProfile
                else AtariProfile
            "ccc" -> if (hint === CocoProfile) CocoProfile else DragonProfile
            // UEF tapes are for the BBC Micro or the Electron: the browser's tab decides,
            // else the tape's own "target machine" chunk.
            "uef" -> if (hint === ElectronProfile || hint === BbcProfile || hint === AtomProfile) hint
                else when (uefTarget(data)) { 1 -> ElectronProfile; 4 -> AtomProfile; else -> BbcProfile }
            // C64 .CRTs have a header; VIC-20 "crt" files are often plain ROM dumps.
            "crt" -> if (data.size >= 16 && String(data, 0, 13, Charsets.ISO_8859_1) == "C64 CARTRIDGE") C64Profile else Vic20Profile
            "bin" -> if (C900Profile.isDisc(data.size) || (hint === C900Profile && data.size > 131072)) C900Profile else if (hint === Ti99Profile || hint === AltairProfile) hint else if (hint === SorcererProfile || SorcererProfile.isProgram(data)) SorcererProfile else all.firstOrNull { ext in it.fileTypes }
            else -> all.firstOrNull { ext in it.fileTypes }
        }
    }

    /** Oric disks are MFM_DISK (raw tracks) or the older ORICDISK sector dumps. */
    private fun isOricDisk(d: ByteArray) = d.size >= 256 &&
        (String(d, 0, 8, Charsets.ISO_8859_1) == "MFM_DISK" || String(d, 0, 8, Charsets.ISO_8859_1) == "ORICDISK")

    private fun isCpcDsk(d: ByteArray) = d.size >= 0x200 &&
        (String(d, 0, 8, Charsets.ISO_8859_1) == "MV - CPC" || String(d, 0, 8, Charsets.ISO_8859_1) == "EXTENDED")

    /** A PCW start-up disc: an Amstrad DSK whose track 0 sector 1 adds up to FFh, as the PCW's loader wants (01h on the 9512). */
    fun isPcwBootDisk(d: ByteArray): Boolean { val s = pcwBootSum(d); return s == 0xFF || s == 0x01 }
    /** A PCW9512 start-up disc: only the 9512 starts it. */
    fun isPcw9512Disk(d: ByteArray) = pcwBootSum(d) == 0x01

    private fun pcwBootSum(d: ByteArray): Int {
        if (!isCpcDsk(d) || d.size < 0x300) return -1
        val ext = String(d, 0, 8, Charsets.ISO_8859_1) == "EXTENDED"
        val t = 0x100
        if (String(d, t, 10, Charsets.ISO_8859_1) != "Track-Info") return -1
        val n = d[t + 0x15].toInt() and 0xFF
        var off = t + 0x100
        for (i in 0 until minOf(n, 29)) {
            val e = t + 0x18 + i * 8
            val size = if (ext) (d[e + 6].toInt() and 0xFF) or ((d[e + 7].toInt() and 0xFF) shl 8)
                else 128 shl minOf(d[t + 0x14].toInt() and 7, 6)
            if ((d[e + 2].toInt() and 0xFF) == 1) {
                if (size < 512 || off + 512 > d.size) return -1
                var sum = 0
                for (k in 0 until 512) sum += d[off + k].toInt() and 0xFF
                return sum and 0xFF
            }
            off += size
        }
        return -1
    }

    /** A +3 disk: Amstrad DSK whose first track numbers its sectors from 1 (CPC formats use &41 or &C1). */
    private fun isPlus3Disk(d: ByteArray): Boolean {
        if (!isCpcDsk(d)) return false
        val r = d[0x11A].toInt() and 0xFF
        return r in 1..9
    }

    /** A Macintosh 400K/800K disk: raw with an HFS or MFS volume, or a DiskCopy 4.2 image. */
    fun isMacDisk(d: ByteArray): Boolean {
        if ((d.size == 409600 || d.size == 819200) &&
            ((d[1024] == 0x42.toByte() && d[1025] == 0x44.toByte()) || (d[1024] == 0xD2.toByte() && d[1025] == 0xD7.toByte()))) return true
        if (d.size < 0x54 || d[0x52] != 1.toByte() || d[0x53] != 0.toByte() || (d[0].toInt() and 0xFF) > 63) return false
        val size = ((d[0x40].toInt() and 0xFF) shl 24) or ((d[0x41].toInt() and 0xFF) shl 16) or
            ((d[0x42].toInt() and 0xFF) shl 8) or (d[0x43].toInt() and 0xFF)
        return size == 409600 || size == 819200
    }

    /** A raw PC floppy image (standard size, DOS boot sector). */
    private fun isPcDisk(d: ByteArray): Boolean =
        d.size in setOf(163840, 184320, 327680, 368640, 737280, 1228800, 1474560) &&
            (d[0] == 0xEB.toByte() || d[0] == 0xE9.toByte()) && d[11] == 0.toByte() && d[12] == 2.toByte()

    /** TRS-80 tapes: a leader of zeros then &A5 (500 baud), or of &55 then &7F (1500 baud). */
    private fun isTrs80Tape(d: ByteArray): Boolean {
        var p = 0
        while (p < d.size && (d[p] == 0.toByte() || d[p] == 0x55.toByte())) p++
        return p in 1 until d.size && (d[p] == 0xA5.toByte() || d[p] == 0x7F.toByte())
    }

    /** A UEF tape's target machine (chunk &0005: 1 = Electron), or -1. */
    private fun uefTarget(d0: ByteArray): Int = try {
        val d = if (d0.size > 2 && d0[0] == 0x1F.toByte() && d0[1] == 0x8B.toByte())
            java.util.zip.GZIPInputStream(d0.inputStream()).use { it.readBytes() } else d0
        var p = 12
        var t = -1
        while (p + 6 <= d.size) {
            val id = (d[p].toInt() and 0xFF) or ((d[p + 1].toInt() and 0xFF) shl 8)
            val n = (d[p + 2].toInt() and 0xFF) or ((d[p + 3].toInt() and 0xFF) shl 8) or
                ((d[p + 4].toInt() and 0xFF) shl 16) or ((d[p + 5].toInt() and 0xFF) shl 24)
            if (id == 0x0005 && n >= 1 && p + 6 < d.size) { t = d[p + 6].toInt() and 0x0F; break }
            if (id >= 0x0100 || n < 0) break
            p += 6 + n
        }
        t
    } catch (e: Exception) { -1 }

    private fun loadAddress(d: ByteArray) = if (d.size >= 2) (d[0].toInt() and 0xFF) or ((d[1].toInt() and 0xFF) shl 8) else -1

    /** Load address of the first program on a .D64 disk (-1 if unknown). */
    private fun firstFileAddress(d: ByteArray): Int {
        fun off(t: Int, s: Int): Int {
            var o = 0
            for (x in 1 until t) o += if (x <= 17) 21 else if (x <= 24) 19 else if (x <= 30) 18 else 17
            return (o + s) * 256
        }
        if (d.size < 174848) return -1
        val dir = off(18, 1)
        for (e in 0 until 8) {
            val ent = dir + e * 32
            val type = d[ent + 2].toInt() and 0xFF
            if (type and 7 != 2) continue
            val t = d[ent + 3].toInt() and 0xFF
            val s = d[ent + 4].toInt() and 0xFF
            if (t == 0 || t > 40) return -1
            val o = off(t, s)
            if (o + 4 > d.size) return -1
            return (d[o + 2].toInt() and 0xFF) or ((d[o + 3].toInt() and 0xFF) shl 8)
        }
        return -1
    }

    val allFileTypes: Set<String> get() = all.flatMap { it.fileTypes }.toSet()
}

/**
 * Amstrad CPC keyboard (464/6128 main block). Key code = row * 8 + bit of
 * the CPC's 10 x 8 keyboard matrix.
 */
object CpcLayout {
    const val RETURN = 18
    const val SPACE = 47
    const val SHIFT = 21
    const val CONTROL = 23

    val layout get() = layout6128
    val layout6128 by lazy { build(Themes.CPC6128) }
    val layout464 by lazy { build(Themes.CPC464) }

    private fun build(theme: KeyTheme) = KeyboardLayout(
        "Amstrad CPC",
        listOf(
            listOf(
                KeyDef("ESC", 66, style = KeyDef.SPECIAL), KeyDef("1", 64, symbol = "!"), KeyDef("2", 65, symbol = "\""),
                KeyDef("3", 57, symbol = "#"), KeyDef("4", 56, symbol = "$"), KeyDef("5", 49, symbol = "%"),
                KeyDef("6", 48, symbol = "&"), KeyDef("7", 41, symbol = "'"), KeyDef("8", 40, symbol = "("),
                KeyDef("9", 33, symbol = ")"), KeyDef("0", 32, symbol = "_"), KeyDef("-", 25, symbol = "="),
                KeyDef("^", 24, symbol = "£"), KeyDef("CLR", 16, style = KeyDef.SPECIAL), KeyDef("DEL", 79, style = KeyDef.SPECIAL),
            ),
            listOf(
                KeyDef("TAB", 68, weight = 1.5f, style = KeyDef.SPECIAL),
                KeyDef("Q", 67), KeyDef("W", 59), KeyDef("E", 58), KeyDef("R", 50), KeyDef("T", 51),
                KeyDef("Y", 43), KeyDef("U", 42), KeyDef("I", 35), KeyDef("O", 34), KeyDef("P", 27),
                KeyDef("@", 26, symbol = "|"), KeyDef("[", 17, symbol = "{"),
                KeyDef("RETURN", RETURN, weight = 1.5f, style = KeyDef.SPECIAL),
            ),
            listOf(
                KeyDef("CAPS\nLOCK", 70, weight = 1.75f, style = KeyDef.SPECIAL),
                KeyDef("A", 69), KeyDef("S", 60), KeyDef("D", 61), KeyDef("F", 53), KeyDef("G", 52),
                KeyDef("H", 44), KeyDef("J", 45), KeyDef("K", 37), KeyDef("L", 36),
                KeyDef(":", 29, symbol = "*"), KeyDef(";", 28, symbol = "+"), KeyDef("]", 19, symbol = "}"),
                KeyDef("COPY", 9, weight = 1.25f, style = KeyDef.FUNCTION),
            ),
            listOf(
                KeyDef("SHIFT", SHIFT, weight = 2f, modifier = true, style = KeyDef.SPECIAL),
                KeyDef("Z", 71), KeyDef("X", 63), KeyDef("C", 62), KeyDef("V", 55), KeyDef("B", 54),
                KeyDef("N", 46), KeyDef("M", 38),
                KeyDef(",", 39, symbol = "<"), KeyDef(".", 31, symbol = ">"), KeyDef("/", 30, symbol = "?"),
                KeyDef("\\", 22, symbol = "`"),
                KeyDef("SHIFT", SHIFT, weight = 2f, modifier = true, style = KeyDef.SPECIAL),
            ),
            listOf(
                KeyDef("CONTROL", CONTROL, weight = 2f, modifier = true, style = KeyDef.SPECIAL),
                KeyDef("◀", 8, style = KeyDef.FUNCTION), KeyDef("▲", 0, style = KeyDef.FUNCTION),
                KeyDef("SPACE", SPACE, weight = 7f),
                KeyDef("▼", 2, style = KeyDef.FUNCTION), KeyDef("▶", 1, style = KeyDef.FUNCTION),
                KeyDef("ENTER", 6, weight = 2f, style = KeyDef.FUNCTION),
            ),
        ),
        theme = theme,
    )
}

/**
 * Amstrad PCW8256/8512 keyboard. Key code = the keyboard byte (3FF0h + n) x 8 + bit.
 */
object PcwLayout {
    const val RETURN = 2 * 8 + 2
    const val ENTER = 10 * 8 + 5
    const val SPACE = 5 * 8 + 7
    const val SHIFT = 2 * 8 + 5
    const val EXTRA = 10 * 8 + 1
    const val ALT = 10 * 8 + 7
    const val DEL_LEFT = 9 * 8 + 7
    const val DEL_RIGHT = 2 * 8 + 0
    const val TAB = 8 * 8 + 4
    const val STOP = 8 * 8 + 2
    const val LOCK = 8 * 8 + 6
    const val EXIT = 1 * 8 + 0
    const val UP = 1 * 8 + 6
    const val DOWN = 10 * 8 + 6
    const val LEFT = 1 * 8 + 7
    const val RIGHT = 0 * 8 + 6
    const val F1 = 0 * 8 + 2
    const val F3 = 0 * 8 + 0
    const val F5 = 10 * 8 + 0
    const val F7 = 10 * 8 + 4

    val layout by lazy {
        KeyboardLayout(
            "Amstrad PCW",
            listOf(
                listOf(
                    KeyDef("F1\nF2", F1, style = KeyDef.FUNCTION), KeyDef("F3\nF4", F3, style = KeyDef.FUNCTION),
                    KeyDef("F5\nF6", F5, style = KeyDef.FUNCTION), KeyDef("F7\nF8", F7, style = KeyDef.FUNCTION),
                    KeyDef("EXIT", EXIT, style = KeyDef.SPECIAL), KeyDef("PTR", 1 * 8 + 1, style = KeyDef.SPECIAL),
                    KeyDef("CUT", 1 * 8 + 2, style = KeyDef.SPECIAL), KeyDef("COPY", 1 * 8 + 3, style = KeyDef.SPECIAL),
                    KeyDef("PASTE", 0 * 8 + 3, style = KeyDef.SPECIAL), KeyDef("CAN", 10 * 8 + 2, style = KeyDef.SPECIAL),
                ),
                listOf(
                    KeyDef("STOP", STOP, style = KeyDef.SPECIAL), KeyDef("1", 8 * 8 + 0, symbol = "!"), KeyDef("2", 8 * 8 + 1, symbol = "\""),
                    KeyDef("3", 7 * 8 + 1, symbol = "£"), KeyDef("4", 7 * 8 + 0, symbol = "$"), KeyDef("5", 6 * 8 + 1, symbol = "%"),
                    KeyDef("6", 6 * 8 + 0, symbol = "'"), KeyDef("7", 5 * 8 + 1, symbol = "&"), KeyDef("8", 5 * 8 + 0, symbol = "*"),
                    KeyDef("9", 4 * 8 + 1, symbol = "("), KeyDef("0", 4 * 8 + 0, symbol = ")"), KeyDef("-", 3 * 8 + 1, symbol = "_"),
                    KeyDef("=", 3 * 8 + 0, symbol = "+"), KeyDef("←DEL", DEL_LEFT, weight = 1.5f, style = KeyDef.SPECIAL),
                ),
                listOf(
                    KeyDef("TAB", TAB, weight = 1.5f, style = KeyDef.SPECIAL),
                    KeyDef("Q", 8 * 8 + 3), KeyDef("W", 7 * 8 + 3), KeyDef("E", 7 * 8 + 2), KeyDef("R", 6 * 8 + 2), KeyDef("T", 6 * 8 + 3),
                    KeyDef("Y", 5 * 8 + 3), KeyDef("U", 5 * 8 + 2), KeyDef("I", 4 * 8 + 3), KeyDef("O", 4 * 8 + 2), KeyDef("P", 3 * 8 + 3),
                    KeyDef("[", 3 * 8 + 2, symbol = "{"), KeyDef("]", 2 * 8 + 1, symbol = "}"),
                    KeyDef("DEL→", DEL_RIGHT, weight = 1.5f, style = KeyDef.SPECIAL),
                ),
                listOf(
                    KeyDef("LOCK", LOCK, weight = 1.75f, style = KeyDef.SPECIAL),
                    KeyDef("A", 8 * 8 + 5), KeyDef("S", 7 * 8 + 4), KeyDef("D", 7 * 8 + 5), KeyDef("F", 6 * 8 + 5), KeyDef("G", 6 * 8 + 4),
                    KeyDef("H", 5 * 8 + 4), KeyDef("J", 5 * 8 + 5), KeyDef("K", 4 * 8 + 5), KeyDef("L", 4 * 8 + 4),
                    KeyDef(";", 3 * 8 + 5, symbol = ":"), KeyDef("#", 2 * 8 + 3, symbol = ">"),
                    KeyDef("RETURN", RETURN, weight = 1.75f, style = KeyDef.SPECIAL),
                ),
                listOf(
                    KeyDef("SHIFT", SHIFT, weight = 1.5f, modifier = true, style = KeyDef.SPECIAL),
                    KeyDef("<", 3 * 8 + 4, symbol = "§"),
                    KeyDef("Z", 8 * 8 + 7), KeyDef("X", 7 * 8 + 7), KeyDef("C", 7 * 8 + 6), KeyDef("V", 6 * 8 + 7), KeyDef("B", 6 * 8 + 6),
                    KeyDef("N", 5 * 8 + 6), KeyDef("M", 4 * 8 + 6), KeyDef(",", 4 * 8 + 7), KeyDef(".", 3 * 8 + 7),
                    KeyDef("/", 3 * 8 + 6, symbol = "?"), KeyDef("½", 2 * 8 + 6, symbol = "@"),
                    KeyDef("SHIFT", SHIFT, weight = 1.5f, modifier = true, style = KeyDef.SPECIAL),
                ),
                listOf(
                    KeyDef("EXTRA", EXTRA, weight = 1.5f, modifier = true, style = KeyDef.SPECIAL),
                    KeyDef("ALT", ALT, weight = 1.25f, modifier = true, style = KeyDef.SPECIAL),
                    KeyDef("[+]", 2 * 8 + 7, style = KeyDef.FUNCTION),
                    KeyDef("SPACE", SPACE, weight = 5f),
                    KeyDef("[-]", 10 * 8 + 3, style = KeyDef.FUNCTION),
                    KeyDef("◀", LEFT, style = KeyDef.FUNCTION), KeyDef("▲", UP, style = KeyDef.FUNCTION),
                    KeyDef("▼", DOWN, style = KeyDef.FUNCTION), KeyDef("▶", RIGHT, style = KeyDef.FUNCTION),
                    KeyDef("ENTER", ENTER, weight = 1.5f, style = KeyDef.FUNCTION),
                ),
            ),
            theme = Themes.AMSTRAD_PCW,
        )
    }
}

/**
 * Camputers Lynx keyboard. Key code = line (0-9) x 8 + bit, the line read at port (line << 8) | 80h.
 */
object LynxLayout {
    const val SHIFT = 0 * 8 + 7
    const val ESC = 0 * 8 + 6
    const val DOWN = 0 * 8 + 5
    const val UP = 0 * 8 + 4
    const val CTRL = 2 * 8 + 6
    const val SPACE = 4 * 8 + 3
    const val RIGHT = 9 * 8 + 5
    const val END = 9 * 8 + 4
    const val RETURN = 9 * 8 + 3
    const val LEFT = 9 * 8 + 2
    const val DELETE = 9 * 8 + 0

    val layout by lazy {
        KeyboardLayout(
            "Camputers Lynx",
            listOf(
                listOf(
                    KeyDef("ESC", ESC, style = KeyDef.SPECIAL), KeyDef("1", 0 * 8 + 0, symbol = "!"), KeyDef("2", 2 * 8 + 0, symbol = "\""),
                    KeyDef("3", 1 * 8 + 0, symbol = "#"), KeyDef("4", 1 * 8 + 1, symbol = "$"), KeyDef("5", 3 * 8 + 0, symbol = "%"),
                    KeyDef("6", 4 * 8 + 0, symbol = "&"), KeyDef("7", 5 * 8 + 0, symbol = "'"), KeyDef("8", 5 * 8 + 1, symbol = "("),
                    KeyDef("9", 6 * 8 + 0, symbol = ")"), KeyDef("0", 7 * 8 + 0), KeyDef("-", 8 * 8 + 0, symbol = "="),
                    KeyDef("DEL", DELETE, weight = 1.5f, style = KeyDef.SPECIAL),
                ),
                listOf(
                    KeyDef("CTRL", CTRL, weight = 1.5f, modifier = true, style = KeyDef.SPECIAL),
                    KeyDef("Q", 2 * 8 + 1, keyword = "REM"), KeyDef("W", 2 * 8 + 2, keyword = "WHILE"), KeyDef("E", 1 * 8 + 2, keyword = "DATA"),
                    KeyDef("R", 3 * 8 + 1, keyword = "REPEAT"), KeyDef("T", 3 * 8 + 2, keyword = "TRACE"), KeyDef("Y", 4 * 8 + 1, keyword = "RUN"),
                    KeyDef("U", 5 * 8 + 2, keyword = "UNTIL"), KeyDef("I", 6 * 8 + 1, keyword = "INPUT"), KeyDef("O", 6 * 8 + 2, keyword = "ENDPROC"),
                    KeyDef("P", 7 * 8 + 1, keyword = "PROC"), KeyDef("@", 8 * 8 + 1, symbol = "\\"), KeyDef("[", 8 * 8 + 2, symbol = "^"),
                ),
                listOf(
                    KeyDef("A", 2 * 8 + 5, keyword = "AUTO"), KeyDef("S", 2 * 8 + 4, keyword = "STOP"), KeyDef("D", 1 * 8 + 4, keyword = "DEL"),
                    KeyDef("F", 3 * 8 + 5, keyword = "DEFPROC"), KeyDef("G", 3 * 8 + 4, keyword = "GOTO"), KeyDef("H", 4 * 8 + 2, keyword = "GOSUB"),
                    KeyDef("J", 5 * 8 + 5, keyword = "LABEL"), KeyDef("K", 6 * 8 + 5, keyword = "MON"), KeyDef("L", 7 * 8 + 2, keyword = "LIST"),
                    KeyDef(";", 7 * 8 + 5, symbol = "+"), KeyDef(":", 8 * 8 + 5, symbol = "*"), KeyDef("]", 9 * 8 + 1),
                    KeyDef("RETURN", RETURN, weight = 1.75f, style = KeyDef.SPECIAL),
                ),
                listOf(
                    KeyDef("SHIFT", SHIFT, weight = 1.75f, modifier = true, style = KeyDef.SPECIAL),
                    KeyDef("Z", 2 * 8 + 3, keyword = "RESTORE"), KeyDef("X", 1 * 8 + 3, keyword = "WEND"), KeyDef("C", 1 * 8 + 5, keyword = "CONT"),
                    KeyDef("V", 3 * 8 + 3, keyword = "VERIFY"), KeyDef("B", 4 * 8 + 5, keyword = "BEEP"), KeyDef("N", 4 * 8 + 4, keyword = "NEXT"),
                    KeyDef("M", 5 * 8 + 3, keyword = "RETURN"), KeyDef(",", 6 * 8 + 3, symbol = "<"), KeyDef(".", 7 * 8 + 3, symbol = ">"),
                    KeyDef("/", 8 * 8 + 3, symbol = "?"),
                    KeyDef("SHIFT", SHIFT, weight = 1.75f, modifier = true, style = KeyDef.SPECIAL),
                ),
                listOf(
                    KeyDef("SPACE", SPACE, weight = 6f),
                    KeyDef("◀", LEFT, style = KeyDef.FUNCTION), KeyDef("▲", UP, style = KeyDef.FUNCTION),
                    KeyDef("▼", DOWN, style = KeyDef.FUNCTION), KeyDef("▶", RIGHT, style = KeyDef.FUNCTION),
                    KeyDef("END", END, style = KeyDef.FUNCTION),
                ),
            ),
            theme = Themes.CAMPUTERS_LYNX,
        )
    }
}

/**
 * Grundy NewBrain keyboard. Key code = row (Y0-Y15) x 4 + bit, as the COP420 scans it.
 */
object NewBrainLayout {
    const val STOP = 0 * 4 + 1
    const val DOWN = 1 * 4 + 0
    const val RIGHT = 1 * 4 + 1
    const val LEFT = 1 * 4 + 2
    const val UP = 1 * 4 + 3
    const val VIDEO = 8 * 4 + 1
    const val INSERT = 12 * 4 + 3
    const val NEWLINE = 13 * 4 + 1
    const val SPACE = 14 * 4 + 2
    const val HOME = 14 * 4 + 3
    const val SHIFT = 15 * 4 + 0
    const val GRAPHICS = 15 * 4 + 1
    const val REPEAT = 15 * 4 + 2
    const val CONTROL = 15 * 4 + 3

    val layout by lazy {
        KeyboardLayout(
            "Grundy NewBrain",
            listOf(
                listOf(
                    KeyDef("STOP", STOP, style = KeyDef.SPECIAL), KeyDef("1", 8 * 4 + 2, symbol = "!"), KeyDef("2", 7 * 4 + 2, symbol = "\""),
                    KeyDef("3", 6 * 4 + 2, symbol = "#"), KeyDef("4", 5 * 4 + 2, symbol = "$"), KeyDef("5", 4 * 4 + 2, symbol = "%"),
                    KeyDef("6", 3 * 4 + 2, symbol = "&"), KeyDef("7", 2 * 4 + 2, symbol = "'"), KeyDef("8", 2 * 4 + 1),
                    KeyDef("9", 3 * 4 + 1), KeyDef("0", 4 * 4 + 1), KeyDef("(", 5 * 4 + 1, symbol = "["),
                    KeyDef(")", 6 * 4 + 1, symbol = "]"), KeyDef("*", 7 * 4 + 1, symbol = "£"),
                ),
                listOf(
                    KeyDef("Q", 13 * 4 + 2), KeyDef("W", 12 * 4 + 2), KeyDef("E", 11 * 4 + 2), KeyDef("R", 10 * 4 + 2), KeyDef("T", 9 * 4 + 2),
                    KeyDef("Y", 4 * 4 + 0), KeyDef("U", 2 * 4 + 0), KeyDef("I", 3 * 4 + 0), KeyDef("O", 5 * 4 + 0), KeyDef("P", 9 * 4 + 1),
                    KeyDef("=", 10 * 4 + 1, symbol = "@"), KeyDef("-", 11 * 4 + 1, symbol = "\\"), KeyDef("+", 12 * 4 + 1, symbol = "^"),
                    KeyDef("INS", INSERT, style = KeyDef.SPECIAL),
                ),
                listOf(
                    KeyDef("A", 13 * 4 + 0), KeyDef("S", 12 * 4 + 0), KeyDef("D", 11 * 4 + 0), KeyDef("F", 10 * 4 + 0), KeyDef("G", 9 * 4 + 0),
                    KeyDef("H", 8 * 4 + 0), KeyDef("J", 2 * 4 + 3), KeyDef("K", 13 * 4 + 3), KeyDef("L", 6 * 4 + 0),
                    KeyDef(";", 7 * 4 + 0, symbol = ":"), KeyDef("NEW\nLINE", NEWLINE, weight = 1.75f, style = KeyDef.SPECIAL),
                ),
                listOf(
                    KeyDef("SHIFT", SHIFT, weight = 1.5f, modifier = true, style = KeyDef.SPECIAL),
                    KeyDef("Z", 11 * 4 + 3), KeyDef("X", 10 * 4 + 3), KeyDef("C", 9 * 4 + 3), KeyDef("V", 8 * 4 + 3), KeyDef("B", 7 * 4 + 3),
                    KeyDef("N", 3 * 4 + 3), KeyDef("M", 4 * 4 + 3), KeyDef(",", 5 * 4 + 3, symbol = "<"), KeyDef(".", 6 * 4 + 3, symbol = ">"),
                    KeyDef("/", 14 * 4 + 0, symbol = "?"),
                    KeyDef("SHIFT", SHIFT, weight = 1.5f, modifier = true, style = KeyDef.SPECIAL),
                ),
                listOf(
                    KeyDef("CTRL", CONTROL, weight = 1.25f, modifier = true, style = KeyDef.SPECIAL),
                    KeyDef("GRAPH", GRAPHICS, weight = 1.25f, modifier = true, style = KeyDef.SPECIAL),
                    KeyDef("RPT", REPEAT, style = KeyDef.SPECIAL),
                    KeyDef("SPACE", SPACE, weight = 4f),
                    KeyDef("HOME", HOME, style = KeyDef.FUNCTION), KeyDef("VIDEO", VIDEO, style = KeyDef.FUNCTION),
                    KeyDef("◀", LEFT, style = KeyDef.FUNCTION), KeyDef("▲", UP, style = KeyDef.FUNCTION),
                    KeyDef("▼", DOWN, style = KeyDef.FUNCTION), KeyDef("▶", RIGHT, style = KeyDef.FUNCTION),
                ),
            ),
            theme = Themes.GRUNDY_NEWBRAIN,
        )
    }
}

/**
 * Commodore 64 keyboard. Key code = column * 8 + row of the 8 x 8 matrix
 * (column = CIA1 port A bit, row = port B bit). RESTORE (64) is wired to NMI.
 */
object C64Layout {
    const val RETURN = 1
    const val SPACE = 60
    const val LSHIFT = 15
    const val RSHIFT = 52
    const val CTRL = 58
    const val COMMODORE = 61

    val layout = KeyboardLayout(
        "Commodore 64",
        listOf(
            listOf(
                KeyDef("←", 57), KeyDef("1", 56, "BLK", "!"), KeyDef("2", 59, "WHT", "\""),
                KeyDef("3", 8, "RED", "#"), KeyDef("4", 11, "CYN", "$"), KeyDef("5", 16, "PUR", "%"),
                KeyDef("6", 19, "GRN", "&"), KeyDef("7", 24, "BLU", "'"), KeyDef("8", 27, "YEL", "("),
                KeyDef("9", 32, "RVS ON", ")"), KeyDef("0", 35, "RVS OFF"), KeyDef("+", 40), KeyDef("-", 43),
                KeyDef("£", 48), KeyDef("CLR\nHOME", 51), KeyDef("INST\nDEL", 0),
            ),
            listOf(
                KeyDef("CTRL", CTRL, weight = 1.5f, modifier = true),
                KeyDef("Q", 62), KeyDef("W", 9), KeyDef("E", 14), KeyDef("R", 17), KeyDef("T", 22),
                KeyDef("Y", 25), KeyDef("U", 30), KeyDef("I", 33), KeyDef("O", 38), KeyDef("P", 41),
                KeyDef("@", 46), KeyDef("*", 49), KeyDef("↑", 54),
                KeyDef("RESTORE", 64, weight = 1.5f),
            ),
            listOf(
                KeyDef("RUN\nSTOP", 63, weight = 1.5f),
                KeyDef("A", 10), KeyDef("S", 13), KeyDef("D", 18), KeyDef("F", 21), KeyDef("G", 26),
                KeyDef("H", 29), KeyDef("J", 34), KeyDef("K", 37), KeyDef("L", 42),
                KeyDef(":", 45, symbol = "["), KeyDef(";", 50, symbol = "]"), KeyDef("=", 53),
                KeyDef("RETURN", RETURN, weight = 2.5f),
            ),
            listOf(
                KeyDef("C=", COMMODORE, weight = 1f, modifier = true),
                KeyDef("SHIFT", LSHIFT, weight = 1.5f, modifier = true),
                KeyDef("Z", 12), KeyDef("X", 23), KeyDef("C", 20), KeyDef("V", 31), KeyDef("B", 28),
                KeyDef("N", 39), KeyDef("M", 36),
                KeyDef(",", 47, symbol = "<"), KeyDef(".", 44, symbol = ">"), KeyDef("/", 55, symbol = "?"),
                KeyDef("SHIFT", RSHIFT, weight = 1.5f, modifier = true),
                KeyDef("▼", 7), KeyDef("▶", 2),
            ),
            listOf(
                KeyDef("F1", 4, style = KeyDef.FUNCTION), KeyDef("F3", 5, style = KeyDef.FUNCTION), KeyDef("F5", 6, style = KeyDef.FUNCTION), KeyDef("F7", 3, style = KeyDef.FUNCTION),
                KeyDef("SPACE", SPACE, weight = 8f),
                KeyDef("▲", 7, shift = LSHIFT), KeyDef("◀", 2, shift = LSHIFT),
                KeyDef("F2", 4, shift = LSHIFT, style = KeyDef.FUNCTION), KeyDef("F4", 5, shift = LSHIFT, style = KeyDef.FUNCTION),
            ),
        ),
        theme = Themes.C64,
    )
}

/** Commodore 128: the C64 keys plus the top row (keypad lines K0-K2 from 72) and a keypad row. */
object C128Layout {
    const val KEY_4080 = 96
    const val CAPS = 97
    private fun t(label: String, code: Int, w: Float = 1f) = KeyDef(label, code, weight = w, style = KeyDef.FUNCTION)
    private fun kp(label: String, code: Int) = KeyDef(label, code, style = KeyDef.SPECIAL)
    val layout = KeyboardLayout(
        "Commodore 128",
        listOf(
            listOf(t("ESC", 80), t("TAB", 75), t("ALT", 88), t("CAPS\nLOCK", CAPS), KeyDef.gap(0.5f), t("HELP", 72), t("LINE\nFEED", 83),
                t("40/80", KEY_4080), t("NO\nSCROLL", 95), KeyDef.gap(0.5f), t("↑", 91), t("↓", 92), t("←", 93), t("→", 94), KeyDef.gap(3f)),
            listOf(kp("7", 78), kp("8", 73), kp("9", 86), kp("4", 77), kp("5", 74), kp("6", 85), kp("1", 79), kp("2", 76),
                kp("3", 87), kp("0", 89), kp(".", 90), kp("+", 81), kp("−", 82), KeyDef.gap(1f), KeyDef("ENTER", 84, weight = 2f, style = KeyDef.SPECIAL)),
        ) + C64Layout.layout.rows,
        Themes.C128,
    )
}

/** VIC-20 keyboard: the same layout as the C64's. Codes = VIA2 PB column * 8 + PA row. */
object Vic20Layout {
    const val RETURN = 57
    const val SPACE = 4
    const val LSHIFT = 11
    const val RSHIFT = 52
    const val CTRL = 2
    const val COMMODORE = 5
    const val STOP = 3
    const val DEL = 56

    val layout = KeyboardLayout(
        "VIC-20",
        listOf(
            listOf(
                KeyDef("←", 1), KeyDef("1", 0, "BLK", "!"), KeyDef("2", 7, "WHT", "\""),
                KeyDef("3", 8, "RED", "#"), KeyDef("4", 15, "CYN", "$"), KeyDef("5", 16, "PUR", "%"),
                KeyDef("6", 23, "GRN", "&"), KeyDef("7", 24, "BLU", "'"), KeyDef("8", 31, "YEL", "("),
                KeyDef("9", 32, "RVS ON", ")"), KeyDef("0", 39, "RVS OFF"), KeyDef("+", 40), KeyDef("-", 47),
                KeyDef("£", 48), KeyDef("CLR\nHOME", 55), KeyDef("INST\nDEL", DEL),
            ),
            listOf(
                KeyDef("CTRL", CTRL, weight = 1.5f, modifier = true),
                KeyDef("Q", 6), KeyDef("W", 9), KeyDef("E", 14), KeyDef("R", 17), KeyDef("T", 22),
                KeyDef("Y", 25), KeyDef("U", 30), KeyDef("I", 33), KeyDef("O", 38), KeyDef("P", 41),
                KeyDef("@", 46), KeyDef("*", 49), KeyDef("↑", 54),
                KeyDef("RESTORE", 64, weight = 1.5f),
            ),
            listOf(
                KeyDef("RUN\nSTOP", STOP, weight = 1.5f),
                KeyDef("A", 10), KeyDef("S", 13), KeyDef("D", 18), KeyDef("F", 21), KeyDef("G", 26),
                KeyDef("H", 29), KeyDef("J", 34), KeyDef("K", 37), KeyDef("L", 42),
                KeyDef(":", 45, symbol = "["), KeyDef(";", 50, symbol = "]"), KeyDef("=", 53),
                KeyDef("RETURN", RETURN, weight = 2.5f),
            ),
            listOf(
                KeyDef("C=", COMMODORE, weight = 1f, modifier = true),
                KeyDef("SHIFT", LSHIFT, weight = 1.5f, modifier = true),
                KeyDef("Z", 12), KeyDef("X", 19), KeyDef("C", 20), KeyDef("V", 27), KeyDef("B", 28),
                KeyDef("N", 35), KeyDef("M", 36),
                KeyDef(",", 43, symbol = "<"), KeyDef(".", 44, symbol = ">"), KeyDef("/", 51, symbol = "?"),
                KeyDef("SHIFT", RSHIFT, weight = 1.5f, modifier = true),
                KeyDef("▼", 59), KeyDef("▶", 58),
            ),
            listOf(
                KeyDef("F1", 60, style = KeyDef.FUNCTION), KeyDef("F3", 61, style = KeyDef.FUNCTION), KeyDef("F5", 62, style = KeyDef.FUNCTION), KeyDef("F7", 63, style = KeyDef.FUNCTION),
                KeyDef("SPACE", SPACE, weight = 8f),
                KeyDef("▲", 59, shift = LSHIFT), KeyDef("◀", 58, shift = LSHIFT),
                KeyDef("F2", 60, shift = LSHIFT, style = KeyDef.FUNCTION), KeyDef("F4", 61, shift = LSHIFT, style = KeyDef.FUNCTION),
            ),
        ),
        theme = Themes.VIC20,
    )
}

/**
 * BBC Micro Model B keyboard. Key code = the BBC's own key number:
 * row * 16 + column of its 8 x 10 matrix; BREAK (0x80) resets the processor.
 */
object BbcLayout {
    const val SHIFT = 0x00
    const val CTRL = 0x01
    const val RETURN = 0x49
    const val SPACE = 0x62
    const val ESCAPE = 0x70
    const val DELETE = 0x59
    const val BREAK = 0x80

    private fun f(n: Int, code: Int) = KeyDef("f$n", code, style = KeyDef.FUNCTION)

    private fun ctl(label: String, code: Int, weight: Float = 1f, modifier: Boolean = false) =
        KeyDef(label, code, weight = weight, modifier = modifier, style = KeyDef.SPECIAL)

    // Big-key layout for small screens: SHIFT LOCK and COPY sit either side of
    // the space bar, the other grey keys and RETURN are narrower, the cursor
    // keys are on the top row between f9 and BREAK and the lights are above
    // the keys at the top right.
    val layout = KeyboardLayout(
        "BBC Micro",
        listOf(
            listOf(
                fn(0, 0x20), fn(1, 0x71), fn(2, 0x72), fn(3, 0x73), fn(4, 0x14), fn(5, 0x74), fn(6, 0x75), fn(7, 0x16),
                fn(8, 0x76), fn(9, 0x77),
                ctl("←", 0x19, 0.96f), ctl("→", 0x79, 0.96f), ctl("↑", 0x39, 0.96f), ctl("↓", 0x29, 0.96f),
                ctl("BREAK", BREAK, 0.96f), KeyDef.gap(0.1f),
            ),
            listOf(
                ctl("ESCAPE", ESCAPE), KeyDef("1", 0x30, symbol = "!"), KeyDef("2", 0x31, symbol = "\""),
                KeyDef("3", 0x11, symbol = "#"), KeyDef("4", 0x12, symbol = "$"), KeyDef("5", 0x13, symbol = "%"),
                KeyDef("6", 0x34, symbol = "&"), KeyDef("7", 0x24, symbol = "'"), KeyDef("8", 0x15, symbol = "("),
                KeyDef("9", 0x26, symbol = ")"), KeyDef("0", 0x27), KeyDef("-", 0x17, symbol = "="),
                KeyDef("^", 0x18, symbol = "~"), KeyDef("\\", 0x78, symbol = "|"), KeyDef.gap(0.5f),
            ),
            listOf(
                ctl("TAB", 0x60, 1.25f),
                KeyDef("Q", 0x10), KeyDef("W", 0x21), KeyDef("E", 0x22), KeyDef("R", 0x33), KeyDef("T", 0x23),
                KeyDef("Y", 0x44), KeyDef("U", 0x35), KeyDef("I", 0x25), KeyDef("O", 0x36), KeyDef("P", 0x37),
                KeyDef("@", 0x47), KeyDef("[", 0x38, symbol = "{"), KeyDef("_", 0x28, symbol = "£"),
                KeyDef.gap(0.25f),
            ),
            listOf(
                ctl("CAPS\nLOCK", 0x40, 0.75f), ctl("CTRL", CTRL, 0.75f, modifier = true),
                KeyDef("A", 0x41), KeyDef("S", 0x51), KeyDef("D", 0x32), KeyDef("F", 0x43), KeyDef("G", 0x53),
                KeyDef("H", 0x54), KeyDef("J", 0x45), KeyDef("K", 0x46), KeyDef("L", 0x56),
                KeyDef(";", 0x57, symbol = "+"), KeyDef(":", 0x48, symbol = "*"), KeyDef("]", 0x58, symbol = "}"),
                KeyDef("RETURN", RETURN, weight = 1f),
            ),
            listOf(
                ctl("SHIFT", SHIFT, 1.75f, modifier = true),
                KeyDef("Z", 0x61), KeyDef("X", 0x42), KeyDef("C", 0x52), KeyDef("V", 0x63), KeyDef("B", 0x64),
                KeyDef("N", 0x55), KeyDef("M", 0x65),
                KeyDef(",", 0x66, symbol = "<"), KeyDef(".", 0x67, symbol = ">"), KeyDef("/", 0x68, symbol = "?"),
                ctl("SHIFT", SHIFT, 1.5f, modifier = true), ctl("DELETE", DELETE, 1.25f),
            ),
            listOf(
                KeyDef.gap(2.5f), ctl("SHIFT\nLOCK", 0x50, 1.25f),
                KeyDef("", SPACE, weight = 7f),
                ctl("COPY", 0x69, 1.25f), KeyDef.gap(2.5f),
            ),
        ),
        theme = Themes.BBC,
    )

    private fun fn(n: Int, code: Int) = KeyDef("f$n", code, weight = 0.96f, style = KeyDef.FUNCTION)

    // The real keyboard's layout (the alternative keyboard).
    // Laid out like the real keyboard: every row is 17 units wide, with the
    // red function keys set apart above the main block and a centred space bar.
    // The Master 128: the same main keyboard with the numeric keypad on the right.
    private fun kp(label: String, code: Int, w: Float = 1f) = KeyDef(label, code, weight = w)
    val master: KeyboardLayout by lazy {
        val g = KeyDef.gap(0.4f)
        val pad = listOf(
            listOf(KeyDef.gap(4.4f)),
            listOf(g, kp("+", 0x3A), kp("-", 0x3B), kp("/", 0x4A), kp("*", 0x5B)),
            listOf(g, kp("7", 0x1B), kp("8", 0x2A), kp("9", 0x2B), kp("#", 0x5A)),
            listOf(g, kp("4", 0x7A), kp("5", 0x7B), kp("6", 0x1A), ctl("DEL", 0x4B)),
            listOf(g, kp("1", 0x6B), kp("2", 0x7C), kp("3", 0x6C), kp(",", 0x5C)),
            listOf(g, kp("0", 0x6A), kp(".", 0x4C), ctl("RETURN", 0x3C, 2f)),
        )
        KeyboardLayout("BBC Master 128", classic.rows.mapIndexed { i, r -> r + pad[i] }, theme = Themes.BBC_MASTER)
    }

    val classic = KeyboardLayout(
        "BBC Micro",
        listOf(
            listOf(
                KeyDef.gap(1.6f),
                f(0, 0x20), f(1, 0x71), f(2, 0x72), f(3, 0x73), f(4, 0x14), f(5, 0x74), f(6, 0x75), f(7, 0x16),
                f(8, 0x76), f(9, 0x77), ctl("BREAK", BREAK), KeyDef.gap(4.4f),
            ),
            listOf(
                ctl("ESCAPE", ESCAPE), KeyDef("1", 0x30, symbol = "!"), KeyDef("2", 0x31, symbol = "\""),
                KeyDef("3", 0x11, symbol = "#"), KeyDef("4", 0x12, symbol = "$"), KeyDef("5", 0x13, symbol = "%"),
                KeyDef("6", 0x34, symbol = "&"), KeyDef("7", 0x24, symbol = "'"), KeyDef("8", 0x15, symbol = "("),
                KeyDef("9", 0x26, symbol = ")"), KeyDef("0", 0x27), KeyDef("-", 0x17, symbol = "="),
                KeyDef("^", 0x18, symbol = "~"), KeyDef("\\", 0x78, symbol = "|"),
                ctl("←", 0x19), ctl("→", 0x79), KeyDef.gap(1f),
            ),
            listOf(
                ctl("TAB", 0x60, 1.5f),
                KeyDef("Q", 0x10), KeyDef("W", 0x21), KeyDef("E", 0x22), KeyDef("R", 0x33), KeyDef("T", 0x23),
                KeyDef("Y", 0x44), KeyDef("U", 0x35), KeyDef("I", 0x25), KeyDef("O", 0x36), KeyDef("P", 0x37),
                KeyDef("@", 0x47), KeyDef("[", 0x38, symbol = "{"), KeyDef("_", 0x28, symbol = "£"),
                ctl("↑", 0x39), ctl("↓", 0x29), KeyDef.gap(0.5f),
            ),
            listOf(
                ctl("CAPS\nLOCK", 0x40, 1.25f), ctl("CTRL", CTRL, 1.25f, modifier = true),
                KeyDef("A", 0x41), KeyDef("S", 0x51), KeyDef("D", 0x32), KeyDef("F", 0x43), KeyDef("G", 0x53),
                KeyDef("H", 0x54), KeyDef("J", 0x45), KeyDef("K", 0x46), KeyDef("L", 0x56),
                KeyDef(";", 0x57, symbol = "+"), KeyDef(":", 0x48, symbol = "*"), KeyDef("]", 0x58, symbol = "}"),
                KeyDef("RETURN", RETURN, weight = 2.5f),
            ),
            listOf(
                ctl("SHIFT\nLOCK", 0x50), ctl("SHIFT", SHIFT, 1.75f, modifier = true),
                KeyDef("Z", 0x61), KeyDef("X", 0x42), KeyDef("C", 0x52), KeyDef("V", 0x63), KeyDef("B", 0x64),
                KeyDef("N", 0x55), KeyDef("M", 0x65),
                KeyDef(",", 0x66, symbol = "<"), KeyDef(".", 0x67, symbol = ">"), KeyDef("/", 0x68, symbol = "?"),
                ctl("SHIFT", SHIFT, 1.75f, modifier = true),
                ctl("DELETE", DELETE, 1.25f), ctl("COPY", 0x69, 1.25f),
            ),
            listOf(
                KeyDef.leds(4f), KeyDef("", SPACE, weight = 8f), KeyDef.gap(5f),
            ),
        ),
        theme = Themes.BBC,
    )
}

/**
 * Apple II keyboards. Key code = the ASCII of the key's unshifted legend;
 * modifiers and RESET have codes from 0x100 (see apple2.h).
 */
object Apple2Layout {
    const val LEFT = 8
    const val DOWN = 10
    const val UP = 11
    const val RETURN = 13
    const val RIGHT = 21
    const val ESC = 27
    const val SPACE = 32
    const val DELETE = 127
    const val CTRL = 0x100
    const val SHIFT = 0x101
    const val CAPS = 0x102
    const val OPEN_APPLE = 0x103
    const val SOLID_APPLE = 0x104
    const val RESET = 0x105
    const val REPT = 0x106

    private fun k(c: Char, symbol: String = "") = KeyDef(c.toString(), c.code, symbol = symbol)
    private fun sp(label: String, code: Int, weight: Float = 1f, modifier: Boolean = false) =
        KeyDef(label, code, weight = weight, modifier = modifier, style = KeyDef.SPECIAL)

    /** Apple //e (and //c). */
    // As on the //e: a tall return at the end of the Q and A rows, the extra key by
    // left shift, the apple keys either side of the space bar, reset off to the right.
    val iie = KeyboardLayout(
        "Apple //e",
        listOf(
            listOf(
                sp("esc", ESC), k('1', "!"), k('2', "@"), k('3', "#"), k('4', "$"), k('5', "%"), k('6', "^"),
                k('7', "&"), k('8', "*"), k('9', "("), k('0', ")"), k('-', "_"), k('=', "+"),
                sp("delete", DELETE, 1.5f), KeyDef.gap(0.25f), KeyDef("reset", RESET, style = KeyDef.FUNCTION),
            ),
            listOf(
                sp("tab", 9, 1.5f), k('Q'), k('W'), k('E'), k('R'), k('T'), k('Y'), k('U'), k('I'), k('O'), k('P'),
                k('[', "{"), k(']', "}"), sp("return", RETURN), KeyDef.gap(1.25f),
            ),
            listOf(
                sp("control", CTRL, 1.5f, modifier = true), k('A'), k('S'), k('D'), k('F'), k('G'), k('H'),
                k('J'), k('K'), k('L'), k(';', ":"), k('\'', "\""), k('`', "~"), sp("", RETURN), KeyDef.gap(1.25f),
            ),
            listOf(
                sp("shift", SHIFT, 1f, modifier = true), k('\\', "|"), k('Z'), k('X'), k('C'), k('V'), k('B'), k('N'), k('M'),
                k(',', "<"), k('.', ">"), k('/', "?"), sp("shift", SHIFT, 2.5f, modifier = true), KeyDef.gap(1.25f),
            ),
            listOf(
                sp("caps\nlock", CAPS, 1.75f), sp("open\napple", OPEN_APPLE, modifier = true),
                KeyDef("", SPACE, weight = 6.75f),
                sp("solid\napple", SOLID_APPLE, modifier = true),
                sp("←", LEFT), sp("→", RIGHT), sp("↓", DOWN), sp("↑", UP), KeyDef.gap(1.25f),
            ),
        ),
        theme = Themes.APPLE2E,
    )

    /** Apple ][ and ][+: upper case only, arrows for editing, REPT. */
    val plus = KeyboardLayout(
        "Apple ][",
        listOf(
            listOf(
                k('1', "!"), k('2', "\""), k('3', "#"), k('4', "$"), k('5', "%"), k('6', "&"), k('7', "'"),
                k('8', "("), k('9', ")"), k('0'), k(':', "*"), k('-', "="),
                KeyDef("RESET", RESET, weight = 1.5f, style = KeyDef.FUNCTION),
            ),
            listOf(
                sp("ESC", ESC), k('Q'), k('W'), k('E'), k('R'), k('T'), k('Y'), k('U'), k('I'), k('O'), k('P', "@"),
                sp("REPT", REPT), sp("RETURN", RETURN, 1.5f),
            ),
            listOf(
                sp("CTRL", CTRL, 1.5f, modifier = true), k('A'), k('S'), k('D'), k('F'), k('G', "BELL"), k('H'),
                k('J'), k('K'), k('L'), k(';', "+"), sp("←", LEFT), sp("→", RIGHT),
            ),
            listOf(
                sp("SHIFT", SHIFT, 1.75f, modifier = true), k('Z'), k('X'), k('C'), k('V'), k('B'), k('N', "^"),
                k('M', "]"), k(',', "<"), k('.', ">"), k('/', "?"), sp("SHIFT", SHIFT, 1.75f, modifier = true),
            ),
            listOf(KeyDef.gap(2.75f), KeyDef("", SPACE, weight = 8f), KeyDef.gap(2.75f)),
        ),
        theme = Themes.APPLE2PLUS,
    )
}
