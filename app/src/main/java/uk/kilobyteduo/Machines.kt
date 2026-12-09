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
    override val roms = listOf("electron-os100.rom", "bbc-basic2.rom", "electron-adfs.rom", "electron-dfs.rom")
    override val models = listOf(ModelInfo(1, "Acorn Electron", "32K; UEF tapes"))
    override val fileTypes = setOf("uef", "ssd", "dsd", "adf", "adl")
    override fun layoutFor(model: Int) = ElectronLayout.layout
    override val joystickTypes = listOf(JoystickType.BBC_ZX_RETURN, JoystickType.BBC_ZX_SPACE, JoystickType.BBC_CURSOR)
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
    // ROMs for the Econet module: DNFS, ANFS 4.25, and Amcom's E-Net clients for the B and Master.
    override val roms = listOf("bbc-os12.rom", "bbc-basic2.rom", "bbc-dfs226.rom", "bbc-teletext.rom",
        "bbcmaster-mos320.rom", "bbcmaster-mos320.cmos", "bbc-adfs130.rom",
        "bbc-dnfs.rom", "bbcmaster-anfs425.rom", "amcom-enet614b.rom", "amcom-enet623m.rom")
    override val models = listOf(
        ModelInfo(1, "BBC Micro Model B", "32K with disc drive; SSD, DSD and UEF files"),
        ModelInfo(128, "BBC Master 128", "MOS 3.20, BASIC IV, shadow screen, 1770 DFS and ADFS"),
    )
    override val fileTypes = setOf("ssd", "dsd", "uef")
    private val masterCompact by lazy { BbcLayout.layout.rebranded(Themes.BBC_MASTER, "BBC Master 128") }
    override fun layoutFor(model: Int) = if (model == 128) masterCompact else BbcLayout.layout
    override fun classicLayoutFor(model: Int) = if (model == 128) BbcLayout.master else BbcLayout.classic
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
     * that are only interesting with their original, commercial software).
     */
    private val hidden: Set<String> = BuildConfig.HIDDEN_MACHINES.split(',').map { it.trim() }.filter { it.isNotEmpty() }.toSet()
    fun isAvailable(p: MachineProfile) = p.family !in hidden

    val all: List<MachineProfile> get() = everything.filter(::isAvailable)
    private val everything: List<MachineProfile> = listOf(SpectrumProfile, CpcProfile, C64Profile, Vic20Profile, BbcProfile, Apple2Profile, Zx81Profile, AtariProfile, ElectronProfile, OricProfile, DragonProfile, CocoProfile, Trs80Profile, PcProfile, AtariStProfile, MacProfile, AmigaProfile, MsxProfile, AtomProfile, Plus4Profile, C128Profile, Victor9kProfile, Max80Profile, ApricotProfile, PlexusProfile, ArchimedesProfile, Apple2gsProfile, LisaProfile, Ti99Profile, PetProfile, RainbowProfile, QlProfile, Pc486Profile)

    fun forFamily(family: String): MachineProfile = all.firstOrNull { it.family == family } ?: SpectrumProfile

    /** A manufacturer and its computers, for the Computer menu. */
    class Maker(val name: String, val lineup: String, val machines: List<Pair<MachineProfile, ModelInfo>>)

    private fun makerOf(p: MachineProfile, model: Int): String = when (p) {
        BbcProfile, ElectronProfile, AtomProfile, ArchimedesProfile -> "Acorn"
        CpcProfile -> "Amstrad"
        Apple2Profile, MacProfile, Apple2gsProfile, LisaProfile -> "Apple"
        AtariProfile, AtariStProfile -> "Atari"
        C64Profile, Vic20Profile, AmigaProfile, Plus4Profile, C128Profile, PetProfile -> "Commodore"
        DragonProfile -> "Dragon Data"
        PcProfile -> if (model == 2) "Tandy" else "IBM"
        Pc486Profile -> "PC compatible"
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
        else -> "Tandy"                                  // TRS-80, CoCo
    }

    private val LINEUPS = mapOf(
        "Acorn" to "Archimedes A3000, Atom, BBC Micro, BBC Master, Electron",
        "ACT" to "Apricot PC / Xi",
        "Amstrad" to "CPC 464, CPC 6128",
        "Apple" to "Apple II family, IIGS, Lisa, Macintosh",
        "Atari" to "800XL, ST",
        "Commodore" to "64, 128, VIC-20, 16, Plus/4, Amiga, PET / CBM",
        "DEC" to "Rainbow 100",
        "Dragon Data" to "Dragon 32, Dragon 64",
        "IBM" to "PC/XT",
        "Lobo" to "MAX-80",
        "MSX" to "MSX1, MSX2 (the shared standard)",
        "Oric" to "Atmos, Oric-1",
        "PC compatible" to "486 PC (SVGA, Sound Blaster 16, CD-ROM)",
        "Plexus" to "P/20",
        "Pentagon" to "Pentagon 128 (Spectrum clone with TR-DOS)",
        "Sinclair" to "ZX Spectrum 16K, 48K, 128K, +2, +2A, +3, ZX81, QL",
        "Victor" to "Victor 9000 (ACT Sirius 1)",
        "Tandy" to "TRS-80, Color Computer 2, Tandy 1000",
        "Texas Instruments" to "TI-99/4A, TI-99/4",
    )

    // Within a maker: families in this order, then each family's own model order.
    private val ORDER = listOf(ArchimedesProfile, AtomProfile, BbcProfile, ElectronProfile, CpcProfile, Apple2Profile, Apple2gsProfile, LisaProfile, MacProfile, AtariProfile, AtariStProfile,
        C64Profile, C128Profile, Vic20Profile, Plus4Profile, PetProfile, AmigaProfile, DragonProfile, PcProfile, Pc486Profile, MsxProfile, OricProfile, SpectrumProfile, Zx81Profile, QlProfile,
        Trs80Profile, CocoProfile, Ti99Profile, RainbowProfile, Victor9kProfile, Max80Profile, ApricotProfile, PlexusProfile, ArchimedesProfile)

    /** Every computer grouped by manufacturer, alphabetically. */
    val makers: List<Maker> by lazy {
        ORDER.filter(::isAvailable).flatMap { p -> p.models.map { p to it } }
            .groupBy { makerOf(it.first, it.second.id) }
            .toSortedMap()
            .map { (name, list) -> Maker(name, (LINEUPS[name] ?: "").let { if (isAvailable(LisaProfile)) it else it.replace(", Lisa", "") }, list) }
    }

    /** Which computer a file is for. .SNA is used by both, so look inside. */
    /**
     * Which computer a file is for. Several formats are shared, so look
     * inside; `hint` (the computer chosen in the browser, or running) decides
     * what the file itself can't.
     */
    fun forFile(ext: String, data: ByteArray, hint: MachineProfile? = null): MachineProfile? =
        forFileAny(ext, data, hint)?.takeIf(::isAvailable)

    private fun forFileAny(ext: String, data: ByteArray, hint: MachineProfile?): MachineProfile? {
        val cbm = if (hint === Vic20Profile || hint === Plus4Profile || hint === C128Profile || hint === PetProfile) hint else C64Profile
        return when (ext) {
            "sna" -> if (data.size >= 8 && String(data, 0, 8, Charsets.ISO_8859_1) == "MV - SNA") CpcProfile else SpectrumProfile
            // .DSK: Amstrad images have a header; Apple ones are plain 140K sector dumps.
            "rpk" -> Ti99Profile
            "vdk" -> DragonProfile
            "jv1", "jv3" -> Trs80Profile
            "dsk" -> if (hint === MsxProfile || hint === AtomProfile || hint === ApricotProfile || hint === Ti99Profile || hint === DragonProfile || hint === CocoProfile || hint === Trs80Profile || hint === OricProfile) hint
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
            "ssd", "dsd" -> if (hint === ElectronProfile) ElectronProfile else BbcProfile
            "adf" -> if (hint === ElectronProfile) ElectronProfile
                else if (hint === ArchimedesProfile || (hint !== AmigaProfile && ArchimedesProfile.isArchimedesDisk(data.size))) ArchimedesProfile
                else AmigaProfile
            "adl" -> if (hint === ElectronProfile) ElectronProfile else ArchimedesProfile
            "tap" -> when {
                hint === AtomProfile -> AtomProfile
                // Oric tapes start with sync bytes (0x16); Spectrum ones with a block length.
                data.isNotEmpty() && data[0] == 0x16.toByte() &&
                    !(data.size >= 12 && String(data, 0, 12, Charsets.ISO_8859_1) == "C64-TAPE-RAW") -> OricProfile
                data.size < 12 || String(data, 0, 12, Charsets.ISO_8859_1) != "C64-TAPE-RAW" -> SpectrumProfile
                hint === PetProfile -> PetProfile
                data[13].toInt() == 1 -> Vic20Profile              // TAP platform byte
                data[13].toInt() == 3 -> PetProfile
                else -> cbm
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
            "td0" -> RainbowProfile
            "iso", "cue" -> Pc486Profile
            "img", "ima", "vfd", "flp", "hdd", "vhd", "hdf" -> if (hint === Pc486Profile) Pc486Profile else forFileRest(ext, data, hint)
            else -> forFileRest(ext, data, hint)
        }
    }

    private fun forFileRest(ext: String, data: ByteArray, hint: MachineProfile?): MachineProfile? {
        val cbm = if (hint === Vic20Profile || hint === Plus4Profile || hint === C128Profile || hint === PetProfile) hint else C64Profile
        return when (ext) {
            "img", "ima" -> if (ext == "img" && hint === RainbowProfile) RainbowProfile
                else if (ext == "img" && (hint === PlexusProfile || PlexusProfile.isPlexusDisk(data))) PlexusProfile
                else if ((hint === Victor9kProfile || hint === ApricotProfile) && ext == "img") hint
                else if (hint === MacProfile || isMacDisk(data) || MacProfile.isHardDisk(ext, data, data.size.toLong())) MacProfile else PcProfile
            "hda" -> MacProfile
            "hd" -> AtariStProfile
            "image", "dc42", "dc4", "diskcopy", "dc" -> if (hint === LisaProfile || (hint !== MacProfile && LisaProfile.isLisaDisk(data))) LisaProfile else MacProfile
            "hdd" -> if (hint === Victor9kProfile || hint === ApricotProfile) hint else PcProfile
            "hdf" -> if (hint === AmigaProfile || (hint !== ArchimedesProfile && hint !== PcProfile && AmigaProfile.isAmigaHardFile(data))) AmigaProfile
                else if (hint === ArchimedesProfile || (hint !== PcProfile && ArchimedesProfile.isArchimedesHardDisc(data))) ArchimedesProfile
                else PcProfile
            "imd" -> if (hint === RainbowProfile) RainbowProfile else Max80Profile
            "dmk" -> Max80Profile
            // Atari tapes have a "FUJI" header; Dragon ones are the raw tape bytes. Dragon and
            // CoCo tapes look the same, so only the browser's tab picks the CoCo.
            "cas" -> if (hint === MsxProfile || (data.size >= 4 && data[0] == 0x1F.toByte() && data[1] == 0xA6.toByte() &&
                    data[2] == 0xDE.toByte() && data[3] == 0xBA.toByte())) MsxProfile
                else if (hint === DragonProfile || hint === CocoProfile || hint === AtariProfile || hint === Trs80Profile) hint
                else if (data.size >= 4 && String(data, 0, 4, Charsets.ISO_8859_1) == "FUJI") AtariProfile
                else if (isTrs80Tape(data)) Trs80Profile else DragonProfile
            // MSX cartridges start "AB" (bigger MegaROMs may not, so the browser tab can decide).
            "rom" -> if (hint === DragonProfile || hint === CocoProfile || hint === MsxProfile) hint
                else if (data.size >= 2 && data[0] == 'A'.code.toByte() && data[1] == 'B'.code.toByte()) MsxProfile
                else AtariProfile
            "ccc" -> if (hint === CocoProfile) CocoProfile else DragonProfile
            // UEF tapes are for the BBC Micro or the Electron: the browser's tab decides,
            // else the tape's own "target machine" chunk.
            "uef" -> if (hint === ElectronProfile || hint === BbcProfile || hint === AtomProfile) hint
                else when (uefTarget(data)) { 1 -> ElectronProfile; 4 -> AtomProfile; else -> BbcProfile }
            // C64 .CRTs have a header; VIC-20 "crt" files are often plain ROM dumps.
            "crt" -> if (data.size >= 16 && String(data, 0, 13, Charsets.ISO_8859_1) == "C64 CARTRIDGE") C64Profile else Vic20Profile
            "bin" -> if (hint === Ti99Profile) Ti99Profile else all.firstOrNull { ext in it.fileTypes }
            else -> all.firstOrNull { ext in it.fileTypes }
        }
    }

    /** Oric disks are MFM_DISK (raw tracks) or the older ORICDISK sector dumps. */
    private fun isOricDisk(d: ByteArray) = d.size >= 256 &&
        (String(d, 0, 8, Charsets.ISO_8859_1) == "MFM_DISK" || String(d, 0, 8, Charsets.ISO_8859_1) == "ORICDISK")

    private fun isCpcDsk(d: ByteArray) = d.size >= 0x200 &&
        (String(d, 0, 8, Charsets.ISO_8859_1) == "MV - CPC" || String(d, 0, 8, Charsets.ISO_8859_1) == "EXTENDED")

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
