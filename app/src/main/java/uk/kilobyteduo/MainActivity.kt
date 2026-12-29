// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
package uk.kilobyteduo

import android.app.Activity
import android.app.AlertDialog
import android.content.Intent
import android.hardware.display.DisplayManager
import android.net.Uri
import android.os.Bundle
import android.os.Handler
import android.os.Looper
import android.os.Environment
import android.provider.Settings
import android.provider.OpenableColumns
import android.view.Display
import android.view.Gravity
import android.view.KeyEvent
import android.view.InputDevice
import android.view.MotionEvent
import android.view.View
import android.view.ViewGroup
import android.view.WindowManager
import android.widget.FrameLayout
import android.widget.TextView
import android.widget.Toast
import java.io.ByteArrayInputStream
import java.io.File
import java.util.zip.ZipInputStream

class MainActivity : Activity() {

    companion object {
        private const val REQUEST_IMPORT = 4711
        private val SUPPORTED get() = Machines.allFileTypes
        private val MEDIA = setOf("tape", "snp", "adl", "nsi", "svh", "raw", "tap", "tzx", "cdt", "dsk", "prg", "t64", "d64", "nib", "g64", "ssd", "dsd", "uef", "atm", "40t", "atd", "do", "po", "woz", "atr", "cas", "img", "ima", "vfd", "flp", "st", "msa", "image", "dc42", "diskcopy", "dc", "adf", "adz", "dms", "imd", "dmk", "2mg", "2img", "hdv", "d80", "d82", "td0", "imd", "pzx", "csw", "trd", "scl", "mdv", "mdr")
        private val WRITABLE_DISKS = setOf("adl", "nsi", "svh", "dsk", "vdk", "d64", "d80", "d82", "40t", "atd", "ssd", "dsd", "do", "po", "woz", "atr", "img", "ima", "vfd", "flp", "st", "image", "dc42", "diskcopy", "dc", "adf", "imd", "2mg", "2img", "trd", "mdv", "mdr")
        private val PC_HARD_DISKS = setOf("hdd", "vhd", "hdf")
        /** File types that are tapes: computers without any have no tape button. */
        private val TAPE_TYPES = setOf("tap", "tzx", "pzx", "csw", "cdt", "cas", "uef", "atm", "p", "81", "p81", "t64")
        private val PC_PROGRAMS = setOf("exe", "com", "bat")
        private const val PC_AUTOEXEC = "@ECHO OFF\r\nPROMPT \$P\$G\r\nPATH C:\\;A:\\\r\nCTMOUSE >NUL\r\n"
    }

    private lateinit var prefs: Prefs
    private lateinit var emu: Emulator
    private lateinit var screen: ScreenView
    private lateinit var panel: ControlPanel
    private lateinit var input: InputRouter
    private lateinit var displayManager: DisplayManager

    private var presentation: SecondScreen? = null
    private var dualScreen = false
    private var keyboardShown = false          // over the game (one landscape screen)
    private var stackedKeys = true             // under the game (portrait / folded)
    private var openDialogs = 0
    private var started = false
    private val ui = Handler(Looper.getMainLooper())
    private val battery by lazy { Battery(this) }
    private var profile: MachineProfile = SpectrumProfile
    private val layout get() = keyboardFor(profile, emu.model)

    private fun keyboardFor(p: MachineProfile, model: Int): KeyboardLayout =
        prefs.keyStyle.apply((if (prefs.classicKeyboard(p)) p.classicLayoutFor(model) else null) ?: p.layoutFor(model))

    // ------------------------------------------------------------ lifecycle

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        window.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
        prefs = Prefs(this)
        Storage.init(this)
        AppLook.current = prefs.appLook
        displayManager = getSystemService(DisplayManager::class.java)

        profile = Machines.forFamily(prefs.family)
        emu = Emulator(romsFor(profile), profile.nativeId)
        loadNonVolatile()
        reportMissingRoms(profile, prefs.model(profile))
        applyModem()
        emu.model = prefs.model(profile)
        applyFastLoad()
        applySidewaysRoms()
        applyEconet()
        attachPcHardDisk()
        attachCd()

        screen = ScreenView(this, emu).apply {
            scale = prefs.scale
            scanlines = prefs.scanlines
            borderless = prefs.borderless
            mask = prefs.shadowMask
            glow = prefs.glow
            curve = prefs.curvedScreen
            setOnClickListener { if (!dualScreen) setKeyboardShown(!keysUp) }
        }
        input = InputRouter(emu, prefs, profile) { action, down -> if (down) runAction(action) }
        panel = ControlPanel(this, layout, input) { onPanelButton(it) }
        screen.monitor = prefs.monitor(profile)
        panel.setLayoutChoice(profile.classicLayoutFor(emu.model) != null, prefs.classicKeyboard(profile))
        updateJoystickLabel()
        applyMouseMode()
        emu.onFrame = { screen.postInvalidateOnAnimation(); input.frameTick() }

        // Always start on a freshly booted machine; "Resume last game" is in the menu.
        prefs.gameName = ""
        // Started by a front-end with a game to play.
        if (savedInstanceState == null) ui.post { handleLaunch(intent) }
    }

    override fun onNewIntent(intent: Intent) {
        super.onNewIntent(intent)
        setIntent(intent)
        ui.post { handleLaunch(intent) }
    }

    /**
     * A game handed over by a front-end: the file as the intent's data
     * (content:// or file://) or as a path in the "rom" extra. The optional
     * "machine" extra (spectrum, cpc, c64, vic20, bbc, apple2, zx81, atari800, electron, oric, dragon, coco, trs80, pc, atarist, mac, amiga, msx, atom, plus4, c128, victor9k, max80, apricot, plexus, archimedes, apple2gs, lisa, ti99) picks the
     * computer for formats several share, and "model" its model.
     */
    private fun handleLaunch(i: Intent?) {
        if (i == null) return
        val path = listOf("rom", "ROM", "path", "file").firstNotNullOfOrNull { i.getStringExtra(it) }
        val uri = i.data ?: path?.let { Uri.fromFile(File(it)) } ?: return
        i.data = null
        listOf("rom", "ROM", "path", "file").forEach { i.removeExtra(it) }
        val machine = (i.getStringExtra("machine") ?: i.getStringExtra("system"))?.lowercase()?.replace(Regex("[^a-z0-9]"), "")
        val p = when (machine) {
            null, "" -> null
            "zxspectrum", "spectrum", "zx" -> SpectrumProfile
            "cpc", "amstradcpc", "amstrad" -> CpcProfile
            "c64", "commodore64" -> C64Profile
            "vic20", "vic" -> Vic20Profile
            "bbc", "bbcmicro", "beeb" -> BbcProfile
            "apple2", "appleii", "apple" -> Apple2Profile
            "zx81", "sinclairzx81", "ts1000" -> Zx81Profile
            "atari800", "atari", "atari800xl", "atarixl", "atari8bit", "a800" -> AtariProfile
            "electron", "acornelectron", "elk" -> ElectronProfile
            "oric", "atmos", "oricatmos", "oric1" -> OricProfile
            "dragon", "dragon32", "dragon64", "dragon32_64" -> DragonProfile
            "coco", "coco2", "coco3", "trs80coco", "colorcomputer", "tandycoco" -> CocoProfile
            "trs80", "trs-80", "trs80model1", "trs80model3" -> Trs80Profile
            "pc", "ibmpc", "dos", "msdos", "pcxt", "ibmxt", "tandy", "tandy1000", "pcdos" -> PcProfile
            "pc486", "486" -> Pc486Profile
            "pentium", "pentiumpc", "pentium233", "586" -> PentiumProfile
            "pc1512", "amstradpc", "amstradpc1512", "1512" -> Pc1512Profile
            "pc1640", "amstradpc1640", "1640" -> Pc1640Profile
            "pcw", "pcw8256", "pcw8512", "8256", "8512", "amstradpcw" -> PcwProfile
            "lynx", "camputers", "camputerslynx", "lynx48", "lynx96", "lynx128" -> LynxProfile
            "newbrain", "grundy", "grundynewbrain" -> NewBrainProfile
            "altair", "altair8800", "imsai", "imsai8080", "s100", "mits" -> AltairProfile
            "sol20", "sol-20", "sol", "proctec", "processortechnology" -> Sol20Profile
            "sorcerer", "exidy", "exidysorcerer" -> SorcererProfile
            "atarist", "st", "atari_st", "atari-st", "ataristf", "atari520st", "atari1040st", "tos" -> AtariStProfile
            "imac", "imacg3", "powermac", "macppc" -> IMacProfile
            "mac", "macintosh", "macplus", "mac512", "mac512k", "mac512ke", "macos", "classicmac" -> MacProfile
            "amiga", "amiga500", "a500", "amiga500plus", "a500plus", "a500+", "amigaocs" -> AmigaProfile
            "msx", "msx1", "msx2" -> MsxProfile
            "atom", "acornatom" -> AtomProfile
            "acornsys", "acornsystem", "system3", "system5" -> AcornSystemProfile
            "plus4", "c16", "commodore16", "c264", "plus/4" -> Plus4Profile
            "c128", "commodore128" -> C128Profile
            "victor9k", "victor", "victor9000", "sirius", "sirius1" -> Victor9kProfile
            "max80", "lobo", "lobomax80" -> Max80Profile
            "apricot", "apricotpc", "apricotxi", "act" -> ApricotProfile
            "plexus", "plexusp20", "p20" -> PlexusProfile
            "c900", "commodore900" -> C900Profile
            "m20", "olivetti", "olivettim20" -> M20Profile
            "triplex", "torch", "torchtriplex", "xxx" -> TriplexProfile
            "archimedes", "arc", "a3000", "acornarchimedes", "riscos" -> ArchimedesProfile
            "apple2gs", "appleiigs", "iigs", "gs", "a2gs" -> Apple2gsProfile
            "lisa", "applelisa", "lisa2" -> LisaProfile
            "ti99", "ti994a", "ti99_4a", "ti-99", "ti994", "ti99_4" -> Ti99Profile
            "pet", "cbm", "pet2001", "pet4032", "cbm8032", "superpet" -> PetProfile
            "rainbow", "rainbow100", "dec", "pc100" -> RainbowProfile
            "ql", "sinclairql", "qdos" -> QlProfile
            "rm380z", "380z", "rml380z" -> Rm380zProfile
            "rm480z", "480z", "link480z", "rml480z" -> Rm480zProfile
            "nimbus", "rmnimbus", "pc186" -> NimbusProfile
            "osborne1", "osborne", "osb1", "occ1" -> Osborne1Profile
            "osbexec", "osborneexec", "executive", "osborneexecutive" -> OsborneExecProfile
            "kaypro", "kaypro2", "kayproii", "kpro" -> KayproProfile
            else -> Machines.all.firstOrNull { it.family == machine }
        }?.takeIf { Machines.isAvailable(it) }
        // the model's number, or its name or part of it (the shortest: "Master" is the Master 128, not the Compact)
        val asked = i.getStringExtra("model")?.trim() ?: ""
        val number = asked.toIntOrNull() ?: i.getIntExtra("model", -1)
        val model = when {
            p == null || asked.isEmpty() || p.models.any { it.id == number } -> number
            else -> p.models.filter { it.name.contains(asked, ignoreCase = true) }.minByOrNull { it.name.length }?.id
                ?: -1.also { toast("${p.familyName} has no model $asked") }
        }
        val padQuit = i.getStringExtra("padquit") ?: i.getBooleanExtra("padquit", true).toString()
        padQuits = padQuit != "0" && !padQuit.equals("false", ignoreCase = true)
        val go = {
            if (p != null) {
                val m = if (model >= 0 && p.models.any { it.id == model }) model else prefs.model(p)
                if (p !== profile || emu.model != m) switchTo(p, m)
            }
            loadHint = p
            currentGameFile = null
            loadUri(uri)
            val f = if (uri.scheme == "file") uri.path?.let { File(it) } else null
            if (f != null) {
                currentGameFile = f
                if (isHardDiskFile(f)) hardDiskPath = f.absolutePath
                val ext = f.name.substringAfterLast('.', "").lowercase()
                if (ext in WRITABLE_DISKS && prefs.currentExt == ext && f.canWrite()) {
                    prefs.diskSourcePath = f.absolutePath
                    lastWrittenDisk = null
                }
                if (ext in TAPE_TYPES && f.canWrite()) { prefs.tapeSourcePath = f.absolutePath; lastWrittenTape = null }
                FileBrowser.markPlayed(this, f)
            }
            playTicks = 0
        }
        if (uri.scheme == "file") withStorageAccess { go() } else go()
    }

    override fun onStart() {
        super.onStart()
        hadKeyboard = physicalKeyboard()
        if (hadKeyboard) { keyboardShown = false; stackedKeys = false }
        buildLayout()
        displayManager.registerDisplayListener(displayListener, ui)
        getSystemService(android.hardware.input.InputManager::class.java).registerInputDeviceListener(inputListener, ui)
        try {
            val cb = androidx.window.java.layout.WindowInfoTrackerCallbackAdapter(androidx.window.layout.WindowInfoTracker.getOrCreate(this))
            cb.addWindowLayoutInfoListener(this, mainExecutor, foldListener)
            foldCallback = cb
        } catch (_: Throwable) {
        }
        ui.post(statusUpdater)
    }

    /**
     * Use a screen refresh rate that's a multiple of the emulated computer's
     * (50 Hz PAL: 50/100/150; 60 Hz NTSC: 60/120), so every frame is shown
     * for the same time; otherwise leave the screen as it is.
     */
    private fun matchRefreshRate() {
        try {
            @Suppress("DEPRECATION")
            val d = windowManager.defaultDisplay ?: return
            val cur = d.mode
            val fps = if (emu.frameRate > 55) 60f else 50f
            val best = d.supportedModes
                .filter { it.physicalWidth == cur.physicalWidth && it.physicalHeight == cur.physicalHeight }
                .filter { m -> val k = Math.round(m.refreshRate / fps); k >= 1 && Math.abs(m.refreshRate - k * fps) < 0.6f }
                .maxByOrNull { it.refreshRate } ?: return
            val lp = window.attributes
            if (lp.preferredDisplayModeId != best.modeId) {
                lp.preferredDisplayModeId = best.modeId
                window.attributes = lp
            }
        } catch (e: Exception) {
        }
    }

    override fun onResume() {
        super.onResume()
        matchRefreshRate()
        hideSystemUi(window)
        scheduleScreenCheck(500)
        ui.postDelayed({ if (!dualScreen) scheduleScreenCheck(0) }, 2000)
        if (openDialogs == 0) {
            if (!started) { emu.start(); started = true } else emu.resume()
        }
        // Back from granting storage access: carry on to the browser.
        afterStorageAccess?.let { next ->
            afterStorageAccess = null
            if (Storage.ready()) ui.post { next() }
        }
    }

    override fun onPause() {
        super.onPause()
        emu.pause()
        holdToQuit.reset()
        input.releaseAll()
        panel.keyboard.releaseAll()
    }

    override fun onStop() {
        super.onStop()
        ui.removeCallbacks(statusUpdater)
        ui.removeCallbacks(screenCheck)
        displayManager.unregisterDisplayListener(displayListener)
        getSystemService(android.hardware.input.InputManager::class.java).unregisterInputDeviceListener(inputListener)
        foldCallback?.removeWindowLayoutInfoListener(foldListener)
        foldCallback = null
        presentation?.dismiss()
        presentation = null
        saveSession()
    }

    override fun onDestroy() {
        super.onDestroy()
        emu.shutdown()
    }

    override fun onWindowFocusChanged(hasFocus: Boolean) {
        super.onWindowFocusChanged(hasFocus)
        if (hasFocus) { hideSystemUi(window); scheduleScreenCheck(300) }
    }

    private val statusUpdater = object : Runnable {
        override fun run() {
            // Disk writes reach the file within a couple of seconds.
            if (++diskWriteTicks >= 6) {
                diskWriteTicks = 0; saveModifiedDisk(); saveHardDisk(sync = false)
                if (mdfsRunning.isNotEmpty()) Thread { NativeMachine.nMdfsFlush() }.start()
            }
            val loaded = emu.tapeLoaded()
            val playing = emu.tapePlaying()
            panel.setTapeState(loaded, playing)
            val model = emu.model
            val name = profile.modelName(model) +
                if (profile.hasTvStandard && emu.getOption(NativeMachine.OPT_VIDEO) == 1) " NTSC" else ""
            val busy = emu.getOption(NativeMachine.OPT_DRIVE_BUSY) == 1
            val tapes = profile.fileTypes.any { it in TAPE_TYPES }
            panel.setTapeAvailable(tapes)
            val hd = if (hasHardDisks(profile)) hardDiskPath.takeIf { it.isNotEmpty() && File(it).exists() }?.let { File(it).name } ?: "" else ""
            panel.setInfo(prefs.gameName, name, loaded, playing, emu.diskLoaded, busy, tapes, hd)
            panel.setBattery(battery.text())
            panel.setKeyboardLayout(keyboardFor(profile, model))
            if (profile === PcProfile) {
                // The turbo setting belongs to the model: keep the processor at the speed chosen for it.
                val khz = prefs.cpuKhz(profile, model)
                val now = emu.getOption(NativeMachine.OPT_CPU_KHZ)
                if (if (khz == 0) now != 4772 else now != khz) emu.setOptionValue(NativeMachine.OPT_CPU_KHZ, khz)
            }
            if (profile === PentiumProfile && emu.getOption(NativeMachine.OPT_CPU_KHZ) != prefs.pentiumMhz * 1000)
                emu.setOptionValue(NativeMachine.OPT_CPU_KHZ, prefs.pentiumMhz * 1000)
            if (profile === IMacProfile && emu.getOption(NativeMachine.OPT_CPU_KHZ) != prefs.imacMhz * 1000)
                emu.setOptionValue(NativeMachine.OPT_CPU_KHZ, prefs.imacMhz * 1000)
            panel.keyboard.ledState = if (profile === BbcProfile || (isIdePc(profile) && profile !== IMacProfile)) emu.getOption(NativeMachine.OPT_LEDS) else 0
            panel.keyboard.lcdText = if (profile === ApricotProfile) emu.keyboardDisplay() else ""
            if (openDialogs == 0) input.poll()
            // After a minute of actual play (not loading), take the game's
            // picture for the browser, unless it already has one.
            if (openDialogs == 0 && !playing && !busy) {
                playTicks += if (profile === BbcProfile) 150 else 400
                if (playTicks in 60000 until 60400) currentGameFile?.let { if (!FileBrowser.shotFile(this@MainActivity, it).exists()) saveShot(it) }
            }
            ui.postDelayed(this, if (profile === BbcProfile || profile === ApricotProfile) 150L else 400L)
        }
    }

    private val displayListener = object : DisplayManager.DisplayListener {
        override fun onDisplayAdded(displayId: Int) = buildLayout()
        override fun onDisplayRemoved(displayId: Int) = buildLayout()
        // After waking from sleep the second screen switches on a little after
        // the app restarts: move the keyboard back onto it as soon as it's on.
        override fun onDisplayChanged(displayId: Int) = scheduleScreenCheck(300)
    }

    private val screenCheck = Runnable {
        val second = findSecondDisplay()
        val wanted = second != null
        if (wanted != dualScreen || (second != null && presentation?.display?.displayId != second.displayId)) buildLayout()
    }

    private fun scheduleScreenCheck(delayMs: Long) {
        ui.removeCallbacks(screenCheck)
        ui.postDelayed(screenCheck, delayMs)
    }

    // ------------------------------------------------------------ screens

    private fun findSecondDisplay(): Display? {
        val mine = display?.displayId ?: Display.DEFAULT_DISPLAY
        val presentationDisplays = displayManager
            .getDisplays(DisplayManager.DISPLAY_CATEGORY_PRESENTATION)
            .filter { it.displayId != mine && it.state != Display.STATE_OFF }
        if (presentationDisplays.isNotEmpty()) return presentationDisplays[0]
        return displayManager.displays.firstOrNull {
            it.displayId != mine && it.state != Display.STATE_OFF && (it.flags and Display.FLAG_PRIVATE) == 0
        }
    }

    private fun detach(v: View) {
        (v.parent as? ViewGroup)?.removeView(v)
    }

    private fun buildLayout() {
        presentation?.dismiss()
        presentation = null
        detach(screen)
        detach(panel)

        val second = findSecondDisplay()
        if (second != null) {
            // The game goes on the bigger screen: the Duo's main one, or a TV/monitor
            // plugged into a phone (which then becomes the keyboard). Swap screens reverses it.
            val gameOnSecond = inches(second) > inches(display ?: second) * 1.2f
            val (mainView, otherView) = if (prefs.swapScreens != gameOnSecond) panel to screen else screen to panel
            setContentView(mainView)
            val p = SecondScreen(this, second, otherView, ::handleKey, ::handleMotion)
            try {
                p.show()
                presentation = p
                dualScreen = true
                panel.visibility = View.VISIBLE
            } catch (e: WindowManager.InvalidDisplayException) {
                detach(screen); detach(panel)
                buildSingleLayout()
            }
        } else {
            buildSingleLayout()
        }
        if (dualScreen) { panel.setMode(ControlPanel.DUAL); panel.showKeys(true) }
        hideSystemUi(window)
    }

    /** A diagonal in inches, from the display's own size and density. */
    private fun inches(d: Display): Float {
        val m = android.util.DisplayMetrics()
        @Suppress("DEPRECATION") d.getRealMetrics(m)
        val w = m.widthPixels / m.xdpi; val h = m.heightPixels / m.ydpi
        return kotlin.math.sqrt(w * w + h * h)
    }

    /** A real keyboard is plugged in or paired (not the handheld's own buttons). */
    private fun physicalKeyboard(): Boolean = InputDevice.getDeviceIds().any { id ->
        val d = InputDevice.getDevice(id) ?: return@any false
        !d.isVirtual && d.keyboardType == InputDevice.KEYBOARD_TYPE_ALPHABETIC &&
            d.supportsSource(InputDevice.SOURCE_KEYBOARD) && !d.supportsSource(InputDevice.SOURCE_GAMEPAD)
    }
    private var hadKeyboard = false

    /** A foldable's fold, when it's part open (null when flat, shut, or not a foldable). */
    private var fold: androidx.window.layout.FoldingFeature? = null

    /**
     * One screen. How the game and keys share it depends on the screen:
     * a foldable half open like a laptop puts the game above the fold and the keys
     * below it; in portrait the keys go under the game; in landscape they're
     * drawn over the bottom of the game when wanted. With a real keyboard
     * attached the on-screen keys start hidden.
     */
    private fun buildSingleLayout() {
        dualScreen = false
        val f = fold
        val portrait = resources.configuration.orientation == android.content.res.Configuration.ORIENTATION_PORTRAIT
        val tabletop = f != null && f.state == androidx.window.layout.FoldingFeature.State.HALF_OPENED &&
            f.orientation == androidx.window.layout.FoldingFeature.Orientation.HORIZONTAL
        val h = resources.displayMetrics.heightPixels
        when {
            tabletop -> {
                val b = f!!.bounds
                val root = FrameLayout(this)
                root.addView(screen, FrameLayout.LayoutParams(-1, b.top, Gravity.TOP))
                root.addView(panel, FrameLayout.LayoutParams(-1, -1).apply { topMargin = b.bottom })
                panel.alpha = 1f
                panel.setMode(ControlPanel.STACKED, h - b.bottom)
                panel.visibility = View.VISIBLE
                setContentView(root)
            }
            portrait -> {
                val root = android.widget.LinearLayout(this).apply { orientation = android.widget.LinearLayout.VERTICAL }
                root.addView(screen, android.widget.LinearLayout.LayoutParams(-1, 0, 1f))
                root.addView(panel, android.widget.LinearLayout.LayoutParams(-1, ViewGroup.LayoutParams.WRAP_CONTENT))
                panel.alpha = 1f
                panel.setMode(ControlPanel.STACKED, (h * 0.55f).toInt())
                panel.visibility = View.VISIBLE
                setContentView(root)
            }
            else -> {
                val root = FrameLayout(this)
                root.addView(screen, FrameLayout.LayoutParams(-1, -1))
                root.addView(panel, FrameLayout.LayoutParams(-1, ViewGroup.LayoutParams.WRAP_CONTENT, Gravity.BOTTOM))
                panel.alpha = 0.92f
                panel.setMode(ControlPanel.OVERLAY, (h * 0.40f).toInt())
                panel.showKeys(true)
                setContentView(root)
            }
        }
        setKeyboardShown(if (panel.mode == ControlPanel.STACKED) stackedKeys else keyboardShown)
    }

    /** Whether the on-screen keys are up (in whichever way this screen shows them). */
    private val keysUp: Boolean get() = if (panel.mode == ControlPanel.STACKED) stackedKeys else keyboardShown

    private fun setKeyboardShown(show: Boolean) {
        if (panel.mode == ControlPanel.STACKED) stackedKeys = show else keyboardShown = show
        when (panel.mode) {
            ControlPanel.OVERLAY -> {
                panel.visibility = if (show) View.VISIBLE else View.GONE
                if (!show) panel.keyboard.releaseAll()
            }
            ControlPanel.STACKED -> panel.showKeys(show)
        }
    }

    /** Keyboards and controllers coming and going. */
    private val inputListener = object : android.hardware.input.InputManager.InputDeviceListener {
        override fun onInputDeviceAdded(id: Int) {
            val d = InputDevice.getDevice(id)
            if (d != null && !d.isVirtual && (d.supportsSource(InputDevice.SOURCE_GAMEPAD) || d.supportsSource(InputDevice.SOURCE_JOYSTICK)))
                toast("Controller connected: ${d.name}")
            keyboardsChanged()
        }
        override fun onInputDeviceRemoved(id: Int) = keyboardsChanged()
        override fun onInputDeviceChanged(id: Int) = keyboardsChanged()
    }

    /** A real keyboard arriving hides the on-screen one (on a shared screen); leaving brings it back. */
    private fun keyboardsChanged() {
        val now = physicalKeyboard()
        if (now == hadKeyboard) return
        hadKeyboard = now
        if (!dualScreen) {
            setKeyboardShown(!now)
            toast(if (now) "Keyboard connected: on-screen keys hidden" else "Keyboard disconnected")
        }
    }

    private var foldCallback: androidx.window.java.layout.WindowInfoTrackerCallbackAdapter? = null
    private val foldListener = androidx.core.util.Consumer<androidx.window.layout.WindowLayoutInfo> { info ->
        val f = info.displayFeatures.filterIsInstance<androidx.window.layout.FoldingFeature>().firstOrNull()
        val was = fold
        fold = f
        if (was?.state != f?.state || was?.bounds != f?.bounds) ui.post { buildLayout() }
    }

    override fun onConfigurationChanged(newConfig: android.content.res.Configuration) {
        super.onConfigurationChanged(newConfig)
        // Turned round, folded, or a keyboard flipped out: lay the screen out again.
        ui.post { buildLayout() }
    }

    // ------------------------------------------------------------ input

    override fun dispatchKeyEvent(event: KeyEvent): Boolean =
        handleKey(event) || super.dispatchKeyEvent(event)

    override fun dispatchGenericMotionEvent(ev: MotionEvent): Boolean =
        handleMotion(ev) || super.dispatchGenericMotionEvent(ev)

    private fun handleKey(e: KeyEvent): Boolean = quitKeys(e) || openDialogs == 0 && input.handleKey(e)

    // Started by a front-end: Select and Start held together go back to it.
    private var padQuits = false
    private val holdToQuit = HoldToQuit<KeyEvent>(
        later = { ms, what -> val r = Runnable { what() }; ui.postDelayed(r, ms); { ui.removeCallbacks(r) } },
        pass = { e -> if (openDialogs == 0) input.handleKey(e) },
        quit = { finish() })

    private fun quitKeys(e: KeyEvent): Boolean {
        val start = e.keyCode == KeyEvent.KEYCODE_BUTTON_START
        if (!padQuits || (!start && e.keyCode != KeyEvent.KEYCODE_BUTTON_SELECT)) return false
        if (e.action != KeyEvent.ACTION_DOWN && e.action != KeyEvent.ACTION_UP) return false
        return holdToQuit.key(start, e.action == KeyEvent.ACTION_DOWN, e.repeatCount > 0, e, KeyEvent(e))
    }
    private fun handleMotion(e: MotionEvent): Boolean {
        if (openDialogs != 0) return false
        // A real mouse: take it over for the emulated one (Android gives it back when a dialog opens).
        if (profile.hasMouse && e.isFromSource(InputDevice.SOURCE_MOUSE) && !panel.hasPointerCapture()) {
            capturePointer()
            return true
        }
        return input.handleMotion(e)
    }

    private var lastMouseButtons = 0

    private fun capturePointer() {
        panel.setOnCapturedPointerListener { _, e ->
            if (!profile.hasMouse) { panel.releasePointerCapture(); return@setOnCapturedPointerListener false }
            if (e.actionMasked == MotionEvent.ACTION_MOVE || e.actionMasked == MotionEvent.ACTION_BUTTON_PRESS ||
                e.actionMasked == MotionEvent.ACTION_BUTTON_RELEASE || e.actionMasked == MotionEvent.ACTION_DOWN ||
                e.actionMasked == MotionEvent.ACTION_UP) {
                var dx = 0f; var dy = 0f
                for (h in 0 until e.historySize) { dx += e.getHistoricalX(h); dy += e.getHistoricalY(h) }
                dx += e.x; dy += e.y
                if (dx != 0f || dy != 0f) input.mouseMove(dx * 0.6f, dy * 0.6f)
                val b = (if (e.buttonState and MotionEvent.BUTTON_PRIMARY != 0) 1 else 0) or
                    (if (e.buttonState and MotionEvent.BUTTON_SECONDARY != 0) 2 else 0) or
                    (if (e.buttonState and MotionEvent.BUTTON_TERTIARY != 0) 4 else 0)
                for (i in 0..2) {
                    val bit = 1 shl i
                    if ((b xor lastMouseButtons) and bit != 0) input.mouseButton(i, b and bit != 0)
                }
                lastMouseButtons = b
            }
            true
        }
        panel.isFocusable = true
        panel.requestFocus()
        panel.requestPointerCapture()
    }

    private fun runAction(action: String) {
        when (action) {
            "menu" -> showMenu()
            "save" -> quickSave()
            "load" -> quickLoad()
            "tape" -> toggleTape()
            "kbd" -> if (dualScreen) swapScreens() else setKeyboardShown(!keysUp)
            "layout" -> switchKeyboardLayout()
            "mouse" -> toggleStickMouse()
        }
    }

    private fun onPanelButton(id: Int) {
        when (id) {
            ControlPanel.OPEN -> openFile()
            ControlPanel.TAPE -> toggleTape()
            ControlPanel.SAVE -> quickSave()
            ControlPanel.LOAD -> quickLoad()
            ControlPanel.RESET -> confirm("Reset the computer?") { emu.reset() }
            ControlPanel.MOUSE -> toggleTrackpad()
            ControlPanel.JOY -> {
                if (profile.hasMouse) {
                    toggleStickMouse()
                    return
                }
                if (profile.joystickTypes.isEmpty()) {
                    toast("The ${profile.familyName} has its own joystick port")
                    return
                }
                val all = profile.joystickTypes
                prefs.setJoystick(profile, all[(all.indexOf(prefs.joystick(profile)) + 1) % all.size])
                input.refreshJoystick()
                updateJoystickLabel()
                toast("Joystick: ${prefs.joystick(profile).label}")
            }
            ControlPanel.LAYOUT -> switchKeyboardLayout()
            ControlPanel.SHOW_LARGE -> showKeysOrPad(classic = false, pad = false)
            ControlPanel.SHOW_CLASSIC -> showKeysOrPad(classic = true, pad = false)
            ControlPanel.SHOW_PAD -> showKeysOrPad(classic = prefs.classicKeyboard(profile), pad = true)
            ControlPanel.MENU -> showMenu()
            ControlPanel.HIDE -> setKeyboardShown(if (panel.mode == ControlPanel.STACKED) !stackedKeys else false)
        }
    }

    // ------------------------------------------------------------ dialogs

    /** Shows a dialog with the emulator paused until every dialog has closed. */
    private fun show(builder: AlertDialog.Builder): AlertDialog {
        if (openDialogs++ == 0) {
            emu.pause()
            input.releaseAll()
        }
        val d = builder.create()
        d.setOnDismissListener {
            if (--openDialogs == 0) {
                emu.resume()
                hideSystemUi(window)
            }
        }
        d.show()
        return d
    }

    private fun dialog() = AlertDialog.Builder(this, AppLook.current.style)

    /** For views put in a dialog: its theme, so text takes the dialog's colours, not the activity's. */
    private fun dialogContext() = android.view.ContextThemeWrapper(this, AppLook.current.style)

    private fun confirm(msg: String, yes: () -> Unit) {
        show(dialog().setMessage(msg).setPositiveButton("Yes") { _, _ -> yes() }.setNegativeButton("No", null))
    }

    /** A menu item: label, action, and whether its menu reopens afterwards (for on/off settings). */
    private class MenuItem(val label: String, val stay: Boolean = false, val action: () -> Unit)

    private fun showMenu() {
        if (openDialogs > 0) return
        showSettingsPanel()
    }

    // ------------------------------------------------------------ the settings panel

    // The screen and keyboard keep the space; everything else is in a panel that
    // slides in from the right edge (a swipe in from the edge or down above the
    // keys, Start or Select on a handheld's controls, Back, or the Menu button), in
    // tabs. L1 and R1 change tab. RetroBeeb's are Discs, Machine, Expansions,
    // Controls, Screen and About; Kilobyte's Media, Computer, Controls, Screen and More.
    private var settingsPanel: android.app.Dialog? = null
    private var panelTab = 0

    private fun panelTabs(): List<Pair<String, List<MenuItem>>> {
        val discs = ArrayList<MenuItem>()
        discs += MenuItem(if (Product.RETROBEEB) "Open a disc, tape or ROM…" else "Open game…") { openFile() }
        if (prefs.sessionGame.isNotEmpty() && sessionFile().exists() && prefs.gameName != prefs.sessionGame)
            discs += MenuItem("Resume ${prefs.sessionGame}") { restoreSession() }
        discs += mediaItems()
        val machine = ArrayList<MenuItem>()
        machine += MenuItem("Computer: ${profile.modelName(emu.model)}…") { chooseModel() }
        machine += MenuItem("Save state") { quickSave() }
        machine += MenuItem("Load state") { quickLoad() }
        machine += MenuItem("Reset") { confirm("Reset the computer?") { emu.reset() } }
        machine += if (emu.typist != null) MenuItem("Stop typing") { emu.typist = null }
            else MenuItem("Type or paste text…") { typeTextDialog() }
        machine += MenuItem("ROM files…") { romFilesMenu() }
        val expansions = expansionItems() + MenuItem("WiFi modem…") { submenu("WiFi modem", ::modemItems) }
        val about = listOf(MenuItem("About ${Product.NAME}") { showAbout() }, MenuItem("Quit") { finish() })
        if (!Product.RETROBEEB) {
            val computer = ArrayList<MenuItem>(machine.filter { !it.label.startsWith("ROM files") })
            computer += computerItems()
            val more = listOf(MenuItem("WiFi modem…") { submenu("WiFi modem", ::modemItems) }) + about
            return listOf("Media" to discs, "Computer" to computer, "Controls" to controlItems(),
                "Screen" to displayItems() + themeItems(), "More" to more).filter { it.second.isNotEmpty() }
        }
        return listOf("Discs" to discs, "Machine" to machine, "Expansions" to expansions,
            "Controls" to controlItems(), "Screen" to displayItems() + themeItems(), "About" to about)
    }

    private fun showSettingsPanel() {
        settingsPanel?.let { it.dismiss(); return }
        val dm = resources.displayMetrics
        fun dp(v: Int) = (v * dm.density).toInt()
        fun rounded(color: Int, r: Int, left: Boolean = true, right: Boolean = true) = android.graphics.drawable.GradientDrawable().apply {
            setColor(color)
            val a = r.toFloat(); val l = if (left) a else 0f; val rr = if (right) a else 0f
            cornerRadii = floatArrayOf(l, l, rr, rr, rr, rr, l, l)
        }
        fun pressable(normal: Int, focused: Int, r: Int) = android.graphics.drawable.StateListDrawable().apply {
            addState(intArrayOf(android.R.attr.state_pressed), rounded(focused, r))
            addState(intArrayOf(android.R.attr.state_focused), rounded(focused, r))
            addState(intArrayOf(), rounded(normal, r))
        }
        // RetroBeeb in the BBC's colours (cream case, red keys); Kilobyte in its app look's.
        val rb = Product.RETROBEEB
        fun mix(a: Int, b: Int, t: Float): Int {
            fun ch(sh: Int) = (((a shr sh) and 255) * (1 - t) + ((b shr sh) and 255) * t).toInt() shl sh
            return (0xFF shl 24) or ch(16) or ch(8) or ch(0)
        }
        var ink = 0; var beige = 0; var red = 0; var dark = 0; var cream = 0; var selText = 0; var rowBg = 0; var rowFocus = 0
        // (taken afresh each time the panel is redrawn, so a new app look shows at once)
        fun recolour() {
            val look = AppLook.current
            ink = if (rb) 0xFF2A231C.toInt() else look.buttonText
            beige = if (rb) 0xFFEDE5D1.toInt() else look.panel
            red = if (rb) 0xFFC8402B.toInt() else look.button
            dark = if (rb) 0xFF2E2722.toInt() else look.buttonText
            cream = if (rb) 0xFFFFF3DD.toInt() else look.buttonText
            selText = if (rb) cream else look.panel
            rowBg = if (rb) 0xFFF8F3E7.toInt() else look.button
            rowFocus = if (rb) 0xFFF0CFC6.toInt() else mix(look.button, look.buttonText, 0.25f)
        }
        recolour()
        var refresh: () -> Unit = {}
        var tabBy: (Int) -> Unit = {}
        val d = object : android.app.Dialog(this, android.R.style.Theme_Translucent_NoTitleBar_Fullscreen) {
            override fun onWindowFocusChanged(hasFocus: Boolean) {
                super.onWindowFocusChanged(hasFocus)
                if (hasFocus) { refresh(); window?.let { hideSystemUi(it) } }
            }
            // (closed on the key's release, so the release can't reopen it from the game)
            override fun onKeyUp(keyCode: Int, event: KeyEvent): Boolean = when (keyCode) {
                KeyEvent.KEYCODE_BUTTON_SELECT, KeyEvent.KEYCODE_BUTTON_START, KeyEvent.KEYCODE_MENU -> { dismiss(); true }
                else -> super.onKeyUp(keyCode, event)
            }
            override fun onKeyDown(keyCode: Int, event: KeyEvent): Boolean = when (keyCode) {
                KeyEvent.KEYCODE_BUTTON_SELECT, KeyEvent.KEYCODE_BUTTON_START, KeyEvent.KEYCODE_MENU -> true
                KeyEvent.KEYCODE_BUTTON_L1 -> { tabBy(-1); true }
                KeyEvent.KEYCODE_BUTTON_R1 -> { tabBy(1); true }
                else -> super.onKeyDown(keyCode, event)
            }
        }
        val root = FrameLayout(this).apply {
            setBackgroundColor(0x66000000)
            setOnClickListener { d.dismiss() }
        }
        val width = minOf(dp(460), (dm.widthPixels * 0.9f).toInt())
        val sheet = android.widget.LinearLayout(this).apply {
            orientation = android.widget.LinearLayout.VERTICAL
            background = rounded(beige, dp(18), left = true, right = false)
            setPadding(dp(18), dp(16), dp(16), dp(12))
            isClickable = true
        }
        root.addView(sheet, FrameLayout.LayoutParams(width, -1, Gravity.END))
        val head = android.widget.LinearLayout(this).apply { gravity = Gravity.CENTER_VERTICAL }
        val title = TextView(this)
        head.addView(title.apply {
            text = Product.NAME
            textSize = 22f
            setTextColor(ink)
            typeface = android.graphics.Typeface.DEFAULT_BOLD
        }, android.widget.LinearLayout.LayoutParams(0, -2, 1f))
        val close = TextView(this)
        head.addView(close.apply {
            text = "Close"
            textSize = 16f
            setTextColor(ink)
            gravity = Gravity.CENTER
            setPadding(dp(14), 0, dp(14), 0)
            background = pressable(0x00000000, 0x33000000, dp(8))
            isFocusable = true
            setOnClickListener { d.dismiss() }
        }, android.widget.LinearLayout.LayoutParams(-2, dp(48)))
        sheet.addView(head)
        val tabRow = android.widget.LinearLayout(this)
        sheet.addView(android.widget.HorizontalScrollView(this).apply {
            isHorizontalScrollBarEnabled = false
            addView(tabRow)
        }, android.widget.LinearLayout.LayoutParams(-1, -2).apply { topMargin = dp(10); bottomMargin = dp(12) })
        val list = android.widget.LinearLayout(this).apply { orientation = android.widget.LinearLayout.VERTICAL }
        sheet.addView(android.widget.ScrollView(this).apply { addView(list) }, android.widget.LinearLayout.LayoutParams(-1, 0, 1f))
        refresh = {
            recolour()
            sheet.background = rounded(beige, dp(18), left = true, right = false)
            title.setTextColor(ink)
            close.setTextColor(ink)
            val tabs = panelTabs()
            panelTab = panelTab.coerceIn(0, tabs.size - 1)
            tabRow.removeAllViews()
            tabs.forEachIndexed { i, (name, _) ->
                val on = i == panelTab
                tabRow.addView(TextView(this).apply {
                    text = name
                    textSize = 15f
                    setTextColor(if (on) selText else cream)
                    typeface = android.graphics.Typeface.DEFAULT_BOLD
                    gravity = Gravity.CENTER
                    setPadding(dp(14), 0, dp(14), dp(3))
                    background = pressable(if (on) dark else red, if (rb) (if (on) 0xFF4A413A.toInt() else 0xFFA8331F.toInt()) else rowFocus, dp(6))
                    isFocusable = true
                    setOnClickListener { panelTab = i; refresh() }
                }, android.widget.LinearLayout.LayoutParams(-2, dp(48)).apply { marginEnd = dp(6) })
            }
            list.removeAllViews()
            for (item in tabs[panelTab].second) {
                list.addView(TextView(this).apply {
                    text = item.label
                    textSize = 17f
                    setTextColor(ink)
                    gravity = Gravity.CENTER_VERTICAL
                    minHeight = dp(52)
                    setPadding(dp(14), dp(8), dp(14), dp(8))
                    background = pressable(rowBg, rowFocus, dp(8))
                    isFocusable = true
                    setOnClickListener { item.action(); ui.post { if (settingsPanel === d) refresh() } }
                }, android.widget.LinearLayout.LayoutParams(-1, -2).apply { bottomMargin = dp(6) })
            }
        }
        tabBy = { step -> val n = panelTabs().size; panelTab = (panelTab + step + n) % n; refresh() }
        refresh()
        d.setContentView(root)
        d.setOnDismissListener {
            settingsPanel = null
            if (--openDialogs == 0) { emu.resume(); hideSystemUi(window) }
        }
        if (openDialogs++ == 0) { emu.pause(); input.releaseAll() }
        settingsPanel = d
        d.show()
        sheet.translationX = width.toFloat()
        sheet.animate().translationX(0f).setDuration(180).start()
    }

    // A swipe in from the right edge of the game's screen opens the settings panel.
    private var edgeSwipe = false
    private var edgeStartX = 0f

    private fun overPanel(e: MotionEvent): Boolean {
        if (panel.visibility != View.VISIBLE || !panel.isShown) return false
        val r = android.graphics.Rect()
        if (!panel.getGlobalVisibleRect(r)) return false
        return r.contains(e.rawX.toInt(), e.rawY.toInt())
    }

    override fun dispatchTouchEvent(e: MotionEvent): Boolean {
        run {
            val w = resources.displayMetrics.widthPixels
            val edge = 24 * resources.displayMetrics.density
            when (e.actionMasked) {
                // Only over the computer's screen: on the keys (and the switch above
                // them) a touch by the edge is a key press, not the start of a swipe.
                MotionEvent.ACTION_DOWN -> { edgeSwipe = e.x > w - edge && !overPanel(e); edgeStartX = e.x; if (edgeSwipe) return true }
                MotionEvent.ACTION_MOVE -> if (edgeSwipe) {
                    if (edgeStartX - e.x > 60 * resources.displayMetrics.density) { edgeSwipe = false; showSettingsPanel() }
                    return true
                }
                MotionEvent.ACTION_UP, MotionEvent.ACTION_CANCEL -> if (edgeSwipe) { edgeSwipe = false; return true }
            }
        }
        return super.dispatchTouchEvent(e)
    }

    /** A second-level menu, rebuilt each time it opens so on/off labels stay current. */
    private fun submenu(title: String, build: () -> List<MenuItem>) {
        val items = build()
        if (items.isEmpty()) return
        show(dialog().setTitle(title)
            .setItems(items.map { it.label }.toTypedArray()) { _, which ->
                val item = items[which]
                item.action()
                if (item.stay) ui.post { submenu(title, build) }
            }
            .setNegativeButton("Back") { _, _ -> ui.post { showMenu() } })
    }

    private fun onOff(b: Boolean) = if (b) "on" else "off"

    /** After a chooser: back to the settings panel (still open underneath) or, from elsewhere, the Themes menu. */
    private fun backToSettings() {
        if (settingsPanel == null) submenu("Themes", ::themeItems)
    }

    private fun themeItems(): List<MenuItem> = listOf(
        MenuItem("App look: ${prefs.appLook.label}") { chooseAppLook() },
        MenuItem("Keyboard: ${prefs.keyStyle.label}") { chooseKeyStyle() },
        MenuItem("Monitor colour (${profile.familyName}): ${prefs.monitor(profile).label}") { chooseMonitor() },
        MenuItem("Classic CRT (scanlines, shadow mask, glow, curved screen)", stay = true) { setCrt(true) },
        MenuItem("Clean picture (no screen effects)", stay = true) { setCrt(false) },
    )

    // ------------------------------------------------------------------ WiFi modem

    private val modem by lazy { WifiModem { prefs.phonebook } }

    private fun applyModem() {
        if (!prefs.wifiModem) modem.hangUp()
        emu.modem = if (prefs.wifiModem) modem else null
    }

    private fun modemItems(): List<MenuItem> {
        val items = ArrayList<MenuItem>()
        items += MenuItem("WiFi modem: ${onOff(prefs.wifiModem)}", stay = true) {
            prefs.wifiModem = !prefs.wifiModem
            applyModem()
            if (prefs.wifiModem && !emu.hasSerialPort) toast("${profile.familyName}: no serial port for the modem yet")
        }
        if (prefs.wifiModem) {
            items += MenuItem("Phonebook (dial)…") { modemPhonebook() }
            if (modem.carrier) items += MenuItem("Hang up", stay = true) { modem.hangUp() }
            items += MenuItem("Add to the phonebook…") { modemAddEntry() }
            items += MenuItem("Remove from the phonebook…") { modemRemoveEntry() }
        }
        items += MenuItem("How to use it") {
            show(dialog().setTitle("WiFi modem")
                .setMessage("Like the serial-to-WiFi boxes for real retro computers: the ${profile.familyName}'s serial port " +
                    "talks to a Hayes-style modem that connects over the internet.\n\n" +
                    "In a terminal program type ATDT host:port (port 23 if left out) to connect, ATDS 1 to dial phonebook " +
                    "entry 1, +++ to get back to the modem, ATH to hang up, ATI for help and the phonebook.\n\n" +
                    "Or dial from the phonebook here while the terminal program is running.")
                .setPositiveButton("OK", null))
        }
        return items
    }

    private fun modemPhonebook() {
        val book = prefs.phonebook
        show(dialog().setTitle("Dial")
            .setItems(book.map { "${it.name}\n${it.host}:${it.port}" }.toTypedArray()) { _, which ->
                modem.dial(book[which]); toast("Dialling ${book[which].name}…")
            }
            .setNegativeButton("Back") { _, _ -> ui.post { submenu("WiFi modem", ::modemItems) } })
    }

    /** The disk's directory; picking a program types what loads and runs it. */
    private fun diskContents() {
        // The disk as it is now (with anything saved to it), else the file it came from.
        val now = emu.diskImage()
        val cat = now.takeIf { it.isNotEmpty() }?.let { DiskCatalog.read(profile.family, emu.model, it) }
            ?: currentFile(prefs.currentExt).takeIf { it.exists() }?.let { DiskCatalog.read(profile.family, emu.model, it.readBytes()) }
        if (cat == null) { toast("${Product.NAME} can't read the directory of this kind of disk"); return }
        if (cat.entries.isEmpty()) { toast("The disk ${cat.title.ifBlank { "" }} is empty"); return }
        val labels = cat.entries.map { e -> if (e.command != null) "${e.name}   (${e.kind})" else "${e.name}   (${e.kind}, not runnable)" }
        show(dialog().setTitle(cat.title.ifBlank { "Disk" })
            .setItems(labels.toTypedArray()) { _, which ->
                val e = cat.entries[which]
                val cmd = e.command ?: run { toast("Nothing to type for ${e.name}"); return@setItems }
                val (typist, _) = Typist.plan(cmd, profile, emu.model)
                if (typist == null) { toast("The keyboard can't type that"); return@setItems }
                emu.typist = typist
                toast(cmd.trimEnd().replace("\n", " : "))
            }
            .setNegativeButton("Back") { _, _ -> ui.post { submenu("Tapes, disks and drives", ::mediaItems) } })
    }

    /**
     * Type text into the computer (a BASIC listing, a long command), starting with
     * whatever is on the clipboard. It's typed key by key at full speed.
     */
    private fun typeTextDialog() {
        val clip = (getSystemService(CLIPBOARD_SERVICE) as android.content.ClipboardManager).primaryClip
        val text = if (clip != null && clip.itemCount > 0) clip.getItemAt(0).coerceToText(this)?.toString() ?: "" else ""
        val box = android.widget.EditText(dialogContext()).apply {
            setText(text)
            hint = "Text to type (RETURN at the end of each line)"
            minLines = 3; maxLines = 10
            typeface = android.graphics.Typeface.MONOSPACE
            isSingleLine = false
            inputType = android.text.InputType.TYPE_CLASS_TEXT or android.text.InputType.TYPE_TEXT_FLAG_MULTI_LINE or
                android.text.InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS
        }
        val frame = android.widget.FrameLayout(this).apply { setPadding(48, 16, 48, 0); addView(box) }
        val end = android.widget.CheckBox(this).apply { this.text = "Press RETURN at the end"; isChecked = !text.endsWith("\n") }
        val wrap = android.widget.LinearLayout(this).apply {
            orientation = android.widget.LinearLayout.VERTICAL; addView(frame); addView(end.also { it.setPadding(32, 0, 0, 0) })
        }
        show(dialog().setTitle("Type into the ${profile.familyName}").setView(wrap)
            .setPositiveButton("Type it") { _, _ ->
                var t = box.text.toString()
                if (end.isChecked && !t.endsWith("\n")) t += "\n"
                val (typist, missing) = Typist.plan(t, profile, emu.model)
                if (typist == null) { toast("Nothing there the ${profile.familyName} keyboard can type"); return@setPositiveButton }
                emu.typist = typist
                toast("Typing ${typist.remaining} characters" + if (missing > 0) " ($missing it has no key for left out)" else "")
            }
            .setNegativeButton("Cancel", null))
    }

    private fun modemAddEntry() {
        val box = android.widget.LinearLayout(this).apply { orientation = android.widget.LinearLayout.VERTICAL; setPadding(48, 16, 48, 0) }
        val name = android.widget.EditText(dialogContext()).apply { hint = "Name" }
        val host = android.widget.EditText(dialogContext()).apply { hint = "host:port (e.g. bbs.example.com:23)" }
        box.addView(name); box.addView(host)
        show(dialog().setTitle("Add to the phonebook").setView(box)
            .setPositiveButton("Add") { _, _ ->
                val t = host.text.toString().trim()
                val c = t.lastIndexOf(':')
                val port = if (c > 0) t.substring(c + 1).toIntOrNull() else null
                val h = if (port != null) t.substring(0, c) else t
                if (h.isNotEmpty()) prefs.phonebook = prefs.phonebook + WifiModem.PhonebookEntry(name.text.toString().ifBlank { h }, h, port ?: 23)
                ui.post { submenu("WiFi modem", ::modemItems) }
            }
            .setNegativeButton("Cancel", null))
    }

    private fun modemRemoveEntry() {
        val book = prefs.phonebook
        show(dialog().setTitle("Remove")
            .setItems(book.map { it.name }.toTypedArray()) { _, which -> prefs.phonebook = book.filterIndexed { i, _ -> i != which } }
            .setNegativeButton("Back", null))
    }

    private fun setCrt(on: Boolean) {
        prefs.scanlines = on; prefs.shadowMask = on; prefs.glow = on; prefs.curvedScreen = on
        screen.scanlines = on; screen.mask = on; screen.glow = on; screen.curve = on
        toast(if (on) "CRT effects on" else "Screen effects off")
    }

    private fun chooseAppLook() {
        val all = AppLook.entries
        show(dialog().setTitle("App look")
            .setSingleChoiceItems(all.map { it.label }.toTypedArray(), all.indexOf(prefs.appLook)) { d, which ->
                prefs.appLook = all[which]
                AppLook.current = all[which]
                panel.applyLook()
                d.dismiss()
                ui.post { backToSettings() }
            }
            .setNegativeButton("Back") { _, _ -> ui.post { backToSettings() } })
    }

    private fun chooseKeyStyle() {
        val all = KeyStyle.entries
        show(dialog().setTitle("Keyboard")
            .setSingleChoiceItems(all.map { it.label }.toTypedArray(), all.indexOf(prefs.keyStyle)) { d, which ->
                prefs.keyStyle = all[which]
                panel.setKeyboardLayout(layout)
                d.dismiss()
                ui.post { backToSettings() }
            }
            .setNegativeButton("Back") { _, _ -> ui.post { backToSettings() } })
    }

    private fun chooseMonitor() {
        val all = Monitor.entries
        show(dialog().setTitle("Monitor colour for the ${profile.familyName}")
            .setSingleChoiceItems(all.map { it.label }.toTypedArray(), all.indexOf(prefs.monitor(profile))) { d, which ->
                prefs.setMonitor(profile, all[which])
                screen.monitor = all[which]
                d.dismiss()
            }
            .setNegativeButton("Back", null))
    }

    private fun mediaItems(): List<MenuItem> {
        val items = ArrayList<MenuItem>()
        if (emu.tapeLoaded()) {
            items += MenuItem(if (emu.tapePlaying()) "Stop tape" else "Play tape") { toggleTape() }
            items += MenuItem("Rewind tape") { emu.tapeRewind(); toast("Tape rewound") }
        }
        if (mediaSet.count { it.first.substringAfterLast('.', "").lowercase() in MEDIA } > 1)
            items += MenuItem("Swap disk / tape…") { swapMedia() }
        items += MenuItem("Insert a disk or tape (no restart)…") { insertMedia() }
        if (emu.diskLoaded) items += MenuItem("What's on the disk…") { diskContents() }
        if (emu.diskLoaded) items += MenuItem("Eject disk") { saveModifiedDisk(); emu.diskEject(); toast("Disk ejected") }
        if (emu.floppyDrives() > 1) {
            val f = prefs.drive1Path(profile).takeIf { it.isNotEmpty() }?.let { File(it).name }
            val now = if (emu.driveLoaded(1)) f ?: "a disk" else "empty"
            val name = if (profile === AmigaProfile) "Drive DF1:" else if (profile === BbcProfile) "Drive 1" else "Drive B"
            items += MenuItem("$name: $now") { submenu(name, ::drive1Items) }
        }
        if (profile === AmigaProfile) items += MenuItem("External drive DF1: ${onOff(prefs.amigaDf1)}") {
            prefs.amigaDf1 = !prefs.amigaDf1
            saveModifiedDisk()
            applyFastLoad()
            emu.reset()
            toast(if (prefs.amigaDf1) "DF1: plugged in (reset)" else "DF1: unplugged (reset)")
        }
        if (profile.fileTypes.any { it in TAPE_TYPES }) items += MenuItem("New blank tape (for SAVE)") { newBlankTape() }
        if (profile === PetProfile) items += MenuItem("New blank disk…") { newPetDisk() }
        if (blankKinds().isNotEmpty()) items += MenuItem("New blank disk…") { newBlankDisk() }
        if (profile === RainbowProfile) items += MenuItem("New blank disk (format it with FORMAT A:)") { newRainbowDisk() }
        if (profile === QlProfile) items += MenuItem("New blank cartridge (format it with FORMAT mdv1_name)") { newQlCartridge() }
        if (profile === SpectrumProfile) items += MenuItem("New blank Microdrive cartridge (Interface 1)") { newSpectrumCartridge() }
        if (profile === PcProfile) {
            val hd = prefs.pcHardDisk.takeIf { it.isNotEmpty() && File(it).exists() }?.let { File(it).name } ?: "none"
            items += MenuItem("Hard disk (C:): $hd") { pcHardDiskMenu() }
        }
        if (profile === Pc1512Profile || profile === Pc1640Profile) {
            val hd = hardDiskPath.takeIf { it.isNotEmpty() && File(it).exists() }?.let { File(it).name } ?: "none"
            items += MenuItem("Hard disk (C:): $hd") { pc1512HardDiskMenu() }
        }
        if (profile === ApricotProfile) {
            val hd = prefs.apricotHardDisk.takeIf { it.isNotEmpty() && File(it).exists() }?.let { File(it).name } ?: "none"
            items += MenuItem("Winchester disk: $hd") { apricotHardDiskMenu() }
        }
        if (isIdePc(profile)) {
            val hd = hardDiskPath.takeIf { it.isNotEmpty() && File(it).exists() }?.let { File(it).name } ?: "none"
            items += MenuItem("Hard disk (IDE): $hd") { idePcHardDiskMenu() }
            val cd = cdPath.takeIf { it.isNotEmpty() && File(it).exists() }?.let { File(it).name } ?: "empty"
            items += MenuItem("CD-ROM drive: $cd") { cdMenu() }
        }
        if (profile === BbcProfile) {
            val hd = prefs.bbcHardDisk.takeIf { it.isNotEmpty() && File(it).exists() }?.let { File(it).name } ?: "none"
            items += MenuItem("Winchester (ADFS :0): $hd") { bbcHardDiscMenu() }
        }
        if (profile === ArchimedesProfile) {
            val hd = prefs.archimedesHardDisk.takeIf { it.isNotEmpty() && File(it).exists() }?.let { File(it).name } ?: "none"
            items += MenuItem("Hard disc (:4): $hd") { archimedesHardDiscMenu() }
        }
        if (profile === AmigaProfile) {
            val hd = amigaHardDisk.takeIf { it.isNotEmpty() && File(it).exists() }?.let { File(it).name } ?: "none"
            items += MenuItem("Hard disk (${if (emu.model == 1200) "IDE" else "add-on"}): $hd") { amigaHardDiskMenu() }
        }
        if (profile === Apple2Profile && emu.model != 7) {
            val hd = prefs.apple2HardDisk.takeIf { it.isNotEmpty() && File(it).exists() }?.let { File(it).name } ?: "none"
            items += MenuItem("Hard disk (slot 7): $hd") { apple2HardDiskMenu() }
        }
        if (profile === AtariStProfile) {
            val hd = prefs.stHardDisk.takeIf { it.isNotEmpty() && File(it).exists() }?.let { File(it).name } ?: "none"
            items += MenuItem("Hard disk (ACSI): $hd") { stHardDiskMenu() }
        }
        if (profile === MacProfile && emu.model == 1) {
            val hd = prefs.macHardDisk.takeIf { it.isNotEmpty() && File(it).exists() }?.let { File(it).name } ?: "none"
            items += MenuItem("Hard disk (SCSI): $hd") { macHardDiskMenu() }
        }
        if (profile === LisaProfile) {
            val hd = prefs.lisaHardDisk.takeIf { it.isNotEmpty() && File(it).exists() }?.let { File(it).name } ?: "none"
            items += MenuItem("Hard disk (ProFile): $hd") { lisaHardDiskMenu() }
        }
        if (profile === Apple2gsProfile) {
            val hd = prefs.apple2gsHardDisk.takeIf { it.isNotEmpty() && File(it).exists() }?.let { File(it).name } ?: "none"
            items += MenuItem("Hard disk (SmartPort): $hd") { apple2gsHardDiskMenu() }
        }
        if (profile === C900Profile) {
            val hd = prefs.c900HardDisk.takeIf { it.isNotEmpty() && File(it).exists() }?.let { File(it).name } ?: "none"
            items += MenuItem("Hard disc: $hd") { c900HardDiskMenu() }
        }
        if (profile === M20Profile) {
            val hd = prefs.m20HardDisk.takeIf { it.isNotEmpty() && File(it).exists() }?.let { File(it).name } ?: "none"
            items += MenuItem("Hard disc: $hd") { m20HardDiskMenu() }
        }
        if (profile === TriplexProfile) {
            val hd = prefs.triplexHardDisk.takeIf { it.isNotEmpty() && File(it).exists() }?.let { File(it).name } ?: "none"
            items += MenuItem("Hard disc: $hd") { triplexHardDiskMenu() }
        }
        if (profile === PlexusProfile) {
            val hd = prefs.plexusHardDisk.takeIf { it.isNotEmpty() && File(it).exists() }?.let { File(it).name } ?: "none"
            items += MenuItem("Hard disk: $hd") { plexusHardDiskMenu() }
        }
        if (profile === C64Profile || profile === Vic20Profile) {
            items += MenuItem("Disk drive: ${if (prefs.trueDrive) "real 1541" else "fast virtual"}") { choose1541() }
        }
        if (profile.fileTypes.any { it in TAPE_TYPES }) {
            items += MenuItem("Fast tape loading: ${onOff(prefs.fastLoad)}", stay = true) {
                prefs.fastLoad = !prefs.fastLoad
                applyFastLoad()
            }
        }
        items += printerItems()
        return items
    }

    // ---- the printer: what the computer has printed, printed for real, or saved as a PDF or text
    private fun printerItems(): List<MenuItem> {
        if (!emu.hasPrinter) return emptyList()
        val pages = emu.printerPages
        if (pages == 0) return listOf(MenuItem("Printer: nothing printed yet") { toast("Print from the computer, then come back here") })
        val n = if (pages == 1) "1 page" else "$pages pages"
        return listOf(
            MenuItem("Print the printout ($n)…") { printPrintout() },
            MenuItem("Save the printout as a PDF") { savePrintout(false) },
            MenuItem("Save the printout as text") { savePrintout(true) },
            MenuItem("Tear off the printout (start a new one)") { emu.printerClear(); toast("New paper in the printer") })
    }

    private fun printoutName(): String =
        "${profile.familyName} printout " + java.text.SimpleDateFormat("yyyy-MM-dd HHmmss", java.util.Locale.UK).format(java.util.Date())

    private fun savePrintout(text: Boolean) {
        withStorageAccess {
            try {
                val folder = profile.familyName.replace(Regex("[^A-Za-z0-9+ -]"), "").trim()
                val base = File(Storage.root, "$folder/Printouts")
                val dir = if (Storage.ready() && (base.isDirectory || base.mkdirs())) base else File(filesDir, "printouts").apply { mkdirs() }
                val f = File(dir, printoutName() + if (text) ".txt" else ".pdf")
                if (text) f.writeText(emu.printerText()) else f.writeBytes(emu.printerPdf())
                toast("Saved ${f.name} in $folder/Printouts")
            } catch (e: Exception) {
                toast("Couldn't save the printout: ${e.message}")
            }
        }
    }

    private fun printPrintout() {
        val pdf = emu.printerPdf()
        val name = printoutName()
        val pm = getSystemService(PRINT_SERVICE) as android.print.PrintManager
        pm.print(name, object : android.print.PrintDocumentAdapter() {
            override fun onLayout(old: android.print.PrintAttributes?, new: android.print.PrintAttributes, cancel: android.os.CancellationSignal?,
                                  cb: android.print.PrintDocumentAdapter.LayoutResultCallback, extras: Bundle?) {
                if (cancel?.isCanceled == true) { cb.onLayoutCancelled(); return }
                cb.onLayoutFinished(android.print.PrintDocumentInfo.Builder("$name.pdf")
                    .setContentType(android.print.PrintDocumentInfo.CONTENT_TYPE_DOCUMENT).build(), true)
            }
            override fun onWrite(pages: Array<out android.print.PageRange>, dest: android.os.ParcelFileDescriptor,
                                 cancel: android.os.CancellationSignal?, cb: android.print.PrintDocumentAdapter.WriteResultCallback) {
                try {
                    java.io.FileOutputStream(dest.fileDescriptor).use { it.write(pdf) }
                    cb.onWriteFinished(arrayOf(android.print.PageRange.ALL_PAGES))
                } catch (e: Exception) { cb.onWriteFailed(e.message) }
            }
        }, android.print.PrintAttributes.Builder().setMediaSize(android.print.PrintAttributes.MediaSize.ISO_A4).build())
    }

    private fun computerItems(): List<MenuItem> {
        val items = ArrayList<MenuItem>()
        if (profile === C64Profile) items += MenuItem("ROMs: ${if (c64OriginalRoms() != null) "your own" else if (prefs.c64FreeRoms) "Open ROMs" else "built in"}") { chooseC64Roms() }
        items += MenuItem("ROM files…") { romFilesMenu() }
        if (profile === Apple2Profile) items += MenuItem("Apple //c ROM…") { chooseApple2cRom() }
        if (profile === PcProfile) items += MenuItem("Turbo: ${cpuSpeedName(prefs.cpuKhz(profile, emu.model))}") { chooseCpuSpeed() }
        if (profile === PentiumProfile) {
            items += MenuItem("Processor speed: ${prefs.pentiumMhz} MHz") {
                choosePentium("Processor speed", PentiumProfile.SPEEDS, "MHz", prefs.pentiumMhz) { prefs.pentiumMhz = it }
            }
            items += MenuItem("Memory: ${prefs.pentiumRam} MB") {
                choosePentium("Memory", PentiumProfile.MEMORY, "MB", prefs.pentiumRam) { prefs.pentiumRam = it }
            }
            if (emu.getOption(NativeMachine.OPT_VOODOO) >= 0) items += MenuItem("3dfx Voodoo card: ${onOff(prefs.pentiumVoodoo)}") {
                confirm("${if (prefs.pentiumVoodoo) "Take the 3dfx Voodoo card out" else "Fit the 3dfx Voodoo card"}? The computer restarts.") {
                    prefs.pentiumVoodoo = !prefs.pentiumVoodoo
                    applyPentium()
                    emu.reset()
                }
            }
        }
        if (profile === IMacProfile) {
            items += MenuItem("Processor speed: ${prefs.imacMhz} MHz") {
                choosePentium("Processor speed", IMacProfile.SPEEDS, "MHz", prefs.imacMhz) { prefs.imacMhz = it }
            }
            items += MenuItem("Memory: ${prefs.imacRam} MB") {
                choosePentium("Memory", IMacProfile.MEMORY, "MB", prefs.imacRam) { prefs.imacRam = it }
            }
        }
        if (profile.hasTvStandard) {
            val ntsc = emu.getOption(NativeMachine.OPT_VIDEO) == 1
            items += MenuItem("TV standard: ${if (ntsc) "NTSC (60 Hz)" else "PAL (50 Hz)"}") {
                confirm("Switch to ${if (ntsc) "PAL (50 Hz, European)" else "NTSC (60 Hz, American)"}? The computer restarts.") {
                    prefs.setNtsc(profile, !ntsc)
                    emu.setOptionValue(NativeMachine.OPT_VIDEO, if (!ntsc) 1 else 0)
                    matchRefreshRate()
                }
            }
        }
        return items + expansionItems()
    }

    /** What plugs into the computer: second processors, the Teletext Adapter, sideways ROMs, Econet. */
    private fun expansionItems(): List<MenuItem> {
        val items = ArrayList<MenuItem>()
        if (profile === BbcProfile && emu.getOption(NativeMachine.OPT_SECOND_PROCESSOR) >= 0)
            items += MenuItem("Second Processor: ${COPRO_NAMES[emu.getOption(NativeMachine.OPT_SECOND_PROCESSOR).coerceIn(0, 7)]}") {
                submenu("Second Processor", ::coproItems)
            }
        if (profile === BbcProfile && emu.getOption(NativeMachine.OPT_TELETEXT) >= 0) {
            items += MenuItem("Teletext Adapter: ${onOff(prefs.bbcTeletext)}") {
                prefs.bbcTeletext = !prefs.bbcTeletext
                saveModifiedDisk()
                emu.setOptionValue(NativeMachine.OPT_TELETEXT, if (prefs.bbcTeletext) 1 else 0)
                applyTeletextServices(fetch = true)
                toast(if (prefs.bbcTeletext) "Teletext Adapter fitted (reset): choose a service under Teletext channels, then *TELETEXT" else "Teletext Adapter removed (reset)")
            }
            if (prefs.bbcTeletext) {
                val tuned = (0..3).count { prefs.teletextChannel(it).isNotEmpty() }
                items += MenuItem("Teletext channels: " + if (tuned == 0) "none" else "$tuned tuned") { teletextChannelsMenu() }
                items += MenuItem("Teletext server: ${prefs.teletextServer.ifEmpty { "none" }}") { teletextServerDialog() }
            }
        }
        if (profile === BbcProfile) items += MenuItem("Sideways ROMs: ${sidewaysRoms().count { swSetting(it).first }} on…") { sidewaysRomMenu() }
        if (profile === BbcProfile && emu.getOption(NativeMachine.OPT_MUSIC5000) >= 0)
            items += MenuItem("Music 5000: ${onOff(prefs.bbcMusic5000)}") {
                prefs.bbcMusic5000 = !prefs.bbcMusic5000
                emu.setOptionValue(NativeMachine.OPT_MUSIC5000, if (prefs.bbcMusic5000) 1 else 0)
                toast(if (prefs.bbcMusic5000) "Music 5000 fitted on the 1 MHz bus" else "Music 5000 removed")
            }
        if (profile === BbcProfile && emu.getOption(NativeMachine.OPT_FDC_8271) >= 0)
            items += MenuItem("Disc interface: " + if (prefs.bbc8271) "8271 (the original)" else "1770") {
                prefs.bbc8271 = !prefs.bbc8271
                saveModifiedDisk()
                emu.setOptionValue(NativeMachine.OPT_FDC_8271, if (prefs.bbc8271) 1 else 0)
                toast(if (prefs.bbc8271) "The original 8271 disc interface, with Acorn's DFS for it (reset)" else "The 1770 disc interface, with DFS 2.26 (reset)")
            }
        if (profile === ElectronProfile && emu.getOption(NativeMachine.OPT_ELK_ADFS) >= 0)
            items += MenuItem("Plus 3 ADFS: ${ELK_ADFS[prefs.elkAdfs.coerceIn(0, 2)]}…") {
                show(dialog().setTitle("Plus 3 ADFS").setItems(ELK_ADFS) { _, i ->
                    prefs.elkAdfs = i
                    saveModifiedDisk()
                    emu.setOptionValue(NativeMachine.OPT_ELK_ADFS, i)
                    toast("${ELK_ADFS[i]} (reset)")
                })
            }
        if (profile === ElectronProfile && emu.getOption(NativeMachine.OPT_ELK_DFS) >= 0)
            items += MenuItem("Plus 3 DFS: ${ELK_DFS[prefs.elkDfs.coerceIn(0, 1)]}…") {
                show(dialog().setTitle("Plus 3 DFS").setItems(ELK_DFS) { _, i ->
                    prefs.elkDfs = i
                    saveModifiedDisk()
                    emu.setOptionValue(NativeMachine.OPT_ELK_DFS, i)
                    toast("${ELK_DFS[i]} (reset)")
                })
            }
        if (profile === AltairProfile)
            items += MenuItem("VDM-1 display: " + if (prefs.altairVdm1) "on, at CC00h" else "off (the terminal)") {
                prefs.altairVdm1 = !prefs.altairVdm1
                emu.setOptionValue(NativeMachine.OPT_VDM1, if (prefs.altairVdm1) 1 else 0)
                toast(if (prefs.altairVdm1) "The VDM-1's screen shows in place of the terminal: its 1K at CC00h" else "The terminal again")
            }
        if (profile === BbcProfile && emu.getOption(NativeMachine.OPT_SIDEWAYS_RAM) >= 0)
            items += MenuItem("Sideways RAM: " + if (prefs.bbcSidewaysRam) "64K, banks 4-7" else "none") {
                prefs.bbcSidewaysRam = !prefs.bbcSidewaysRam
                restartMachine()
                toast(if (prefs.bbcSidewaysRam) "Sideways RAM fitted: 64K in banks 4-7 (*SRLOAD with DFS 2.26)" else "Sideways RAM removed")
            }
        if (profile === BbcProfile || profile === AtomProfile || profile === ArchimedesProfile) {
            val st = prefs.econetStation(profile.family)
            items += MenuItem("Econet: " + (if (st == 0) "off" else "station $st") + "…") { econetMenu() }
        }
        return items
    }

    private fun controlItems(): List<MenuItem> {
        val items = ArrayList<MenuItem>()
        if (profile.joystickTypes.isNotEmpty()) items += MenuItem("Joystick: ${prefs.joystick(profile).label}") { chooseJoystick() }
        if (profile.joystickPorts.isNotEmpty()) items += MenuItem("Joystick port: ${prefs.joyPort}", stay = true) {
            prefs.joyPort = if (prefs.joyPort == 2) 1 else 2
            applyFastLoad()
        }
        if (profile.hasMouse) {
            items += MenuItem("Trackpad instead of the keyboard: ${onOff(prefs.trackpad(profile))}", stay = true) { toggleTrackpad() }
            items += MenuItem("Controls move: ${if (prefs.stickMouse(profile)) "the mouse" else "the joystick"}", stay = true) { toggleStickMouse() }
        }
        items += MenuItem("Button mapping…") { showButtonMapping() }
        if (profile.classicLayoutFor(emu.model) != null) {
            items += MenuItem("Keyboard: ${if (prefs.classicKeyboard(profile)) "classic layout" else "big keys"}", stay = true) { switchKeyboardLayout() }
        }
        if (!dualScreen) items += MenuItem(if (keysUp) "Hide keyboard" else "Show keyboard") { setKeyboardShown(!keysUp) }
        return items
    }

    private fun displayItems(): List<MenuItem> {
        val items = ArrayList<MenuItem>()
        items += MenuItem("Screen size: ${prefs.scale.label}") { chooseScale() }
        items += MenuItem("Border: ${if (prefs.borderless) "hidden" else "shown"}", stay = true) {
            prefs.borderless = !prefs.borderless
            screen.borderless = prefs.borderless
        }
        items += MenuItem("Scanlines: ${onOff(prefs.scanlines)}", stay = true) {
            prefs.scanlines = !prefs.scanlines
            screen.scanlines = prefs.scanlines
        }
        items += MenuItem("Shadow mask: ${onOff(prefs.shadowMask)}", stay = true) {
            prefs.shadowMask = !prefs.shadowMask
            screen.mask = prefs.shadowMask
        }
        items += MenuItem("Glow: ${onOff(prefs.glow)}", stay = true) {
            prefs.glow = !prefs.glow
            screen.glow = prefs.glow
        }
        items += MenuItem("Curved screen: ${onOff(prefs.curvedScreen)}", stay = true) {
            prefs.curvedScreen = !prefs.curvedScreen
            screen.curve = prefs.curvedScreen
        }
        items += MenuItem("Monitor colour: ${prefs.monitor(profile).label}") { chooseMonitor() }
        items += MenuItem("Flicker reduction: ${onOff(prefs.blend(profile))}", stay = true) {
            prefs.setBlend(profile, !prefs.blend(profile))
            emu.blendFrames = prefs.blend(profile)
        }
        if (dualScreen) items += MenuItem("Swap screens") { swapScreens() }
        currentGameFile?.let { g ->
            items += MenuItem("Use this screen as the game's picture") { saveShot(g); toast("Picture saved for ${g.name}") }
        }
        return items
    }

    // ---- ROM files: the user's own file, else the bundled one, else a free
    // replacement; a missing ROM becomes zeros of the usual size so the
    // machine still starts, and the user is told which files it needs.
    private fun userRomDir() = File(filesDir, "roms").apply { mkdirs() }
    private fun userRom(name: String) = File(userRomDir(), name)
    private fun assetOrNull(name: String): ByteArray? =
        try { assets.open("roms/$name").use { it.readBytes() } } catch (e: java.io.IOException) { null }
    private val missingRoms = LinkedHashSet<String>()

    // Files that may not be in this build: an asset if present, else a clear error.
    private fun hasAsset(path: String) =
        runCatching { assets.open(path).close(); true }.getOrDefault(false)
    private fun bundled(path: String): ByteArray =
        try { assets.open(path).use { it.readBytes() } }
        catch (e: java.io.IOException) { throw IllegalStateException("${path.substringAfterLast('/')} isn't included in this version of ${Product.NAME}") }
    private fun blankKinds() = BlankDisks.kindsFor(profile).filter { k -> k.asset?.let { hasAsset(it) } ?: true }

    private fun asset(name: String): ByteArray {
        userRom(name).takeIf { it.isFile }?.let { return fitRom(name, it.readBytes()) }
        assetOrNull(name)?.let { return fitRom(name, it) }
        FREE_ROMS[name]?.let { f -> assetOrNull(f)?.let { return it } }
        if (name !in OPTIONAL_ROMS) missingRoms += name
        return ByteArray(ROM_SIZES[name] ?: 0)
    }

    /**
     * A ROM file of another size than its place in the machine's ROMs is made
     * to fit, so the ROMs after it stay where they belong: a smaller one that
     * divides the size is repeated (an 8K DFS in a 16K socket, as the hardware
     * sees it), anything else is padded or cut.
     */
    private fun fitRom(name: String, b: ByteArray): ByteArray {
        val size = ROM_SIZES[name] ?: return b
        if (b.size == size || b.isEmpty()) return b
        if (b.size < size && size % b.size == 0) return ByteArray(size) { b[it % b.size] }
        return b.copyOf(size)
    }

    private enum class RomSource { YOURS, BUILT_IN, FREE, MISSING }
    private fun romSource(name: String) = when {
        userRom(name).isFile -> RomSource.YOURS
        assets.list("roms")?.contains(name) == true -> RomSource.BUILT_IN
        FREE_ROMS[name]?.let { assets.list("roms")?.contains(it) } == true -> RomSource.FREE
        else -> RomSource.MISSING
    }

    /** Whether a model needs a ROM to start: the Pentagon's only on the Pentagon; on
     *  the BBC each model's own (Teletext, ADFS, networks and second processors
     *  only once they're chosen). The desktop's romUsedBy says the same. */
    private fun romUsedBy(p: MachineProfile, model: Int, name: String): Boolean = when {
        p === SpectrumProfile && name in setOf("spectrum-pentagon.rom", "spectrum-trdos.rom") -> model == 5
        p === BbcProfile -> name in when (model) {
            3, 4 -> setOf("bbcbplus-mos200.rom", "bbc-basic2.rom", "bbc-dfs226.rom")
            128 -> setOf("bbcmaster-mos320.rom")
            129 -> setOf("bbcmc-mos510.rom")
            6 -> setOf("bbc-os12.rom", "bbc-basic2.rom", "bbc-dfs226.rom", "bbctorch-cccp102.rom", "bbctorch-mcp121abw.rom")
            5 -> setOf("bbc-pandora200.rom", "bbcabc-mos200.rom")
            else -> setOf("bbc-os12.rom", "bbc-basic2.rom", "bbc-dfs226.rom")
        }
        else -> true
    }

    /** After a machine starts: say which ROM files it still needs. */
    private fun reportMissingRoms(p: MachineProfile, model: Int) {
        // ROMs only some models use (the Pentagon's) matter only on those models
        val needed = missingRoms.filter { romUsedBy(p, model, it) }
        missingRoms.clear()
        if (needed.isEmpty()) return
        val names = needed.joinToString("\n") { "• $it" }
        window.decorView.post {
            show(dialog().setTitle("${p.familyName}: ROM files needed")
                .setMessage("This computer needs these ROM files, which aren't included:\n\n$names\n\n" +
                    "Add your own copies in ${p.familyName} settings → ROM files.")
                .setPositiveButton("ROM files…") { _, _ -> romFilesMenu() }
                .setNegativeButton("Later", null))
        }
    }

    private fun romFilesMenu() {
        val p = profile
        val label = mapOf(RomSource.YOURS to "your file", RomSource.BUILT_IN to "built in",
            RomSource.FREE to "free replacement", RomSource.MISSING to "MISSING")
        val names = p.roms
        val items = names.map { "$it: ${label[romSource(it)]}" }.toTypedArray()
        show(dialog().setTitle("${p.familyName} ROM files")
            .setItems(items) { _, which -> romFileOptions(names[which]) }
            .setNegativeButton("Back", null))
    }

    private fun romFileOptions(name: String) {
        val mine = userRom(name).isFile
        val size = ROM_SIZES[name]
        val opts = arrayListOf("Use my own file…")
        if (mine) opts += "Remove my file"
        show(dialog().setTitle(name + (size?.let { " (usually ${it / 1024}K)" } ?: ""))
            .setItems(opts.toTypedArray()) { _, which ->
                if (which == 0) browseFiles("Choose the file for $name") { files ->
                    val f = files.firstOrNull() ?: return@browseFiles
                    val bytes = f.readBytes()
                    if (size != null && bytes.size != size) {
                        show(dialog().setTitle("Different size")
                            .setMessage("$name is usually $size bytes; ${f.name} is ${bytes.size}. Use it anyway?")
                            .setPositiveButton("Use it") { _, _ -> installRom(name, bytes) }
                            .setNegativeButton("Cancel", null))
                    } else installRom(name, bytes)
                } else {
                    userRom(name).delete()
                    restartMachine()
                    toast("Removed your $name")
                }
            })
    }

    // ------------------------------------------------------------ PC turbo

    private fun cpuSpeedName(khz: Int) = if (khz == 0) "off (4.77 MHz)" else "%.2f MHz".format(khz / 1000f).replace(".00", "")

    /**
     * The turbo switch of the XT clones (and the Tandy 1000 SX's 7.16 MHz): only the
     * processor speeds up; the timer, sound and screen keep their real speed.
     */
    private fun chooseCpuSpeed() {
        val speeds = if (emu.model == 2) intArrayOf(0, 7160, 10000) else intArrayOf(0, 8000, 10000)
        val labels = speeds.map { cpuSpeedName(it) + if (it == 7160) " (the SX's own fast mode)" else "" }
        show(dialog().setTitle("Processor speed (${profile.modelName(emu.model)})")
            .setItems(labels.toTypedArray()) { _, which ->
                prefs.setCpuKhz(profile, emu.model, speeds[which])
                emu.setOptionValue(NativeMachine.OPT_CPU_KHZ, speeds[which])
                toast("Turbo: ${cpuSpeedName(speeds[which])}")
            }
            .setNegativeButton("Back") { _, _ -> ui.post { submenu("${profile.familyName} settings", ::computerItems) } })
    }

    // ------------------------------------------------------------ Pentium PC

    /** Another processor speed or amount of memory: chosen from [values], then a restart, as with a real one. */
    private fun choosePentium(title: String, values: IntArray, unit: String, now: Int, set: (Int) -> Unit) {
        show(dialog().setTitle("$title (the computer restarts)")
            .setItems(values.map { "${if (it == now) "✓ " else ""}$it $unit" }.toTypedArray()) { _, which ->
                if (values[which] == now) return@setItems
                saveHardDisk(sync = true)
                set(values[which])
                applyPentium()
                emu.reset()
                toast("$title: ${values[which]} $unit")
            }
            .setNegativeButton("Back") { _, _ -> ui.post { submenu("${profile.familyName} settings", ::computerItems) } })
    }

    private fun applyPentium() {
        if (profile === IMacProfile) {
            emu.setOptionValue(NativeMachine.OPT_CPU_KHZ, prefs.imacMhz * 1000)
            emu.setOptionValue(NativeMachine.OPT_RAM_MB, prefs.imacRam)
            return
        }
        emu.setOptionValue(NativeMachine.OPT_VOODOO, if (prefs.pentiumVoodoo) 1 else 0)
        emu.setOptionValue(NativeMachine.OPT_CPU_KHZ, prefs.pentiumMhz * 1000)
        emu.setOptionValue(NativeMachine.OPT_RAM_MB, prefs.pentiumRam)      // (a restart, if that's a change)
    }

    // ------------------------------------------------------------ BBC sideways ROMs

    private fun sidewaysDir() = File(filesDir, "sideways").apply { mkdirs() }
    private fun sidewaysRoms(): List<File> = sidewaysDir().listFiles()?.filter { it.isFile }?.sortedBy { it.name } ?: emptyList()

    // Each ROM's switch and socket, a line each: file name, on (1 or 0), socket (-1 = the highest free).
    private fun swConfig() = File(filesDir, "sideways.cfg")
    private fun swSettings(): Map<String, Pair<Boolean, Int>> =
        (if (swConfig().isFile) swConfig().readLines() else emptyList()).mapNotNull { l ->
            val p = l.split('\t'); if (p.size < 3) null else p[0] to Pair(p[1] != "0", p[2].toIntOrNull() ?: -1)
        }.toMap()
    private fun swSetting(f: File) = swSettings()[f.name] ?: Pair(true, -1)
    private fun setSwSetting(f: File, on: Boolean, socket: Int) {
        val m = swSettings().toMutableMap()
        m[f.name] = Pair(on, socket)
        val names = sidewaysRoms().map { it.name }.toSet()
        swConfig().writeText(m.filterKeys { it in names }.entries.joinToString("") { "${it.key}\t${if (it.value.first) 1 else 0}\t${it.value.second}\n" })
    }

    /** The banks that are RAM on the BBC as it is now. */
    private fun ramBanks(): Set<Int> = when (emu.model) {
        128, 129 -> (4..7).toSet()
        4 -> setOf(0, 1, 12, 13)
        else -> if (emu.getOption(NativeMachine.OPT_SIDEWAYS_RAM) == 1) (4..7).toSet() else emptySet()
    }

    private fun socketName(s: Int): String {
        if (s < 0) return "the highest free socket"
        if (s in ramBanks()) return "sideways RAM bank $s"
        val master = emu.model == 128 || emu.model == 129
        val what = if (master) when (s) { in 9..15 -> " (the Master's own ROMs)"; 8 -> " (the network ROM)"; else -> "" }
            else when (s) { 15 -> " (BASIC)"; 14 -> " (the DFS)"; 13 -> " (ADFS, with a hard disc)"; 12 -> " (the network ROM, with Econet)"; else -> "" }
        return "socket $s$what"
    }

    /**
     * Fit the user's sideways ROMs that are switched on: the ones given a socket
     * first (a RAM bank takes the ROM's image), the rest in the highest free
     * sockets; then start the BBC again so the OS finds them.
     */
    private fun applySidewaysRoms() {
        if (profile !== BbcProfile) return
        val roms = sidewaysRoms().map { it to swSetting(it) }.filter { it.second.first }
        if (roms.isEmpty()) return
        for ((f, s) in roms.sortedBy { if (it.second.second >= 0) 0 else 1 }) {
            emu.setOptionValue(NativeMachine.OPT_ROM_SOCKET, s.second)
            emu.load(f.readBytes(), "rom", false)?.let { toast("${f.name.substringAfter('-')}: $it") }
        }
        emu.reset()
    }

    // ---- Econet

    /** Where the built-in Econet file server's files live: KilobyteDuo/Econet. */
    private fun econetDir(): File {
        val ext = File(Storage.root, "Econet")
        return if (Storage.ready() && (ext.isDirectory || ext.mkdirs())) ext
            else File(filesDir, "econet").apply { mkdirs() }
    }

    /** Fit (or take out) the Econet module, and start or stop the file server. */
    private fun hasEconet(p: MachineProfile) = p === BbcProfile || p === AtomProfile || p === ArchimedesProfile

    private var enetRunning = ""
    private var enetConsole = false

    private fun enetOn() = profile === BbcProfile && prefs.bbcEconet != 0 && prefs.enetServer &&
        prefs.enetDisk.isNotEmpty() && File(prefs.enetDisk).exists()

    /** Start, keep or stop the E-Net server BBC (it restarts only when its disc changes). */
    private fun applyEnet() {
        val want = if (enetOn()) prefs.enetDisk else ""
        if (want == enetRunning) return
        enetConsole = false
        if (want.isEmpty()) { NativeMachine.nEnetServer(null, null, null, 0); enetRunning = ""; return }
        val r = NativeMachine.nEnetServer(romsFor(BbcProfile), asset("amcom-wfs634b.rom"), want, 254)
        enetRunning = if (r == 0) want else ""
        if (r != 0) toast("Couldn't open the E-Net server's Winchester")
    }

    private var mdfsRunning = ""

    private fun mdfsRom() = userRom(MDFS_ROM)
    private fun mdfsOn() = hasEconet(profile) && prefs.econetStation(profile.family) != 0 && prefs.mdfsServer &&
        mdfsRom().isFile && prefs.mdfsDisc.isNotEmpty() && File(prefs.mdfsDisc).isFile

    private var mdfsUtility = false

    private fun mdfsHdFile() = prefs.mdfsHd.takeIf { it.isNotEmpty() && File(it).isFile }

    /** Start, keep or stop the SJ MDFS box (it restarts when its discs or mode change). */
    private fun applyMdfs() {
        val hd = mdfsHdFile()
        val want = if (mdfsOn() && !enetOn()) "${prefs.mdfsDisc}|${hd ?: ""}|$mdfsUtility" else ""
        if (want == mdfsRunning) return
        if (want.isEmpty()) { NativeMachine.nMdfsServer(null, null, null, null, null, false); mdfsRunning = ""; return }
        val disc = File(prefs.mdfsDisc)
        val printer = File(disc.parentFile, disc.nameWithoutExtension + " printer.txt")
        val settings = File(disc.parentFile, disc.nameWithoutExtension + " settings.bin")
        val r = NativeMachine.nMdfsServer(mdfsRom().readBytes(), disc.absolutePath, printer.absolutePath, hd, settings.absolutePath, mdfsUtility)
        mdfsRunning = if (r == 0) want else ""
        if (r == 1) toast("Couldn't read the MDFS system floppy")
        if (r == 2) toast("$MDFS_ROM should be the 8K MDFS boot ROM")
        if (r == 3) toast("Couldn't read the MDFS hard disc")
    }

    private fun applyEconet() {
        val st = if (hasEconet(profile)) prefs.econetStation(profile.family) else 0
        // The file servers (the built-in one, E-Net, MDFS) are the RetroBeeb Server app's
        // job now: stations reach one over AUN.
        if (enetRunning.isNotEmpty()) { NativeMachine.nEnetServer(null, null, null, 0); enetRunning = "" }
        if (mdfsRunning.isNotEmpty()) { NativeMachine.nMdfsServer(null, null, null, null, null, false); mdfsRunning = "" }
        NativeMachine.nEconetServe(null)
        if (st != 0 && prefs.aunOn) {
            if (!NativeMachine.nEconetAun(prefs.aunPort, st, 0, prefs.aunHosts))
                toast("Couldn't open UDP port ${prefs.aunPort} for AUN")
        } else NativeMachine.nEconetAun(0, 0, 0, null)
        if (!hasEconet(profile)) return
        if (profile === BbcProfile) emu.setOptionValue(NativeMachine.OPT_ECONET_ROM, prefs.bbcEconetRom)
        emu.setOptionValue(NativeMachine.OPT_ECONET, st)
    }

    private fun econetMenu() {
        val fam = profile.family
        val st = prefs.econetStation(fam)
        val items = ArrayList<String>()
        val actions = ArrayList<() -> Unit>()
        fun add(label: String, action: () -> Unit) { items += label; actions += action }
        val how = when (profile) {
            ArchimedesProfile -> "type *Net then *I am <name> (or use the Net icon)"
            AtomProfile -> "it needs the Atom NFS ROM (ROM files → atom-nfs.rom)"
            else -> "type *NET then *I AM <name>"
        }
        add(if (st == 0) "Fit the Econet module (station 1)" else "Take the Econet module out") {
            prefs.setEconetStation(fam, if (st == 0) 1 else 0)
            applyEconet()
            toast(if (st == 0) "Econet station 1: $how" else "Econet module taken out")
        }
        add("Station number: " + (if (st == 0) "—" else "$st") + "…") {
            val numbers = (1..32).toList() + listOf(50, 100, 101, 127, 200, 253)
            show(dialog().setTitle("Station number").setItems(numbers.map { "Station $it" }.toTypedArray()) { _, i ->
                prefs.setEconetStation(fam, numbers[i])
                applyEconet()
                toast("This computer is Econet station ${numbers[i]}")
            })
        }
        add("Connect over the internet (AUN, UDP port ${prefs.aunPort}): " + onOff(prefs.aunOn)) {
            prefs.aunOn = !prefs.aunOn
            applyEconet()
            toast(if (prefs.aunOn) "AUN on: other stations reach this one on UDP port ${prefs.aunPort}" else "AUN off")
        }
        add("File server and other stations (AUN)…") { aunHostsDialog() }
        if (profile === BbcProfile) {
            add("Network ROM: " + (if (prefs.bbcEconetRom == 0) "Acorn NFS / ANFS" else "Amcom E-Net client") + "…") {
                val roms = arrayOf("Acorn NFS (Model B: DNFS 3.60) / ANFS 4.25 (Master)", "Amcom E-Net client (6.14B / 6.23M)")
                show(dialog().setTitle("Network ROM").setItems(roms) { _, i ->
                    prefs.bbcEconetRom = i
                    applyEconet()
                    toast(if (i == 0) "Using Acorn's network ROM" else "Using Amcom's E-Net client (it needs an E-Net file server)")
                })
            }
        }
        // (File servers are the RetroBeeb Server's job now: connect to one over AUN.)
        show(dialog().setTitle("Econet").setItems(items.toTypedArray()) { _, which -> actions[which]() }
            .setNegativeButton("Back") { _, _ -> if (!Product.RETROBEEB) ui.post { submenu("${profile.familyName} settings", ::computerItems) } })
    }

    /**
     * SJ Research's MDFS: the server box itself (a Z80 with its own boot ROM),
     * running SJ's file server software from its 800K system floppy.
     */
    private fun mdfsMenu() {
        val disc = prefs.mdfsDisc.takeIf { it.isNotEmpty() && File(it).isFile }?.let { File(it).name } ?: "none"
        val hd = mdfsHdFile()?.let { File(it).name } ?: "none"
        val items = ArrayList<String>()
        val actions = ArrayList<() -> Unit>()
        fun add(label: String, action: () -> Unit) { items += label; actions += action }
        add(if (prefs.mdfsServer) "Turn the MDFS server off" else "Turn the MDFS server on") {
            if (prefs.mdfsServer) { prefs.mdfsServer = false; mdfsUtility = false; applyEconet(); toast("MDFS server off") }
            else if (mdfsReady()) { mdfsUtility = false; startMdfs() }
        }
        add("Boot ROM ($MDFS_ROM): " + (if (mdfsRom().isFile) "yours" else "MISSING") + "…") { mdfsRomPick() }
        add("System floppy: $disc…") { mdfsDiscPick() }
        add("Hard disc (SCSI): $hd…") { mdfsHdMenu() }
        add("Utility mode: SJ's menu on the serial port") {
            if (!mdfsReady()) return@add
            mdfsUtility = true
            startMdfs(quiet = true)
            mdfsTerminal()
        }
        if (mdfsUtility && mdfsRunning.isNotEmpty())
            add("Restart it as the file server") { mdfsUtility = false; startMdfs() }
        if (mdfsRunning.isNotEmpty()) add("Serial terminal…") { mdfsTerminal() }
        show(dialog().setTitle("SJ Research MDFS").setItems(items.toTypedArray()) { _, which -> actions[which]() }
            .setNegativeButton("Back") { _, _ -> ui.post { econetMenu() } })
    }

    /** The ROM and system floppy are there (asking for them if not). */
    private fun mdfsReady(): Boolean {
        if (!mdfsRom().isFile) { toast("First give it the MDFS boot ROM"); mdfsRomPick(); return false }
        if (prefs.mdfsDisc.isEmpty() || !File(prefs.mdfsDisc).isFile) { mdfsDiscPick(); return false }
        return true
    }

    private fun mdfsHdMenu() {
        val sizes = listOf(20, 40, 60)
        val items = sizes.map { "Make a new $it MB hard disc" } + listOf("Use a hard disc image…", "No hard disc")
        show(dialog().setTitle("MDFS hard disc (SCSI ID 0)").setItems(items.toTypedArray()) { _, i ->
            when {
                i < sizes.size -> newMdfsHd(sizes[i])
                i == sizes.size -> browseFiles("MDFS hard disc image") { files ->
                    val f = files.firstOrNull() ?: return@browseFiles
                    if (f.length() < 1024 * 1024) { error("${f.name} is too small for a hard disc"); return@browseFiles }
                    withStorageAccess { prefs.mdfsHd = f.absolutePath; applyEconet(); toast("MDFS hard disc: ${f.name}") }
                }
                else -> { prefs.mdfsHd = ""; applyEconet(); toast("No MDFS hard disc") }
            }
        }.setNegativeButton("Back") { _, _ -> ui.post { mdfsMenu() } })
    }

    /** A blank hard disc next to the system floppy, then utility mode to format it. */
    private fun newMdfsHd(mb: Int) {
        if (!mdfsReady()) return
        val dir = File(prefs.mdfsDisc).parentFile ?: return
        var f = File(dir, "MDFS hard disc $mb MB.img")
        var n = 2
        while (f.exists()) f = File(dir, "MDFS hard disc $mb MB ($n).img").also { n++ }
        toast("Making a $mb MB hard disc…")
        Thread {
            val ok = try {
                f.outputStream().use { out -> val z = ByteArray(1 shl 20); repeat(mb) { out.write(z) } }
                true
            } catch (e: Exception) { false }
            ui.post {
                if (!ok) { f.delete(); toast("Couldn't make the hard disc"); return@post }
                prefs.mdfsHd = f.absolutePath
                mdfsUtility = true
                startMdfs(quiet = true)
                mdfsTerminal("To format it: F, then E (the hard disc), Y, Y (another SCSI disc), interleave 1, space, then a name. Then B boots the file server.")
            }
        }.start()
    }

    /**
     * The box's serial port, as a terminal: what it sends, and a line to type
     * into it (Return sends; the keys below send single characters, as SJ's
     * menus take them).
     */
    private fun mdfsTerminal(hint: String? = null) {
        val text = android.widget.TextView(dialogContext()).apply {
            typeface = android.graphics.Typeface.MONOSPACE
            textSize = 11f
            setTextIsSelectable(true)
        }
        val scroll = android.widget.ScrollView(this).apply { addView(text) }
        val line = android.widget.EditText(dialogContext()).apply {
            isSingleLine = true
            this.hint = "Type here"
            typeface = android.graphics.Typeface.MONOSPACE
            inputType = android.text.InputType.TYPE_CLASS_TEXT or android.text.InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS or
                android.text.InputType.TYPE_TEXT_FLAG_CAP_CHARACTERS
            imeOptions = android.view.inputmethod.EditorInfo.IME_ACTION_SEND
        }
        val screen = StringBuilder(hint?.let { "$it\n\n" } ?: "")
        var pending = ""
        fun send(s: String) { pending += s }
        line.setOnEditorActionListener { _, _, ev ->
            if (ev == null || ev.action == android.view.KeyEvent.ACTION_DOWN) { send(line.text.toString() + "\r"); line.setText("") }
            true
        }
        val keys = android.widget.LinearLayout(this).apply {
            orientation = android.widget.LinearLayout.HORIZONTAL
            for ((label, value) in listOf("Return" to "\r", "Space" to " ", "Y" to "Y", "N" to "N", "Del" to "\u007f", "Esc" to "\u001b")) {
                addView(android.widget.Button(context).apply {
                    this.text = label; isAllCaps = false; minWidth = 0; minimumWidth = 0
                    setPadding(16, 0, 16, 0)
                    setOnClickListener {
                        if (value == "\r" && line.text.isNotEmpty()) { send(line.text.toString()); line.setText("") }
                        send(value)
                    }
                }, android.widget.LinearLayout.LayoutParams(0, android.widget.LinearLayout.LayoutParams.WRAP_CONTENT, 1f))
            }
        }
        val wrap = android.widget.LinearLayout(this).apply {
            orientation = android.widget.LinearLayout.VERTICAL; setPadding(24, 8, 24, 0)
            addView(scroll, android.widget.LinearLayout.LayoutParams(android.widget.LinearLayout.LayoutParams.MATCH_PARENT, 0, 1f))
            addView(line); addView(keys)
        }
        val d = show(dialog().setTitle("MDFS serial port").setView(wrap)
            .setPositiveButton("Close", null)
            .setNeutralButton("Menu") { _, _ -> ui.post { mdfsMenu() } })
        d.window?.setLayout(android.view.ViewGroup.LayoutParams.MATCH_PARENT, android.view.ViewGroup.LayoutParams.MATCH_PARENT)
        val poll = object : Runnable {
            override fun run() {
                if (!d.isShowing) return
                val out = NativeMachine.nMdfsTerminal(pending.ifEmpty { null })
                pending = ""
                if (out == null) { text.text = screen.append("\n[the MDFS box isn't running]\n"); return }
                if (out.isNotEmpty()) {
                    for (c in out) when (c) {
                        '\r' -> {}
                        '\u000c' -> screen.setLength(0)
                        '\b', '\u007f' -> if (screen.isNotEmpty() && screen.last() != '\n') screen.setLength(screen.length - 1)
                        else -> screen.append(c)
                    }
                    if (screen.length > 20000) screen.delete(0, screen.length - 16000)
                    text.text = screen
                    scroll.post { scroll.fullScroll(android.view.View.FOCUS_DOWN) }
                }
                ui.postDelayed(this, 100)
            }
        }
        text.text = screen
        ui.post(poll)
    }

    private fun startMdfs(quiet: Boolean = false) {
        mdfsRunning = "-"                                           // start it again
        prefs.mdfsServer = true
        prefs.enetServer = false
        if (profile === BbcProfile) prefs.bbcEconetRom = 0
        if (prefs.econetStation(profile.family) == 0) prefs.setEconetStation(profile.family, 1)
        applyEconet()
        if (mdfsRunning.isNotEmpty() && !quiet)
            toast("MDFS server starting (about 20 seconds): then *NET and *I AM <user> <password>")
    }

    private fun mdfsRomPick() {
        browseFiles("MDFS boot ROM (8K)") { files ->
            val f = files.firstOrNull() ?: return@browseFiles
            val b = f.readBytes()
            if (b.size != 8192 && b.size != 16384) { error("The MDFS boot ROM is 8K (or 16K: the same 8K twice); ${f.name} is ${b.size} bytes"); return@browseFiles }
            userRom(MDFS_ROM).writeBytes(b.copyOf(8192))
            mdfsRunning = "-"                                       // restart it with the new ROM
            applyEconet()
            toast("Installed the MDFS boot ROM")
        }
    }

    private fun mdfsDiscPick() {
        browseFiles("MDFS system floppy (800K)") { files ->
            val f = files.firstOrNull() ?: return@browseFiles
            if (f.length() != 819200L) { error("The MDFS system floppy is an 800K image (819200 bytes); ${f.name} is ${f.length()}"); return@browseFiles }
            withStorageAccess {
                prefs.mdfsDisc = f.absolutePath
                if (mdfsRom().isFile) startMdfs() else { toast("Now give it the MDFS boot ROM"); mdfsRomPick() }
            }
        }
    }

    /**
     * Unpack a ZIP (from RISC OS, or the SJ MDFS system disk) into the file
     * server's folder. Acorn ZIPs keep each file's load and execution addresses
     * in an "ARC0" extra field; they go into .inf files beside the files.
     */
    private fun installEconetZip() {
        browseFiles("ZIP of Acorn files") { files ->
            val zf = files.firstOrNull() ?: return@browseFiles
            withStorageAccess {
                try {
                    val dest = econetDir()
                    var count = 0
                    java.util.zip.ZipFile(zf).use { z ->
                        for (e in z.entries()) {
                            val name = e.name.trimEnd('/')
                            if (name.isEmpty() || name.startsWith("__MACOSX") || name.split('/').any { it == ".." }) continue
                            val out = File(dest, name)
                            if (e.isDirectory) { out.mkdirs(); continue }
                            out.parentFile?.mkdirs()
                            z.getInputStream(e).use { inp -> out.outputStream().use { inp.copyTo(it) } }
                            count++
                            val x = e.extra ?: continue
                            var i = 0
                            while (i + 4 <= x.size) {
                                val id = (x[i].toInt() and 255) or ((x[i + 1].toInt() and 255) shl 8)
                                val len = (x[i + 2].toInt() and 255) or ((x[i + 3].toInt() and 255) shl 8)
                                if (id == 0x4341 && len >= 12 && i + 16 <= x.size && String(x, i + 4, 4, Charsets.ISO_8859_1) == "ARC0") {
                                    fun w(at: Int) = (x[at].toLong() and 255) or ((x[at + 1].toLong() and 255) shl 8) or
                                        ((x[at + 2].toLong() and 255) shl 16) or ((x[at + 3].toLong() and 255) shl 24)
                                    val acorn = out.name.replace('.', '/')
                                    File(out.path + ".inf").writeText("%s %08X %08X %08X\n".format(acorn, w(i + 8), w(i + 12), out.length()))
                                }
                                i += 4 + len
                            }
                        }
                    }
                    toast("Copied $count files into ${dest.name}")
                } catch (e: Exception) {
                    error("Couldn't unpack ${zf.name}: ${e.message}")
                }
            }
        }
    }

    private fun enetDiskMenu() {
        val sizes = intArrayOf(20, 40, 60)
        val items = ArrayList(sizes.map { "Make a new $it MB E-Net server Winchester…" })
        items += "Open a Winchester image (.DAT)…"
        show(dialog().setTitle("E-Net server Winchester").setItems(items.toTypedArray()) { _, which ->
            if (which < sizes.size) { newEnetDisk(sizes[which]); return@setItems }
            browseFiles("E-Net server Winchester") { files ->
                val f = files.firstOrNull() ?: return@browseFiles
                if (!isBbcHardDisc(f)) { error("Pick a .DAT hard disc image"); return@browseFiles }
                prefs.enetDisk = f.absolutePath
                prefs.enetServer = true
                prefs.mdfsServer = false
                if (prefs.bbcEconetRom == 0) prefs.bbcEconetRom = 1
                applyEconet()
                toast("E-Net server running from ${f.name}")
            }
        }.setNegativeButton("Cancel", null))
    }

    /**
     * A new Winchester for Amcom's WFS, as WFS itself lays one out: the root
     * catalogue, and a subdisc at sector 8 whose catalogue is the user table.
     * User 00 (its header) is the manager, with the password given.
     */
    private fun newEnetDisk(megabytes: Int) {
        val box = android.widget.EditText(dialogContext()).apply {
            setText("PASS"); hint = "4 characters"
            filters = arrayOf(android.text.InputFilter.LengthFilter(4), android.text.InputFilter.AllCaps())
        }
        val wrap = android.widget.FrameLayout(this).apply { setPadding(48, 16, 48, 0); addView(box) }
        show(dialog().setTitle("Manager's password (user 00)").setView(wrap)
            .setPositiveButton("Make it") { _, _ ->
                val pass = box.text.toString().uppercase().padEnd(4, ' ').take(4)
                withStorageAccess {
                    try {
                        var n = 1
                        while (File(bbcDir(), "E-Net server $n.dat").exists()) n++
                        val f = File(bbcDir(), "E-Net server $n.dat")
                        val secs = megabytes * 4096 / 132 * 132
                        fun hex(s: String) = ByteArray(s.length / 2) { s.substring(it * 2, it * 2 + 2).toInt(16).toByte() }
                        val root = hex("09000000000000085553455253202020202020202020200000400000000000ff")
                        val users = hex("2020202000204000555345525320202000000000080000200920202020202020")
                        pass.toByteArray().copyInto(users, 0)
                        users[0x0B] = (users[0x0B].toInt() or 0x80).toByte()          // the manager's privilege
                        java.io.RandomAccessFile(f, "rw").use { r ->
                            r.setLength(secs.toLong() * 256)
                            r.seek(0x20); r.write(root)
                            r.seek(8L * 256); r.write(users)
                        }
                        prefs.enetDisk = f.absolutePath
                        prefs.enetServer = true
                        prefs.mdfsServer = false
                        if (prefs.bbcEconetRom == 0) prefs.bbcEconetRom = 1
                        applyEconet()
                        toast("E-Net server running: on this BBC type *NET, user 00, password $pass")
                    } catch (e: Exception) {
                        error(e.message ?: e.toString())
                    }
                }
            }
            .setNegativeButton("Cancel", null))
    }

    /** The remote AUN stations: one "station host[:port]" a line. */
    private fun aunHostsDialog() {
        val box = android.widget.EditText(dialogContext()).apply {
            setText(prefs.aunHosts)
            hint = "One a line: station host[:port]\ne.g. 254 192.168.1.20\n    101 beebem.local:32768"
            minLines = 4; maxLines = 12
            typeface = android.graphics.Typeface.MONOSPACE
            isSingleLine = false
            inputType = android.text.InputType.TYPE_CLASS_TEXT or android.text.InputType.TYPE_TEXT_FLAG_MULTI_LINE or
                android.text.InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS
        }
        val port = android.widget.EditText(dialogContext()).apply {
            setText(prefs.aunPort.toString()); hint = "This station's UDP port (AUN uses 32768)"
            inputType = android.text.InputType.TYPE_CLASS_NUMBER
        }
        val wrap = android.widget.LinearLayout(this).apply {
            orientation = android.widget.LinearLayout.VERTICAL; setPadding(48, 16, 48, 0)
            addView(port); addView(box)
        }
        show(dialog().setTitle("AUN stations").setMessage("Stations that send to this one are added by themselves (their number is the last part of their IP address).").setView(wrap)
            .setPositiveButton("Save") { _, _ ->
                prefs.aunHosts = box.text.toString()
                port.text.toString().toIntOrNull()?.takeIf { it in 1..65535 }?.let { prefs.aunPort = it }
                applyEconet()
            }
            .setNegativeButton("Cancel", null))
    }

    private fun sidewaysRomMenu() {
        val roms = sidewaysRoms()
        val items = ArrayList<String>()
        items += "Add a ROM…"
        roms.forEach { f ->
            val (on, sock) = swSetting(f)
            items += (if (on) "✓ " else "✗ ") + f.name.substringAfter('-') + ": " + (if (on) socketName(sock) else "off")
        }
        show(dialog().setTitle("Sideways ROMs")
            .setItems(items.toTypedArray()) { _, which ->
                if (which == 0) browseFiles("Choose a sideways ROM (8K or 16K)") { files ->
                    for (f in files) {
                        val bytes = f.readBytes()
                        if (bytes.size != 8192 && bytes.size != 16384) { toast("${f.name} isn't an 8K or 16K ROM"); continue }
                        val n = (sidewaysRoms().maxOfOrNull { it.name.substringBefore('-').toIntOrNull() ?: 0 } ?: -1) + 1
                        File(sidewaysDir(), "%03d-%s".format(n, f.name)).writeBytes(bytes)
                    }
                    restartMachine()
                    toast("The BBC restarted with ${sidewaysRoms().count { swSetting(it).first }} sideways ROM(s)")
                } else ui.post { sidewaysRomOptions(roms[which - 1]) }
            }
            .setNegativeButton("Back") { _, _ -> ui.post { submenu("${profile.familyName} settings", ::computerItems) } })
    }

    private fun sidewaysRomOptions(f: File) {
        val name = f.name.substringAfter('-')
        val (on, sock) = swSetting(f)
        val opts = arrayOf(if (on) "Turn off" else "Turn on", "Socket: ${socketName(sock)}…", "Remove")
        show(dialog().setTitle(name)
            .setItems(opts) { _, which ->
                when (which) {
                    0 -> { setSwSetting(f, !on, sock); restartMachine(); toast("$name turned ${if (on) "off" else "on"}"); ui.post { sidewaysRomMenu() } }
                    1 -> ui.post { chooseSocket(f) }
                    else -> { f.delete(); setSwSetting(f, true, -1); restartMachine(); toast("Removed $name"); ui.post { sidewaysRomMenu() } }
                }
            }
            .setNegativeButton("Back") { _, _ -> ui.post { sidewaysRomMenu() } })
    }

    private fun chooseSocket(f: File) {
        val name = f.name.substringAfter('-')
        val sockets = listOf(-1) + (15 downTo 0)
        show(dialog().setTitle("Socket for $name")
            .setItems(sockets.map { if (it < 0) "Automatic: the highest free socket" else socketName(it).replaceFirstChar { c -> c.uppercase() } }.toTypedArray()) { _, which ->
                val (on, _) = swSetting(f)
                setSwSetting(f, on, sockets[which])
                restartMachine()
                toast("$name: ${socketName(sockets[which])}")
                ui.post { sidewaysRomMenu() }
            }
            .setNegativeButton("Back") { _, _ -> ui.post { sidewaysRomOptions(f) } })
    }

    private fun installRom(name: String, bytes: ByteArray) {
        userRom(name).writeBytes(bytes)
        restartMachine()
        toast("Installed $name")
    }

    /** Restart the current computer with whichever ROM files are now in place. */
    private fun restartMachine() {
        input.releaseAll()
        emu.switchMachine(profile.nativeId, romsFor(profile))
        applyModem()
        emu.model = prefs.model(profile)
        applyFastLoad()
        applySidewaysRoms()
        applyEconet()
        attachPcHardDisk()
        attachCd()
        prefs.gameName = ""
        screen.invalidate()
        reportMissingRoms(profile, prefs.model(profile))
    }

    private fun romsFor(p: MachineProfile): ByteArray {
        if (p === Vic20Profile) {
            val drive = if (drive1541Rom().exists()) drive1541Rom().readBytes() else asset(p.roms[3])
            return (p.roms.take(3).map { asset(it) } + drive + asset(p.roms[4])).reduce { a, b -> a + b }
        }
        if (p === Apple2Profile) {
            val base = p.roms.map { asset(it) }.reduce { a, b -> a + b }
            return if (apple2cRom().exists()) base + apple2cRom().readBytes() else base
        }
        if (p !== C64Profile) return p.roms.map { asset(it) }.fold(ByteArray(0)) { a, b -> a + b }
        // C64: built-in ROMs, unless the user installed their own (e.g. JiffyDOS)
        // or chose the free Open ROMs.
        val c64 = c64OriginalRoms()?.map { it.readBytes() }
            ?: if (prefs.c64FreeRoms) p.roms.take(3).map { assetOrNull(FREE_ROMS.getValue(it))!! }
            else p.roms.take(3).map { asset(it) }
        val drive = if (drive1541Rom().exists()) drive1541Rom().readBytes() else asset(p.roms[3])
        return (c64 + drive).reduce { a, b -> a + b }
    }

    // ---- 1541 disk drive ROM (for the accurate drive emulation)
    private fun drive1541Rom() = File(c64RomDir(), "1541.rom")

    private fun choose1541() {
        val items = arrayListOf(
            (if (prefs.trueDrive) "✓ " else "") + "Accurate: real 1541 (protected disks, fast loaders)",
            (if (!prefs.trueDrive) "✓ " else "") + "Fast: virtual drive (instant loading)",
            "Install a different drive ROM…",
        )
        if (drive1541Rom().exists()) items += "Use the built-in 1541 ROM"
        show(dialog().setTitle("1541 disk drive").setItems(items.toTypedArray()) { _, which ->
            when (which) {
                0, 1 -> {
                    prefs.trueDrive = which == 0
                    applyFastLoad()
                    toast(if (prefs.trueDrive) "Using the real 1541" else "Using the fast virtual drive")
                }
                2 -> pick1541Rom()
                3 -> { drive1541Rom().delete(); reloadC64(); toast("Using the built-in 1541 ROM") }
            }
        })
    }

    private fun pick1541Rom() = browseFiles("Choose the 1541 ROM (16K file, both 8K halves, or a ZIP)") { files ->
        install1541Rom(files.map { Uri.fromFile(it) })
    }

    private fun install1541Rom(uris: List<Uri>) {
        try {
            val parts = ArrayList<ByteArray>()
            for (u in uris) {
                val bytes = contentResolver.openInputStream(u)?.use { it.readBytes() } ?: continue
                if (displayName(u).lowercase().endsWith(".zip")) {
                    ZipInputStream(ByteArrayInputStream(bytes)).use { z ->
                        while (true) { val e = z.nextEntry ?: break; if (!e.isDirectory) parts += z.readBytes() }
                    }
                } else parts += bytes
            }
            val full = parts.firstOrNull { it.size == 16384 }
            val rom: ByteArray? = full ?: run {
                val halves = parts.filter { it.size == 8192 }
                if (halves.size < 2) return@run null
                // The upper (E000) half holds the reset vector pointing into itself.
                fun isUpper(b: ByteArray) = (b[0x1FFD].toInt() and 0xFF) >= 0xE0
                val hi = halves.firstOrNull { isUpper(it) } ?: return@run null
                val lo = halves.firstOrNull { it !== hi } ?: return@run null
                lo + hi
            }
            if (rom == null) {
                error("That isn't a 1541 ROM. Choose one 16K file, or both 8K halves together.")
                return
            }
            drive1541Rom().writeBytes(rom)
            prefs.trueDrive = true
            reloadC64()
            toast("Drive ROM installed: using the real drive")
        } catch (e: Exception) {
            error("Couldn't install the ROM: ${e.message}")
        }
    }

    // ---- C64 ROMs: built in, or the user's own (e.g. JiffyDOS).
    private fun c64RomDir() = File(filesDir, "c64roms").apply { mkdirs() }
    private fun c64RomFiles() = listOf("basic", "kernal", "chargen").map { File(c64RomDir(), "$it.rom") }
    private fun c64OriginalRoms(): List<File>? = c64RomFiles().takeIf { fs -> fs.all { it.exists() } }

    private fun chooseC64Roms() {
        val installed = c64OriginalRoms() != null
        val free = !installed && prefs.c64FreeRoms
        val items = arrayOf(
            "Install other C64 ROMs (e.g. JiffyDOS)…",
            "Use the built-in Commodore ROMs" + if (!installed && !free) "  (in use)" else "",
            "Use the free Open ROMs (MEGA65 project)" + if (free) "  (in use)" else "",
        )
        show(dialog().setTitle(if (installed) "C64 ROMs: your own" else if (free) "C64 ROMs: Open ROMs" else "C64 ROMs: built in")
            .setItems(items) { _, which ->
                if (which == 2) {
                    c64RomFiles().forEach { it.delete() }
                    prefs.c64FreeRoms = true
                    reloadC64()
                    toast("Using the free Open ROMs")
                } else if (which == 0) {
                    show(dialog().setTitle("Install C64 ROMs")
                        .setMessage(
                            "You need three ROM files: BASIC (8K), KERNAL (8K) and CHARACTER (4K). " +
                                "Pick a ZIP containing them, pick them one at a time, or open the folder " +
                                "they're in and press X to use all of them."
                        )
                        .setPositiveButton("Choose files") { _, _ -> pickC64Roms() }
                        .setNegativeButton("Cancel", null))
                } else {
                    c64RomFiles().forEach { it.delete() }
                    prefs.c64FreeRoms = false
                    reloadC64()
                    toast("Using the built-in Commodore ROMs")
                }
            })
    }

    private fun pickC64Roms() = browseFiles("Choose the C64 ROMs (a file, a ZIP, or X for the whole folder)") { files ->
        installC64Roms(files.map { Uri.fromFile(it) })
    }

    private fun installC64Roms(uris: List<Uri>) {
        val found = HashMap<String, ByteArray>()
        fun classify(bytes: ByteArray) {
            when (bytes.size) {
                4096 -> found["chargen"] = bytes
                8192 -> {
                    val isBasic = String(bytes, 4, 8, Charsets.ISO_8859_1) == "CBMBASIC"
                    found[if (isBasic) "basic" else "kernal"] = bytes
                }
            }
        }
        try {
            for (u in uris) {
                val bytes = contentResolver.openInputStream(u)?.use { it.readBytes() } ?: continue
                if (displayName(u).lowercase().endsWith(".zip")) {
                    ZipInputStream(ByteArrayInputStream(bytes)).use { z ->
                        while (true) { val e = z.nextEntry ?: break; if (!e.isDirectory) classify(z.readBytes()) }
                    }
                } else classify(bytes)
            }
            for ((name, data) in found) File(c64RomDir(), "$name.rom").writeBytes(data)
            val missing = c64RomFiles().filter { !it.exists() }.map { it.nameWithoutExtension.uppercase() }
            if (missing.isEmpty()) {
                reloadC64()
                toast("C64 ROMs installed")
            } else {
                error("Still needed: ${missing.joinToString(", ")}.\nOpen the menu again to add the missing file(s).")
            }
        } catch (e: Exception) {
            error("Couldn't install the ROMs: ${e.message}")
        }
    }

    /** Restart the C64 with whichever ROMs are now installed. */
    private fun reloadC64() {
        if (profile !== C64Profile) return
        input.releaseAll()
        emu.switchMachine(C64Profile.nativeId, romsFor(C64Profile))
        emu.model = prefs.model(C64Profile)
        applyFastLoad()
        prefs.gameName = ""
        screen.invalidate()
    }

    private fun updateJoystickLabel() {
        panel.setJoystickText(when {
            profile.hasMouse && prefs.stickMouse(profile) -> "🕹 Mouse"
            profile.joystickTypes.isEmpty() -> "🕹 Joy"
            else -> "🕹 " + prefs.joystick(profile).short
        })
    }

    /** Mouse computers: the d-pad and left stick drive either the joystick or the mouse. */
    private fun toggleStickMouse() {
        if (!profile.hasMouse) return
        input.releaseAll()
        val types = profile.joystickTypes
        if (prefs.stickMouse(profile)) {
            prefs.setStickMouse(profile, false)
            if (types.isNotEmpty()) prefs.setJoystick(profile, types.first())
        } else if (types.isNotEmpty() && prefs.joystick(profile) != types.last()) {
            // Machines with a choice of joystick: step through those, then the mouse.
            prefs.setJoystick(profile, types[types.indexOf(prefs.joystick(profile)) + 1])
            input.refreshJoystick()
            updateJoystickLabel()
            toast("Joystick: ${prefs.joystick(profile).label}")
            return
        } else {
            prefs.setStickMouse(profile, true)
        }
        input.refreshJoystick()
        updateJoystickLabel()
        toast(if (prefs.stickMouse(profile)) "Controls move the mouse (A left, B right button)"
            else "Controls work the joystick (right stick still moves the mouse)")
    }

    /** Mouse computers: swap the keyboard for a full-size trackpad and back. */
    private fun toggleTrackpad() {
        if (!profile.hasMouse) return
        prefs.setTrackpad(profile, !prefs.trackpad(profile))
        applyMouseMode()
        if (!dualScreen && !keysUp) setKeyboardShown(true)
    }

    private fun applyMouseMode() {
        panel.setMouseMode(profile.hasMouse, prefs.trackpad(profile))
    }

    /** Switch computer (family and/or model). Always gives a freshly reset machine. */
    private fun switchTo(p: MachineProfile, model: Int) {
        input.releaseAll()
        panel.keyboard.releaseAll()
        if (p !== profile) {
            if (hasHardDisks(profile)) saveHardDisk(sync = true)
            saveNonVolatile()
            emu.switchMachine(p.nativeId, romsFor(p))
            reportMissingRoms(p, model)
            profile = p
            loadNonVolatile()
            prefs.family = p.family
            input.profile = p
            applyFastLoad()
            matchRefreshRate()
            applySidewaysRoms()
            applyEconet()
            attachPcHardDisk()
            attachCd()
        } else {
            emu.tapeEject()
            emu.diskEject()
        }
        // Each Amiga has its own hard disk.
        val amigaHd = p === AmigaProfile && emu.model != model
        if (amigaHd) saveHardDisk(sync = true)
        emu.model = model
        if (p === PentiumProfile || p === IMacProfile) applyPentium()           // (choosing the model sets its own clock)
        if (amigaHd) attachPcHardDisk()
        panel.setKeyboardLayout(keyboardFor(p, model))
        panel.setLayoutChoice(p.classicLayoutFor(model) != null, prefs.classicKeyboard(p))
        screen.monitor = prefs.monitor(p)
        updateJoystickLabel()
        applyMouseMode()
        input.refreshJoystick()
        screen.invalidate()
    }

    // ---- Apple //c ROM (not built in)
    private fun apple2cRom() = File(filesDir, "apple2c.rom")

    private fun chooseApple2cRom() {
        show(dialog().setTitle("Apple //c ROM")
            .setMessage("The //c needs its 16K system ROM (342-0272-A, \"ROM 255\"), which isn't built in. " +
                "Choose the file and the //c becomes available under Computer." +
                if (apple2cRom().exists()) "\n\nA //c ROM is installed." else "")
            .setPositiveButton("Choose file") { _, _ ->
                browseFiles("Choose the Apple //c ROM (16K)") { files ->
                    val f = files.firstOrNull { it.length() == 16384L }
                    if (f == null) { error("That isn't a 16K //c ROM file"); return@browseFiles }
                    f.copyTo(apple2cRom(), overwrite = true)
                    if (profile === Apple2Profile) {
                        emu.switchMachine(Apple2Profile.nativeId, romsFor(Apple2Profile))
                        emu.model = prefs.model(Apple2Profile)
                        applyFastLoad()
                    }
                    toast("Apple //c ROM installed")
                }
            }
            .setNegativeButton("Cancel", null))
    }

    /** A list entry with a smaller, dimmer second line. */
    private fun twoLine(title: String, sub: String): CharSequence {
        val s = android.text.SpannableStringBuilder(title).append('\n')
        val start = s.length
        s.append(sub)
        s.setSpan(android.text.style.RelativeSizeSpan(0.8f), start, s.length, 0)
        s.setSpan(android.text.style.ForegroundColorSpan(0xFFAAAAAA.toInt()), start, s.length, 0)
        return s
    }

    /** Computer menu, first level: manufacturers, with the running one ticked. */
    private fun chooseModel() {
        val makers = Machines.makers
        val current = makers.indexOfFirst { mk -> mk.machines.any { it.first === profile && it.second.id == emu.model } }
        val labels = makers.mapIndexed { i, mk -> twoLine("${if (i == current) "✓ " else ""}${mk.name}", mk.lineup) }
        show(dialog().setTitle("Computer — choose a maker")
            .setItems(labels.toTypedArray()) { _, which -> ui.post { chooseMakerModel(makers[which]) } }
            .setNegativeButton("Cancel", null))
    }

    /** Second level: that maker's computers. */
    private fun chooseMakerModel(maker: Machines.Maker) {
        val options = maker.machines
        val labels = options.map { twoLine(it.second.name, it.second.description) }.toTypedArray()
        val current = options.indexOfFirst { it.first === profile && it.second.id == emu.model }
        show(dialog().setTitle(maker.name)
            .setSingleChoiceItems(labels, current) { d, which ->
                d.dismiss()
                val (p, m) = options[which]
                if (p === profile && m.id == emu.model) return@setSingleChoiceItems
                if (p === Apple2Profile && m.id == 7 && !apple2cRom().exists()) { chooseApple2cRom(); return@setSingleChoiceItems }
                saveModifiedDisk()
                prefs.setModel(p, m.id)
                switchTo(p, m.id)
                prefs.gameName = ""
                toast("Switched to ${m.name}")
            }
            .setNegativeButton("Back") { _, _ -> ui.post { chooseModel() } })
    }

    private fun switchKeyboardLayout() {
        if (profile.hasMouse && prefs.trackpad(profile)) {
            // Coming back from the trackpad: show the keyboard as it was.
            prefs.setTrackpad(profile, false)
            applyMouseMode()
            return
        }
        if (profile.classicLayoutFor(emu.model) == null) return
        prefs.setClassicKeyboard(profile, !prefs.classicKeyboard(profile))
        panel.setKeyboardLayout(layout)
        panel.setLayoutChoice(true, prefs.classicKeyboard(profile))
        if (!dualScreen && !keysUp) setKeyboardShown(true)
    }

    /** The switch above the keys: one of the keyboards, or the trackpad. */
    private fun showKeysOrPad(classic: Boolean, pad: Boolean) {
        if (profile.hasMouse && prefs.trackpad(profile) != pad) {
            prefs.setTrackpad(profile, pad)
            applyMouseMode()
        }
        if (profile.classicLayoutFor(emu.model) != null && prefs.classicKeyboard(profile) != classic) {
            prefs.setClassicKeyboard(profile, classic)
            panel.setKeyboardLayout(layout)
            panel.setLayoutChoice(true, classic)
        }
        if (!dualScreen && !keysUp) setKeyboardShown(true)
    }

    private fun chooseJoystick() {
        val all = profile.joystickTypes
        show(dialog().setTitle("Joystick interface")
            .setSingleChoiceItems(all.map { it.label }.toTypedArray(), all.indexOf(prefs.joystick(profile))) { d, which ->
                prefs.setJoystick(profile, all[which])
                input.refreshJoystick()
                updateJoystickLabel()
                d.dismiss()
            })
    }

    private fun chooseScale() {
        val all = ScreenView.Scale.entries
        show(dialog().setTitle("Display")
            .setSingleChoiceItems(all.map { it.label }.toTypedArray(), prefs.scale.ordinal) { d, which ->
                prefs.scale = all[which]
                screen.scale = prefs.scale
                d.dismiss()
            })
    }

    private fun showButtonMapping() {
        val buttons = PadButton.entries
        val labels = buttons.map { "${it.label}:  ${Actions.label(prefs.action(profile, it), layout, profile.keyNames)}" } + "Restore defaults"
        show(dialog().setTitle("Button mapping (${profile.familyName})").setItems(labels.toTypedArray()) { _, which ->
            if (which == buttons.size) {
                prefs.resetButtons(profile)
                toast("Buttons restored to defaults")
            } else {
                chooseAction(buttons[which])
            }
        })
    }

    private fun chooseAction(b: PadButton) {
        val actions = Actions.all(layout)
        val current = actions.indexOf(prefs.action(profile, b))
        show(dialog().setTitle("Button ${b.label}")
            .setSingleChoiceItems(actions.map { Actions.label(it, layout, profile.keyNames) }.toTypedArray(), current) { d, which ->
                prefs.setAction(profile, b, actions[which])
                d.dismiss()
                showButtonMapping()
            })
    }

    /** The public edition lists only the computers and ROMs it includes. */
    private fun aboutForEdition(text: String): String {
        if (BuildConfig.FLAVOR != "public") return text
        val hiddenWords = mapOf(LisaProfile to "Lisa", ApricotProfile to "Apricot", Victor9kProfile to "Victor",
            RainbowProfile to "Rainbow", PlexusProfile to "Plexus", TriplexProfile to "Triple X", M20Profile to "M20", C900Profile to "Commodore 900", Max80Profile to "MAX-80", Rm380zProfile to "380Z", Rm480zProfile to "480Z", NimbusProfile to "Nimbus",
            Osborne1Profile to "Osborne", OsborneExecProfile to "Executive", KayproProfile to "Kaypro")
            .filterKeys { !Machines.isAvailable(it) }.values
        val shipped = listOf("Pete Walton", "Robert Swartz", "Amstrad", "Sinclair", "Locomotive", "FreeDOS", "SeaBIOS", "CuteMouse", "xDMS",
            "BBC Micro", "BBC Master", "Commodore 900", "Electron", "Atom", "System 3", "System 5", "E-Net", "teletext")
        return text.lines()
            .filterNot { l -> hiddenWords.any { l.contains(it) } }
            .filterNot { l -> l.contains("©") && (l.contains("RISC OS") || shipped.none { l.contains(it) }) }
            .joinToString("\n")
            .replace("Included for personal use with this emulator.",
                "Other computers' ROMs aren't included: add your own in each computer's settings → ROM files. " +
                    "Free replacements are built in for the C64 (Open ROMs), Atari ST (EmuTOS) and QL (Minerva).")
    }

    /** RetroBeeb's own About text: its computers, add-ons and files. */
    private val retrobeebAbout =
        "An emulator of the BBC Micro, its relations and the computers built round it.\n" +
            "© 2026 Pete Walton\n" +
            "Free software under the GNU GPL v3 or later: ${Product.SITE}\n" +
            "On Google Play: https://play.google.com/store/apps/details?id=uk.retrobeeb\n" +
            "On iPhone and iPad: https://apps.apple.com/app/retrobeeb/id6848874536\n" +
            "Made using AI from Claude\n\n" +
            "COMPUTERS\n" +
            "• BBC Micro Model A and Model B\n" +
            "• BBC Micro Model B+ and B+ 128\n" +
            "• BBC Master 128 and Master Compact\n" +
            "• Acorn Electron (with Plus 1 and Plus 3)\n" +
            "• Acorn Atom\n" +
            "• Acorn System 3 and System 5\n" +
            "• Acorn Cambridge Workstation (32016, Panos)\n" +
            "• Torch CF240 (Z80, CPN)\n\n" +
            "SECOND PROCESSORS\n" +
            "• 6502 Second Processor\n" +
            "• 32016 Second Processor (Pandora, Panos)\n" +
            "• Z80 Second Processor (CP/M 2.2, ZNOS on Econet)\n" +
            "• 80186 Second Processor (Master 512, DOS Plus)\n" +
            "• Master Turbo (65C102, 4 MHz)\n" +
            "• ARM Second Processor (ARM Evaluation System)\n" +
            "• Torch Z80 Communicator\n\n" +
            "EXPANSIONS\n" +
            "• Econet (Acorn NFS/ANFS, Amcom E-Net), to a RetroBeeb Server over AUN\n" +
            "• Teletext Adapter (ATS), from T42 captures or a live packet server\n" +
            "• Sideways ROMs and sideways RAM, Music 5000, 8271 or 1770 disc interface\n" +
            "• SCSI hard disc (ADFS), WiFi modem\n\n" +
            "FILES (also inside ZIP)\n" +
            "Discs: SSD, DSD (DFS), ADF, ADL (ADFS), IMD, DSK (Atom)\n" +
            "Tapes: UEF, ATM and TAP (Atom)\n" +
            "Hard discs: HDF and other ADFS images\n" +
            "Teletext: T42\n" +
            "Sideways ROMs: ROM\n\n" +
            "CONTROLS\n" +
            "D-pad / left stick: joystick   A: fire\n" +
            "L1: quick save   R1: quick load   R2 (hold): fast forward\n" +
            "Start, Select or Back: settings (L1 and R1 change tab there)\n" +
            "Swipe in from the right edge, or down above the keys, for settings\n\n" +
            "ROMS\n" +
            "BBC Micro, Master, Electron, Atom and System 3 and 5 MOS, BASIC, DOS, DFS, ADFS, NFS and ANFS © Acorn Computers / the BBC.\n" +
            "Tube ROMs, Pandora, the Business Computer MOS and the 80186 BIOS © Acorn Computers.\n" +
            "The ARM Evaluation System ROM and discs, Panos and Level 3 File Server © Acorn Computers.\n" +
            "Torch MCP, CCCP and utilities © Torch Computers.\n" +
            "ZNOS © SJ Research (freeware); the MDFS ROM and system floppy © SJ Research.\n" +
            "E-Net and WFS ROMs © Amcom.\n" +
            "Advanced Teletext System © BBC Soft. Teletext characters (SAA5050) © Mullard / Philips.\n" +
            "AMPLE and the Music 5000 system disc © Hybrid Technology.\n" +
            "CP/M and DOS Plus © Digital Research.\n" +
            "Included for use with this emulator; their copyright stays with their owners. " +
            "Music 5000 emulation after BeebEm's by Mike Wyatt (GPL). Full credits: Open-source licences, below."

    private fun showAbout() {
        val version = runCatching { packageManager.getPackageInfo(packageName, 0).versionName }.getOrNull() ?: ""
        show(dialog().setTitle("${Product.NAME} $version")
            .setMessage(if (Product.RETROBEEB) retrobeebAbout else aboutForEdition(
                "A dual-screen emulator of classic home computers.\n" +
                    "© 2026 Pete Walton\n" +
                    "Free software under the GNU GPL v3 or later: ${Product.SITE}\n" +
                    "Made using AI from Claude\n\n" +
                    "COMPUTERS\n" +
                    "• Sinclair: ZX81 (1K or 16K), ZX Spectrum 16K, 48K, 128K, +2, +2A/+2B and +3, Pentagon 128, QL (also 512K and Minerva)\n" +
                    "• Amstrad: CPC 464 and 6128, PCW8256, PCW8512 and PCW9512, PC1512, PC1640\n" +
                    "• Acorn: System 3 and System 5, Atom, Electron, BBC Micro Model A, B, B+ and B+ 128, BBC Master 128 and Master Compact, Torch CF240, Cambridge Workstation, Archimedes A3000 (RISC OS 3.11)\n" +
                    "• Commodore: PET 2001, 3032 and 4032, CBM 8032, 8096 and 8296, SuperPET SP9000, VIC-20, Commodore 64 (with 1541 drive), 16, Plus/4 and 128, Amiga 500, 500+ and 1200\n" +
                    "• Apple: Apple ][, ][ plus, //e, enhanced //e and //c, Apple IIGS (ROM 3, GS/OS), Lisa 2/5, Macintosh 512Ke and Plus\n" +
                    "• Atari: 800XL, 520 ST, 520 STFM and 1040 STF\n" +
                    "• Tandy and Dragon: TRS-80 Model I and III, Color Computer 2, Dragon 32 and 64\n" +
                    "• PCs: IBM PC/XT, Tandy 1000 SX, 486 PCs (DX-33, DX2-66, DX4-100), Pentium PC (75 to 233 MHz MMX), DEC Rainbow 100\n" +
                    "• iMac G3 (233 to 600 MHz; bring your own Mac OS 9 CD)\n" +
                    "• Research Machines: RM 380Z, LINK 480Z, Nimbus PC-186\n" +
                    "• CP/M and business: Osborne 1 and Executive, Kaypro II, Victor 9000 / Sirius 1, ACT Apricot PC / Xi, LOBO MAX-80, Plexus P/20 (UNIX System V)\n" +
                    "• Torch Triple X (Unix and OpenTop)\n" +
                    "• Olivetti M20 (PCOS and CP/M-8000)\n" +
                    "• Commodore 900 (Coherent, with its graphics or text display)\n" +
                    "• S-100: MITS Altair 8800 and IMSAI 8080 (with front panels), Processor Technology Sol-20\n" +
                    "• Others: Exidy Sorcerer, Camputers Lynx 48K, 96K and 128K, Grundy NewBrain, Oric-1 and Atmos, MSX1 and MSX2, TI-99/4 and 4A\n\n" +
                    "FILES (also inside ZIP)\n" +
                    "Spectrum: TAP, TZX, SNA, Z80, DSK (+3)\n" +
                    "CPC: CDT, DSK, SNA\n" +
                    "C64: PRG, T64, D64, NIB, G64, TAP, CRT\n" +
                    "VIC-20: PRG, TAP, D64, CRT\n" +
                    "BBC Micro: SSD, DSD, UEF\n" +
                    "Apple II: DSK, DO, PO, NIB, WOZ\n" +
                    "ZX81: P, 81, P81\n" +
                    "Atari 800XL: ATR, XEX, CAS, CAR, ROM\n" +
                    "Electron: UEF\n" +
                    "Oric: TAP\n" +
                    "Dragon: CAS, CCC, ROM\n" +
                    "CoCo: CAS, CCC, ROM\n" +
                    "TRS-80: CAS, CMD\n" +
                    "PC: IMG, IMA (floppies), HDD, VHD (hard disks), ZIP of a DOS game's files\n" +
                    "Atari ST: ST, MSA\n" +
                    "Macintosh: 400K/800K disks (DSK, IMG, DiskCopy 4.2 IMAGE/DC42)\n" +
                    "Amiga: ADF, ADZ, DMS\n" +
                    "MSX: ROM, MX1, MX2 (cartridges), DSK, CAS\n" +
                    "Atom: UEF, ATM, TAP (tapes), DSK, 40T (disks)\n" +
                    "Acorn System: SSD (Acorn DOS discs)\n" +
                    "Sorcerer: TAPE (tapes), DSK (Micropolis discs), SNP, BIN, ROM (ROM PACs)\n" +
                    "C16 / Plus/4: PRG, T64, D64\n" +
                    "C128: PRG, T64, D64 (C64 programs run in C64 mode)\n" +
                    "Victor 9000: IMG (1.2 MB floppies, or hard disk images)\n" +
                    "MAX-80: IMD, DMK (5.25- and 8-inch floppies)\n" +
                    "Apricot: DSK (APRIDISK), IMG (315K/720K sector images), HDD (Xi Winchester)\n" +
                    "Plexus P/20: IMG, IMG.GZ (hard disk images)\n" +
                    "Triple X: IMG, IMG.GZ (hard disc images), IMD (key discs)\n" +
                    "Olivetti M20: IMG (discs), HDD (hard discs)\n" +
                    "Commodore 900: IMG, BIN (floppies and hard discs), HDD\n" +
                    "Archimedes: ADF, ADL (ADFS floppies), HDF (ST506 hard discs)\n" +
                    "Amiga: HDF (hard files, with or without an RDB) as well as ADF, ADZ, DMS\n" +
                    "Apple IIGS: 2MG, PO, HDV (ProDOS/GS/OS volumes of any size), DSK, DO, NIB, WOZ (5.25-inch)\n\n" +
                    "DEFAULT CONTROLS\n" +
                    "D-pad / left stick: joystick   A: fire\n" +
                    "B, X, Y: keys such as Space and Return (see Controls › Button mapping)\n" +
                    "L1: quick save   R1: quick load   R2 (hold): fast forward\n" +
                    "Start: menu   Select: swap screens / keyboard\n" +
                    "Mouse (Amiga, Mac, Atari ST, PC): drag on the space above the keyboard, or 🖱 Pad for a full trackpad; " +
                    "🕹 or L2 makes the d-pad move the mouse (A/B left and right buttons); the right stick always moves it\n\n" +
                    "ROMS\n" +
                    "ZX Spectrum, Amstrad CPC, PC1512 and PC1640 ROMs © Amstrad, distributed with their permission for use " +
                    "with emulators. CPC BASIC © Locomotive Software. PC1512 and PC1640 hardware details from MAME's pc1512, ams40041 and pc1640_iga drivers (BSD-3-Clause). The PC1640's EGA BIOS © Paradise Systems and Amstrad.\n" +
                    "Commodore 64, VIC-20 and 1541 ROMs © Commodore Business Machines (now Cloanto).\n" +
                    "BBC Micro MOS, BASIC and DFS © Acorn Computers / the BBC.\n" +
                    "BBC Master MOS 3.20 and its ROMs © Acorn Computers.\n" +
                    "Apple II ROMs © Apple; the //c ROM is supplied by you.\n" +
                    "ZX81 ROM © Sinclair Research (now Amstrad).\n" +
                    "Atari OS and BASIC © Atari Corp., as distributed with Xformer by permission.\n" +
                    "Electron OS © Acorn Computers.\n" +
                    "Oric ROMs © Tangerine Computer Systems.\n" +
                    "Dragon ROM © Dragon Data / Microsoft.\n" +
                    "Color BASIC © Tandy / Microsoft.\n" +
                    "TRS-80 ROMs © Tandy / Microsoft; character sets from xtrs (Tim Mann).\n" +
                    "IBM PC/XT BIOS and BASIC © IBM; Tandy 1000 SX BIOS © Tandy / Phoenix.\n" +
                    "FreeDOS kernel and FreeCOM © the FreeDOS Project (GPL).\n" +
                    "iMac firmware: OpenBIOS (GPL v2; openbios.org) and its Mac OS screen driver © Benjamin Herrenschmidt (GPL v2).\n" +
                    "486 and Pentium PC firmware: SeaBIOS and SeaVGABIOS © Kevin O'Connor and contributors (LGPL v3; source at seabios.org).\n" +
                    "Atari TOS © Atari Corp.\n" +
                    "Macintosh Plus ROM, System 6.0.8 and System 3.0 © Apple.\n" +
                    "Amiga Kickstart 1.3 and 2.04 © Commodore-Amiga (now Cloanto).\n" +
                    "DMS unpacking from xDMS by Andre Rodrigues de la Rocha (public domain).\n" +
                    "MSX and MSX2 BIOS, MSX BASIC and Disk BASIC © Microsoft / ASCII.\n" +
                    "Atom kernel, BASIC, floating point and DOS ROMs, and the System 3 and 5's DOS and BASIC © Acorn Computers.\n" +
                    "C16 / Plus/4 BASIC 3.5, KERNAL and 3-plus-1 © Commodore (now Cloanto).\n" +
                    "C128 BASIC 7.0, KERNAL and character ROMs © Commodore (now Cloanto).\n" +
                    "Victor 9000 BIOS, floppy and keyboard ROMs © Victor Business Products.\n" +
                    "MAX-80 boot ROM © Lobo Systems; device logic after lobo_max80 by Fletto (MIT).\n" +
                    "Apricot PC boot ROM © ACT (Applied Computer Techniques).\n" +
                    "RISC OS 3.11 © Acorn Computers (now RISC OS Developments).\n" +
                    "Triple X Caretaker ROM © Torch Computers.\n" +
                    "Commodore 900 boot ROM © 1977-1995 Robert Swartz (BSD licence).\n" +
                    "Olivetti M20 boot ROM © Olivetti; the monitor in it © 2026 Salvatore Paxia.\n" +
                    "Plexus P/20 boot ROMs © Plexus Computers; hardware model after plexus-p20 by Sprite_tm (MIT).\n" +
                    "RM 380Z, LINK 480Z and Nimbus ROMs © Research Machines; hardware details from MAME's RM drivers (BSD-3-Clause).\n" +
                    "Osborne 1 and Executive ROMs © Osborne Computer Corporation; Kaypro II ROMs © Non-Linear Systems; hardware details from MAME's osborne1, osbexec and kaypro drivers (BSD-3-Clause).\n" +
                    "Sorcerer monitor and ROM PACs © Exidy.\n" +
                    "CuteMouse driver © its authors (GPL).\n" +
                    "Included for personal use with this emulator."
            ))
            .setPositiveButton("OK", null)
            .setNeutralButton("Open-source licences") { _, _ -> ui.post { showLicences() } })
    }

    /** The notices for the open-source work in Kilobyte (assets/licenses/NOTICES.txt). */
    private fun showLicences() {
        fun asset(name: String) = runCatching { assets.open("licenses/$name").bufferedReader().readText() }.getOrDefault("")
        // The notices, then the full licence texts and notices they refer to.
        val parts = listOf(
            "seabios.txt" to "SeaBIOS", "seabios-copyright.txt" to "SeaBIOS copyright holders",
            "emutos.txt" to "EmuTOS", "open-roms-LICENSE" to "Open ROMs", "opencoherent.txt" to "OpenCoherent", "cpm.txt" to "CP/M",
            "GPL-2.0.txt" to "GNU General Public License, version 2",
            "GPL-3.0.txt" to "GNU General Public License, version 3",
            "LGPL-3.0.txt" to "GNU Lesser General Public License, version 3")
        val all = StringBuilder(asset("NOTICES.txt"))
        for ((file, title) in parts) {
            val body = asset(file)
            if (body.isNotEmpty()) all.append("\n\n============================================================\n")
                .append(title).append("\n\n").append(body)
        }
        // (made in the dialog's own theme, so the text takes its colour, not the activity's)
        val themed = dialogContext()
        val text = android.widget.TextView(themed).apply {
            this.text = all
            textSize = 11f
            setTextIsSelectable(true)
            setPadding(48, 16, 48, 16)
        }
        val d = show(dialog().setTitle("Open-source licences").setView(android.widget.ScrollView(themed).apply { addView(text) })
            .setNeutralButton("Save source code") { _, _ -> saveSources() }
            .setPositiveButton("OK", null))
        d.window?.setLayout(android.view.ViewGroup.LayoutParams.MATCH_PARENT, android.view.ViewGroup.LayoutParams.MATCH_PARENT)
    }

    // Copies the source code shipped inside the app (for the GPL v2 programs)
    // to KilobyteDuo/Sources.
    private fun saveSources() {
        val dir = File(Storage.root, "Sources")
        val saved = runCatching {
            dir.mkdirs()
            val zips = assets.list("licenses").orEmpty().filter { it.endsWith(".zip") }
            for (z in zips) assets.open("licenses/$z").use { i -> File(dir, z).outputStream().use { o -> i.copyTo(o) } }
            zips.size
        }
        toast(saved.fold({ "Source code saved to ${Product.FOLDER}/Sources ($it file${if (it == 1) "" else "s"})" }, { "Couldn't save: ${it.message}" }))
    }

    private fun swapScreens() {
        prefs.swapScreens = !prefs.swapScreens
        buildLayout()
    }

    private fun applyFastLoad() {
        emu.blendFrames = prefs.blend(profile)
        if (profile.hasTvStandard) emu.setOptionValue(NativeMachine.OPT_VIDEO, if (prefs.ntsc(profile)) 1 else 0)
        emu.setOption(NativeMachine.OPT_FAST_LOAD, prefs.fastLoad)
        emu.setOption(NativeMachine.OPT_AUTO_TAPE, true)
        emu.setOptionValue(NativeMachine.OPT_JOY_PORT, prefs.joyPort)
        emu.setOption(NativeMachine.OPT_TRUE_DRIVE, prefs.trueDrive)
        if (profile === AmigaProfile) emu.setOption(NativeMachine.OPT_SECOND_DRIVE, prefs.amigaDf1)
        if (profile === PentiumProfile || profile === IMacProfile) applyPentium()
        if (profile === AltairProfile) emu.setOptionValue(NativeMachine.OPT_VDM1, if (prefs.altairVdm1) 1 else 0)
        if (profile === ElectronProfile) {
            emu.setOptionValue(NativeMachine.OPT_ELK_ADFS, prefs.elkAdfs)
            emu.setOptionValue(NativeMachine.OPT_ELK_DFS, prefs.elkDfs)
        }
        if (profile === BbcProfile) emu.setOptionValue(NativeMachine.OPT_SECOND_PROCESSOR, prefs.bbcCopro)
        if (profile === BbcProfile) {
            emu.setOptionValue(NativeMachine.OPT_SIDEWAYS_RAM, if (prefs.bbcSidewaysRam) 1 else 0)
            emu.setOptionValue(NativeMachine.OPT_FDC_8271, if (prefs.bbc8271) 1 else 0)
            emu.setOptionValue(NativeMachine.OPT_MUSIC5000, if (prefs.bbcMusic5000) 1 else 0)
            emu.setOptionValue(NativeMachine.OPT_TELETEXT, if (prefs.bbcTeletext) 1 else 0)
            applyTeletextServer()
            applyTeletextServices(fetch = true)
        }
        emu.fastTape = prefs.fastLoad
        restoreDrive1()
    }

    // ---- Drive B / DF1: (the MAX-80, the Amiga's external drive)
    private var lastWrittenDrive1: ByteArray? = null

    private fun driveName() = if (profile === AmigaProfile) "DF1:" else if (profile === BbcProfile) "drive 1" else "drive B"

    /** Put back the disk that was in drive B last time (it stays until ejected). */
    private fun restoreDrive1() {
        if (emu.floppyDrives() < 2 || emu.driveLoaded(1)) return
        val path = prefs.drive1Path(profile)
        if (path.isEmpty()) return
        val f = File(path)
        try {
            if (!f.exists() || emu.driveLoad(1, f.readBytes(), f.extension.lowercase()) != null) prefs.setDrive1Path(profile, "")
            else lastWrittenDrive1 = null
        } catch (_: Exception) {
            prefs.setDrive1Path(profile, "")
        }
    }

    private fun insertDrive1(f: File) {
        try {
            if (f.extension.lowercase() != "zip") { putInDrive1(f.name, f.readBytes(), f.absolutePath); return }
            // this computer's disks in the ZIP: ask which, as opening one does
            val disks = drive1Disks(unzipAllSupported(f.readBytes()))
            when {
                disks.isEmpty() -> error("No ${profile.familyName} disk in ${f.name}")
                disks.size == 1 -> putInDrive1(disks[0].first, disks[0].second, "")
                else -> show(dialog().setTitle("Put in ${driveName()} from ${f.name}:")
                    .setItems(disks.map { it.first }.toTypedArray()) { _, which -> putInDrive1(disks[which].first, disks[which].second, "") }
                    .setNegativeButton("Cancel", null))
            }
        } catch (e: Exception) {
            error(e.message ?: e.toString())
        }
    }

    private fun drive1Disks(files: List<Pair<String, ByteArray>>) = files.filter { (n, d) ->
        val ext = n.substringAfterLast('.', "").lowercase()
        ext in MEDIA && ext !in TAPE_TYPES && Machines.forFile(ext, d, profile) === profile
    }

    /** path: the file it's written back to ("" for a disk from a ZIP). */
    private fun putInDrive1(name: String, data: ByteArray, path: String) {
        saveModifiedDisk()
        val ext = name.substringAfterLast('.', "").lowercase()
        val err = emu.driveLoad(1, data, ext)
        if (err != null) { error(err); return }
        prefs.setDrive1Path(profile, if (path.isNotEmpty() && ext in WRITABLE_DISKS) path else "")
        lastWrittenDrive1 = null
        toast("$name is in ${driveName()}")
    }

    // The Teletext Adapter's live source: a packet server (as BeebEm's), channel n on port+n.
    private fun applyTeletextServer() {
        val s = prefs.teletextServer.trim()
        if (!prefs.bbcTeletext || s.isEmpty()) { NativeMachine.nTeletextServer(null, 0); return }
        val c = s.lastIndexOf(':')
        val host = if (c > 0) s.substring(0, c) else s
        val port = if (c > 0) s.substring(c + 1).toIntOrNull() ?: 19761 else 19761
        Thread { NativeMachine.nTeletextServer(host, port) }.start()     // (looking the name up can take a moment)
    }

    // ---- Teletext services: VBIT2's (NMS Ceefax, Teefax, Oracle...) on the adapter's channels.
    private val ttxUpdate = Runnable { applyTeletextServices(fetch = true) }
    @Volatile private var ttxFetching = false

    /** Puts each channel's service on air from the pages kept here and, with fetch, brings them up to date first. */
    private fun applyTeletextServices(fetch: Boolean) {
        ui.removeCallbacks(ttxUpdate)
        val chosen = (0..3).map { ch -> if (profile === BbcProfile && prefs.bbcTeletext) TeletextServices.byPath(prefs.teletextChannel(ch)) else null }
        val root = filesDir
        // What's here already goes on air at once (so it works offline too).
        for (ch in 0..3) {
            val s = chosen[ch]
            if (s == null) NativeMachine.nTeletextService(ch, null, null)
            else if (TeletextServices.folder(root, s).isDirectory) NativeMachine.nTeletextService(ch, TeletextServices.folder(root, s).path, s.name)
        }
        if (chosen.all { it == null }) return
        if (fetch && !ttxFetching) {
            ttxFetching = true
            Thread {
                val failed = ArrayList<String>()
                val changed = HashSet<String>()
                for (s in chosen.filterNotNull().distinctBy { it.path }) {
                    try { if (TeletextServices.update(root, s)) changed += s.path }
                    catch (e: Exception) { failed += s.name }
                }
                ttxFetching = false
                ui.post {
                    for (ch in 0..3) {
                        val s = chosen[ch] ?: continue
                        if (s.path in changed && TeletextServices.byPath(prefs.teletextChannel(ch)) === s)
                            NativeMachine.nTeletextService(ch, TeletextServices.folder(root, s).path, s.name)
                    }
                    if (failed.isNotEmpty()) toast("Teletext: couldn't fetch " + failed.joinToString() + " (is the internet reachable?)")
                }
            }.start()
        }
        ui.postDelayed(ttxUpdate, 10 * 60 * 1000L)     // (VBIT2 checks every 5 minutes; every 10 is plenty here)
    }

    private fun teletextChannelsMenu() {
        val items = (0..3).map { ch ->
            val s = TeletextServices.byPath(prefs.teletextChannel(ch))
            MenuItem("Channel ${ch + 1}: ${s?.name ?: "off (capture file or server)"}", stay = true) { teletextChannelPick(ch) }
        }
        show(dialog().setTitle("Teletext channels")
            .setItems(items.map { it.label }.toTypedArray()) { _, which -> items[which].action() }
            .setNegativeButton("Back", null))
    }

    private fun teletextChannelPick(ch: Int) {
        val names = listOf("Off (a capture file or the server)") + TeletextServices.ALL.map { it.name }
        val now = TeletextServices.ALL.indexOfFirst { it.path == prefs.teletextChannel(ch) } + 1
        show(dialog().setTitle("Channel ${ch + 1}")
            .setSingleChoiceItems(names.toTypedArray(), now) { d, which ->
                d.dismiss()
                val s = if (which == 0) null else TeletextServices.ALL[which - 1]
                prefs.setTeletextChannel(ch, s?.path ?: "")
                if (s != null) toast("Fetching ${s.name}… then *TELETEXT on the BBC Micro (channel ${ch + 1})")
                applyTeletextServices(fetch = true)
                ui.post { teletextChannelsMenu() }
            }
            .setNegativeButton("Back") { _, _ -> ui.post { teletextChannelsMenu() } })
    }

    private fun teletextServerDialog() {
        val box = android.widget.EditText(dialogContext()).apply {
            setText(prefs.teletextServer)
            hint = "host:port (channel 1 on port, 2 on port+1...)"
            isSingleLine = true
            inputType = android.text.InputType.TYPE_CLASS_TEXT or android.text.InputType.TYPE_TEXT_VARIATION_URI
        }
        val frame = android.widget.FrameLayout(this).apply { setPadding(48, 16, 48, 0); addView(box) }
        show(dialog().setTitle("Teletext packet server")
            .setMessage("Live teletext from a packet server (the TCP stream BeebEm takes, e.g. from a RetroBeeb Server or vbit2). Leave it empty to use only capture files (.T42, loaded like a disc).")
            .setView(frame)
            .setPositiveButton("OK") { _, _ ->
                prefs.teletextServer = box.text.toString().trim()
                applyTeletextServer()
                toast(if (prefs.teletextServer.isEmpty()) "No teletext server" else "Tuning to ${prefs.teletextServer}")
            }
            .setNegativeButton("Cancel", null))
    }

    // The BBC's second processors whose ROMs are here, to choose between.
    /** The Z80 Second Processor for a CP/M disc, fitted (which resets the BBC and starts the disc); what to say about it. */
    private fun fitZ80(ok: String): String {
        if (emu.getOption(NativeMachine.OPT_FDC_8271) > 0) return "CP/M needs the 1770 disc interface: turn the 8271 off, then choose the Z80 Second Processor"
        if (emu.getOption(NativeMachine.OPT_SECOND_PROCESSOR) < 0) return "CP/M needs a BBC B, B+ or Master with the Z80 Second Processor"
        prefs.bbcCopro = 3
        emu.setOptionValue(NativeMachine.OPT_SECOND_PROCESSOR, 3)
        return ok
    }

    private fun coproItems(): List<MenuItem> {
        val have = emu.getOption(NativeMachine.OPT_SECOND_PROCESSORS)
        val now = emu.getOption(NativeMachine.OPT_SECOND_PROCESSOR)
        return (0..7).filter { it == 0 || have and (1 shl (it - 1)) != 0 }.map { k ->
            MenuItem((if (k == now) "✓ " else "") + COPRO_NAMES[k]) {
                prefs.bbcCopro = k
                saveModifiedDisk()
                emu.setOptionValue(NativeMachine.OPT_SECOND_PROCESSOR, k)
                toast(if (k == 0) "No second processor (reset)" else "${COPRO_NAMES[k]} (reset)")
            }
        }
    }

    private fun drive1Items(): List<MenuItem> {
        val items = ArrayList<MenuItem>()
        items += MenuItem("Insert a disk…") { browseFiles("Disk for ${driveName()}") { files -> files.firstOrNull()?.let { insertDrive1(it) } } }
        if (profile === AmigaProfile || profile === Max80Profile) items += MenuItem("New blank disk") { newDrive1Disk() }
        else if (blankKinds().isNotEmpty()) items += MenuItem("New blank disk…") { newDrive1BlankDisk() }
        // the disks of the ZIP that's open
        for ((n, d) in drive1Disks(mediaSet)) items += MenuItem(n) { putInDrive1(n, d, "") }
        if (emu.driveLoaded(1)) items += MenuItem("Eject") {
            saveModifiedDisk()
            emu.driveEject(1)
            prefs.setDrive1Path(profile, "")
            toast("${driveName()} ejected")
        }
        return items
    }

    /** One of this computer's blank disks (BlankDisks) in its folder, put in the second drive. */
    private fun newDrive1BlankDisk() {
        val kinds = blankKinds()
        show(dialog().setTitle("New blank disk")
            .setItems(kinds.map { it.label }.toTypedArray()) { _, which ->
                val k = kinds[which]
                withStorageAccess {
                    try {
                        val folder = profile.familyName.replace(Regex("[^A-Za-z0-9+ -]"), "").trim()
                        val ext0 = File(Storage.root, folder)
                        val dir = if (Storage.ready() && (ext0.isDirectory || ext0.mkdirs())) ext0
                            else File(filesDir, "blank").apply { mkdirs() }
                        val stem = if (BlankDisks.isCpm(k)) "CPM" else "Blank"
                        var n = 1
                        while (File(dir, "$stem$n.${k.ext}").exists()) n++
                        val f = File(dir, "$stem$n.${k.ext}")
                        f.writeBytes(k.asset?.let { a -> bundled(a) } ?: k.make("BLANK$n"))
                        insertDrive1(f)
                    } catch (e: Exception) {
                        error(e.message ?: e.toString())
                    }
                }
            }
            .setNegativeButton("Cancel", null))
    }

    /** A blank disk in this computer's folder, put in drive B / DF1:. */
    private fun newDrive1Disk() {
        withStorageAccess {
            try {
                val folder = profile.familyName.replace(Regex("[^A-Za-z0-9+ -]"), "").trim()
                val ext0 = File(Storage.root, "$folder")
                val dir = if (Storage.ready() && (ext0.isDirectory || ext0.mkdirs())) ext0
                    else File(filesDir, "blank").apply { mkdirs() }
                val amiga = profile === AmigaProfile
                val ext = if (amiga) "adf" else "imd"
                var n = 1
                while (File(dir, "Blank$n.$ext").exists()) n++
                val f = File(dir, "Blank$n.$ext")
                f.writeBytes(if (amiga) ByteArray(901120) else NativeMachine.nMax80BlankDisk())
                insertDrive1(f)
                toast(if (amiga) "${f.name} is in DF1:. Format it from the Workbench" else "${f.name} is in drive B: format it (LDOS: FORMAT :1)")
            } catch (e: Exception) {
                error(e.message ?: e.toString())
            }
        }
    }

    private fun toggleTape() {
        if (!emu.tapeLoaded()) { toast("No tape inserted"); return }
        val play = !emu.tapePlaying()
        emu.tapePlay(play)
        panel.setTapeState(true, play)
    }

    private fun toast(msg: String) = Toast.makeText(this, msg, Toast.LENGTH_SHORT).show()

    private fun error(msg: String) {
        show(dialog().setTitle("Couldn't load").setMessage(msg).setPositiveButton("OK", null))
    }

    // ------------------------------------------------------------ files

    /** The browsers read the device's storage directly, which needs "All files access". */
    private var afterStorageAccess: (() -> Unit)? = null

    // ------------------------------------------------------------ import (Play edition)

    private var importInto: File? = null
    private var importDone: ((Int) -> Unit)? = null

    /** The system's picker; the files chosen are copied into `dir`, then done(count). */
    fun importFiles(dir: File, done: (Int) -> Unit) {
        importInto = dir
        importDone = done
        val i = Intent(Intent.ACTION_OPEN_DOCUMENT).apply {
            addCategory(Intent.CATEGORY_OPENABLE)
            type = "*/*"
            putExtra(Intent.EXTRA_ALLOW_MULTIPLE, true)
        }
        try { startActivityForResult(i, REQUEST_IMPORT) } catch (e: Exception) { toast("No file picker on this device") }
    }

    @Deprecated("Deprecated in Java")
    override fun onActivityResult(requestCode: Int, resultCode: Int, data: Intent?) {
        super.onActivityResult(requestCode, resultCode, data)
        if (requestCode != REQUEST_IMPORT) return
        val dir = importInto ?: return
        val done = importDone
        importInto = null; importDone = null
        if (resultCode != RESULT_OK || data == null) return
        val uris = ArrayList<Uri>()
        data.clipData?.let { c -> for (i in 0 until c.itemCount) uris += c.getItemAt(i).uri }
        if (uris.isEmpty()) data.data?.let { uris += it }
        toast("Importing ${uris.size} file" + if (uris.size == 1) "…" else "s…")
        Thread {
            var n = 0
            dir.mkdirs()
            for (u in uris) try {
                var name = "imported"
                contentResolver.query(u, arrayOf(android.provider.OpenableColumns.DISPLAY_NAME), null, null, null)?.use { c ->
                    if (c.moveToFirst()) c.getString(0)?.let { name = it.replace('/', '_') }
                }
                var dest = File(dir, name)
                var k = 2
                while (dest.exists()) { dest = File(dir, name.substringBeforeLast('.') + " ($k)" + name.substringAfterLast('.', "").let { if (it.isEmpty() || it == name) "" else ".$it" }); k++ }
                contentResolver.openInputStream(u)?.use { inp -> dest.outputStream().use { inp.copyTo(it) } }
                n++
            } catch (e: Exception) {
            }
            ui.post { toast("Imported $n file" + if (n == 1) "" else "s"); done?.invoke(n) }
        }.start()
    }

    private fun withStorageAccess(then: () -> Unit) {
        if (Storage.ready()) { then(); return }
        show(dialog().setTitle("Allow access to your games")
            .setMessage(
                "${Product.NAME} reads games and ROMs straight from your storage and SD card.\n\n" +
                    "On the next screen, switch on \"Allow access to manage all files\", then come back."
            )
            .setPositiveButton("Continue") { _, _ ->
                afterStorageAccess = then
                try {
                    startActivity(Intent(Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION, Uri.parse("package:$packageName")))
                } catch (e: Exception) {
                    startActivity(Intent(Settings.ACTION_MANAGE_ALL_FILES_ACCESS_PERMISSION))
                }
            }
            .setNegativeButton("Cancel", null))
    }

    /** Our own game browser, starting on the current computer's games folder. */
    private fun openFile() {
        // Picked from the settings panel: close it first, then open the browser once it has gone.
        settingsPanel?.let { it.dismiss(); ui.post { openFile() }; return }
        if (openDialogs > 0) return
        withStorageAccess {
            installIncludedDiscs()
            FileBrowser(this, prefs, profile, present = { b -> show(b) },
                onLoad = { f, fam ->
                    currentGameFile = null
                    loadHint = fam
                    loadUri(Uri.fromFile(f))
                    currentGameFile = f
                    // A disk opened straight from the folder: its changes go back into that file.
                    val ext = f.name.substringAfterLast('.', "").lowercase()
                    if (ext in WRITABLE_DISKS && prefs.currentExt == ext && f.canWrite()) {
                        prefs.diskSourcePath = f.absolutePath
                        lastWrittenDisk = null
                    }
                    if (ext in TAPE_TYPES && f.canWrite()) { prefs.tapeSourcePath = f.absolutePath; lastWrittenTape = null }
                    if (isHardDiskFile(f)) hardDiskPath = f.absolutePath
                    playTicks = 0
                    FileBrowser.markPlayed(this, f)
                }).show()
        }
    }

    /**
     * The discs (and the odd ROM) that come with the app, in assets/discs:
     * copied once into an "Included discs" folder in the BBC's games folder
     * (made, and set as its games folder, when there isn't one), where the
     * browser shows them with the rest. Files already there are left alone,
     * so a disc that's been written to keeps its changes.
     */
    private fun installIncludedDiscs() {
        val names = try { assets.list("discs").orEmpty() } catch (e: java.io.IOException) { emptyArray() }
        if (names.isEmpty() || !Storage.ready()) return
        if (prefs.includedDiscs == BuildConfig.VERSION_NAME) return
        val bbc = Machines.forFamily("bbc")
        var home = prefs.folder(bbc)
        if (home.isEmpty() || !File(home).isDirectory) {
            home = Storage.gamesFolder(bbc.familyName).absolutePath
            prefs.setFolder(bbc, home)
        }
        val dir = File(home, "Included discs").apply { mkdirs() }
        Thread {
            var n = 0
            for (name in names) {
                val f = File(dir, name)
                if (f.exists()) continue
                try {
                    assets.open("discs/$name").use { i -> f.outputStream().use { o -> i.copyTo(o) } }
                    n++
                } catch (e: java.io.IOException) { f.delete() }
            }
            prefs.includedDiscs = BuildConfig.VERSION_NAME
            if (n > 0) ui.post { toast("$n included disc${if (n == 1) "" else "s"} put in ${dir.name}") }
        }.start()
    }

    /** The computer whose tab a game was picked from (decides shared formats). */
    private var loadHint: MachineProfile? = null

    /** The game file chosen in the browser, for its picture. */
    private var currentGameFile: File?
        get() = prefs.currentGamePath.takeIf { it.isNotEmpty() }?.let { File(it) }
        set(v) { prefs.currentGamePath = v?.absolutePath ?: "" }
    private var playTicks = 0

    private fun saveShot(game: File) {
        try {
            val f = FileBrowser.shotFile(this, game)
            f.outputStream().use { emu.snapshot().compress(android.graphics.Bitmap.CompressFormat.PNG, 100, it) }
            FileBrowser.invalidate(f)
        } catch (e: Exception) {
        }
    }

    /** The browser in "pick files" mode (ROMs). */
    private fun browseFiles(title: String, then: (List<File>) -> Unit) {
        withStorageAccess {
            FileBrowser(this, prefs, profile, present = { b -> show(b) }, pickTitle = title, onPick = then).show()
        }
    }

    private fun displayName(uri: Uri): String {
        contentResolver.query(uri, arrayOf(OpenableColumns.DISPLAY_NAME), null, null, null)?.use { c ->
            if (c.moveToFirst()) c.getString(0)?.let { return it }
        }
        return uri.lastPathSegment?.substringAfterLast('/') ?: "file"
    }

    /** Every disk/tape/snapshot found in the last ZIP loaded, for swapping disks. */
    private var mediaSet: List<Pair<String, ByteArray>> = emptyList()

    /** Name of the file picked (e.g. the ZIP), for clues like "(USA)". */
    private var outerName = ""

    private fun loadUri(uri: Uri) {
        try {
            // 486 and Pentium PC CDs and hard disks are big: the computer reads them from the file itself.
            val file = if (uri.scheme == "file") uri.path?.let { File(it) } else null
            if (file != null && loadIdePcByPath(file)) return
            val name = displayName(uri)
            if (loadTriplexDisc(uri, file, name)) return
            outerName = name
            var bytes = contentResolver.openInputStream(uri)?.use { it.readBytes() }
                ?: throw IllegalStateException("Can't read the file")
            if (name.substringAfterLast('.', "").lowercase() == "gz") {
                // A gzipped file (e.g. a Plexus disk image): load what's inside.
                bytes = java.util.zip.GZIPInputStream(bytes.inputStream()).use { it.readBytes() }
                mediaSet = emptyList()
                loadBytes(name.substringBeforeLast('.'), bytes)
                return
            }
            if (name.substringAfterLast('.', "").lowercase() == "zip" && isSolTapeZip(bytes)) {
                // A Sol-20 tape that lists its programs as ENT files beside it: the computer takes the whole ZIP.
                mediaSet = emptyList()
                loadBytes(name.substringBeforeLast('.') + ".svz", bytes)
                return
            }
            if (name.substringAfterLast('.', "").lowercase() == "zip" && isNewBrainTapeZip(bytes)) {
                // A NewBrain tape kept as its files and their order (_dir.txt): the computer takes the whole ZIP.
                mediaSet = emptyList()
                loadBytes(name.substringBeforeLast('.') + ".nbt", bytes)
                return
            }
            if (name.substringAfterLast('.', "").lowercase() == "zip" && isTiCartridgeZip(bytes)) {
                // A TI-99 cartridge made of several files (C, D and G parts, or an RPK's layout): the computer takes the whole ZIP.
                mediaSet = emptyList()
                loadBytes(name.substringBeforeLast('.') + ".rpk", bytes)
                return
            }
            if (name.substringAfterLast('.', "").lowercase() == "bin" && (loadHint ?: profile) === Ti99Profile && loadTiCartridgeParts(uri, name, bytes)) return
            if (name.substringAfterLast('.', "").lowercase() == "zip") {
                val all = unzipAllSupported(bytes)
                if (all.isEmpty() && (loadHint == null || loadHint === PcProfile) && zipHasPcProgram(bytes)) {
                    loadPcProgramZip(name, bytes)
                    return
                }
                if (all.isEmpty()) throw IllegalStateException("No supported file inside $name")
                mediaSet = all
                if (all.size == 1) { loadBytes(all[0].first, all[0].second); return }
                if (loadVic20CartridgeSet(all)) return
                // Several disks or tapes: ask which to start with.
                show(dialog().setTitle("$name has ${all.size} files – start with:")
                    .setItems(all.map { it.first }.toTypedArray()) { _, which ->
                        loadBytes(all[which].first, all[which].second)
                    })
                return
            }
            mediaSet = emptyList()
            loadBytes(name, bytes)
        } catch (e: Exception) {
            error(e.message ?: e.toString())
        }
    }

    /** A ZIP holding a Sol-20 tape (.SVT) and the ENT files it may name. */
    private fun isSolTapeZip(zip: ByteArray): Boolean {
        var svt = false; var ent = false
        try {
            ZipInputStream(ByteArrayInputStream(zip)).use { z ->
                while (true) {
                    val e = z.nextEntry ?: break
                    val n = e.name.substringAfterLast('/').lowercase()
                    if (n.endsWith(".svt")) svt = true else if (n.endsWith(".ent")) ent = true
                }
            }
        } catch (_: Exception) { return false }
        return svt && ent
    }

    /** A ZIP holding a NewBrain tape: a _dir.txt and the tape files it lists. */
    private fun isNewBrainTapeZip(zip: ByteArray): Boolean {
        var dir = false; var tapes = 0
        try {
            ZipInputStream(ByteArrayInputStream(zip)).use { z ->
                while (true) {
                    val e = z.nextEntry ?: break
                    val n = e.name.substringAfterLast('/').lowercase()
                    if (n == "_dir.txt") dir = true
                    else if (n.endsWith(".bas") || n.endsWith(".dat")) tapes++
                }
            }
        } catch (_: Exception) { return false }
        return dir && tapes > 0
    }

    /** A ZIP holding a TI-99 cartridge: an RPK layout, or (with the TI chosen) its C/D/G or banked ROM files. */
    private fun isTiCartridgeZip(zip: ByteArray): Boolean {
        var layout = false; var parts = 0
        try {
            ZipInputStream(ByteArrayInputStream(zip)).use { z ->
                while (true) {
                    val e = z.nextEntry ?: break
                    val n = e.name.substringAfterLast('/').lowercase()
                    if (n == "layout.xml") layout = true
                    if (n.endsWith(".bin") && Ti99Profile.binType(n) != "bin") parts++
                }
            }
        } catch (_: Exception) { return false }
        return layout || (parts > 0 && (loadHint ?: profile) === Ti99Profile)
    }

    /**
     * A TI-99 cartridge's C, D and G files usually sit side by side: opening
     * one plugs in all of them.
     */
    private fun loadTiCartridgeParts(uri: Uri, name: String, bytes: ByteArray): Boolean {
        val type = Ti99Profile.binType(name)
        if (type !in setOf("binc", "bind", "bing")) return false
        val file = if (uri.scheme == "file") uri.path?.let { File(it) } else null
        val dir = file?.parentFile ?: return false
        val stem = name.substringBeforeLast('.').dropLast(1).lowercase()
        val parts = (dir.listFiles() ?: return false).filter {
            val n = it.name.lowercase()
            n.endsWith(".bin") && n.substringBeforeLast('.').dropLast(1) == stem && Ti99Profile.binType(n) in setOf("binc", "bind", "bing")
        }
        if (parts.size < 2) return false
        try {
            saveModifiedDisk()
            if (profile !== Ti99Profile) switchTo(Ti99Profile, prefs.model(Ti99Profile))
            // ROM first, then its second bank, then the GROMs; the last one restarts the computer.
            val ordered = parts.sortedBy { when (Ti99Profile.binType(it.name)) { "binc" -> 0; "bind" -> 1; else -> 2 } }
            for ((i, f) in ordered.withIndex()) {
                val data = if (f.name == name) bytes else f.readBytes()
                val err = emu.load(data, Ti99Profile.binType(f.name), i == ordered.size - 1)
                if (err != null) throw IllegalStateException(err)
            }
            prefs.gameName = name.substringBeforeLast('.')
            sessionFile().delete()
            prefs.sessionGame = ""
            toast("Cartridge inserted")
        } catch (e: Exception) {
            error(e.message ?: e.toString())
        }
        return true
    }

    /**
     * VIC-20 cartridges often come as several ROM files (e.g. one for $6000
     * and one for $A000): plug them all in together.
     */
    private fun loadVic20CartridgeSet(files: List<Pair<String, ByteArray>>): Boolean {
        fun addr(d: ByteArray) = if (d.size >= 2) (d[0].toInt() and 0xFF) or ((d[1].toInt() and 0xFF) shl 8) else -1
        val parts = files.filter { it.first.substringAfterLast('.', "").lowercase() == "prg" }
        if (parts.size != files.size || parts.size < 2) return false
        if (!parts.all { addr(it.second) in setOf(0x2000, 0x4000, 0x6000, 0xA000) }) return false
        try {
            saveModifiedDisk()
            if (profile !== Vic20Profile) switchTo(Vic20Profile, prefs.model(Vic20Profile))
            // The $A000 part last: inserting it restarts the computer.
            val ordered = parts.sortedBy { if (addr(it.second) == 0xA000) 1 else 0 }
            for ((i, part) in ordered.withIndex()) {
                val err = emu.load(part.second, "prg", i == ordered.size - 1)
                if (err != null) throw IllegalStateException(err)
            }
            prefs.gameName = parts[0].first.substringBeforeLast('.').substringBeforeLast('-')
            sessionFile().delete()
            prefs.sessionGame = ""
            toast("Cartridge inserted")
        } catch (e: Exception) {
            error(e.message ?: e.toString())
        }
        return true
    }

    private fun loadBytes(name: String, bytes: ByteArray) {
        saveModifiedDisk()
        prefs.diskSourcePath = ""
        lastWrittenDisk = null
        if (name.substringAfterLast('.', "").lowercase() in TAPE_TYPES) { prefs.tapeSourcePath = ""; lastWrittenTape = null }
        try {
            val ext = name.substringAfterLast('.', "").lowercase()
            if (ext !in SUPPORTED) throw IllegalStateException(
                "Unsupported file type: .$ext\n\nSupported: TAP, TZX, PZX, CSW, Z80, SNA, SZX, RZX, DSK, TRD, SCL, MDR (Spectrum); MDV (QL); CDT, DSK, SNA (CPC); " +
                    "PRG, T64, D64, NIB, G64, TAP, CRT (C64); PRG, TAP, D64, CRT, A0 (VIC-20); SSD, DSD, UEF (BBC Micro); DSK, DO, PO, NIB, WOZ (Apple II); P, 81, P81 (ZX81); ATR, XEX, CAS, CAR, ROM (Atari 800XL); UEF (Electron); TAP (Oric); CAS, CCC, ROM (Dragon); CAS, CCC, ROM (CoCo); CAS, CMD (TRS-80); IMG, IMA, HDD, VHD, ZIP of DOS files (PC); ZIP"
            )
            val target = Machines.forFile(ext, bytes, loadHint ?: profile) ?: throw IllegalStateException("Unsupported file type: .$ext")
            saveModifiedDisk()
            // Switch computer if needed. Tapes and disks start on the chosen model;
            // snapshots choose their own.
            if (target === AmigaProfile && ext == "hdf" && profile !== AmigaProfile) switchTo(AmigaProfile, prefs.model(AmigaProfile))
            else if (target === PcwProfile && Machines.isPcw9512Disk(bytes) && (profile !== PcwProfile || emu.model != 9512)) switchTo(PcwProfile, 9512)
            else if (target !== profile) switchTo(target, prefs.model(target))
            else if (ext in MEDIA && emu.model != prefs.model(target)) emu.model = prefs.model(target)
            if (target.hasTvStandard) {
                // "(USA)" / "NTSC" or "(Europe)" / "PAL" in the name picks the TV standard.
                val n = (outerName + " " + name).lowercase()
                val ntsc = when {
                    Regex("\\(usa\\)|ntsc|\\(japan\\)|\\(us\\)").containsMatchIn(n) -> true
                    Regex("\\(europe\\)|\\bpal\\b|\\(uk\\)|\\(germany\\)").containsMatchIn(n) -> false
                    else -> prefs.ntsc(target)
                }
                emu.setOptionValue(NativeMachine.OPT_VIDEO, if (ntsc) 1 else 0)
                matchRefreshRate()
            }
            // A TI-99 .bin's name says which part of the cartridge it is.
            val loadExt = if (target === Ti99Profile && ext == "bin") Ti99Profile.binType(name) else ext
            val err = emu.load(bytes, loadExt, true)
            if (err != null) throw IllegalStateException(err)
            if (ext == "t42") { prefs.bbcTeletext = true; toast("$name is on the Teletext Adapter's channels: *TELETEXT"); return }
            val pcHard = ((target === PcProfile || target === Pc1512Profile || target === Pc1640Profile) && (ext in PC_HARD_DISKS || bytes.size > 2949120)) ||
                (target === ApricotProfile && ext == "hdd") || ((target === M20Profile || target === C900Profile) && (ext == "hdd" || bytes.size > 2949120)) || target === PlexusProfile ||
                (target === ArchimedesProfile && ext == "hdf") ||
                (target === Apple2gsProfile && Apple2gsProfile.isHardDisk(ext, bytes.size)) ||
                (target === AmigaProfile && ext == "hdf") ||
                (target === LisaProfile && LisaProfile.isHardDisk(bytes.size.toLong())) ||
                (target === MacProfile && MacProfile.isHardDisk(ext, bytes, bytes.size.toLong())) ||
                (target === AtariStProfile && ext == "hd") ||
                (target === Apple2Profile && Apple2Profile.isHardDisk(ext, bytes.size.toLong()))
            if (pcHard && (outerName.lowercase().endsWith(".zip") || outerName.lowercase().endsWith(".gz"))) {
                // A hard disk stays in until another replaces it. One from a ZIP
                // (or gzipped) gets a copy we can write to (otherwise it's the file itself).
                val copy = File(when (target) {
                    ApricotProfile -> apricotDir(); M20Profile -> m20Dir(); C900Profile -> c900Dir(); PlexusProfile -> plexusDir(); ArchimedesProfile -> archimedesDir(); Apple2gsProfile -> apple2gsDir(); AmigaProfile -> amigaDir(); LisaProfile -> lisaDir(); MacProfile -> macDir(); AtariStProfile -> stDir(); Apple2Profile -> apple2Dir(); else -> pcDir()
                }, name)
                if (!copy.exists()) copy.writeBytes(bytes)
                hardDiskPath = copy.absolutePath
            }
            prefs.gameName = name.substringBeforeLast('.')
            if (!pcHard) saveCurrentFile(bytes, ext)
            // The new game replaces the old one as the game to resume.
            sessionFile().delete()
            prefs.sessionGame = ""
            toast("Loaded $name")
        } catch (e: Exception) {
            error(e.message ?: e.toString())
        }
    }

    /** Put another disk or tape from the same ZIP in, without restarting. */
    private fun swapMedia() = chooseMedia("Insert disk / tape", mediaSet.filter { it.first.substringAfterLast('.', "").lowercase() in MEDIA })

    private fun chooseMedia(title: String, items: List<Pair<String, ByteArray>>) {
        if (items.isEmpty()) return
        show(dialog().setTitle(title).setItems(items.map { it.first }.toTypedArray()) { _, which ->
            putIn(items[which].first, items[which].second, null)
        })
    }

    /**
     * A disk (in the first drive) or tape put in with the computer left running, as a program that asks
     * for its next disk needs. [file]: where it's written back to, null for one from a ZIP.
     */
    private fun putIn(name: String, data: ByteArray, file: File?): Boolean {
        val ext = name.substringAfterLast('.', "").lowercase()
        if (ext !in MEDIA || ext == "prg") { error("$name isn't a disk or tape: use Open"); return false }
        if (Machines.forFile(ext, data, profile) !== profile) { error("$name is for a different computer"); return false }
        saveModifiedDisk()
        saveModifiedTape()
        val err = emu.load(data, ext, false)
        if (err != null) { error(err); return false }
        val path = if (file != null && file.canWrite()) file.absolutePath else ""
        if (ext in TAPE_TYPES) { prefs.tapeSourcePath = path; lastWrittenTape = null }
        else { prefs.diskSourcePath = if (ext in WRITABLE_DISKS) path else ""; saveCurrentFile(data, ext); lastWrittenDisk = null }
        toast("Inserted $name")
        return true
    }

    /** Opening a game starts the computer again with it; this leaves it running. */
    private fun insertMedia() = browseFiles("Insert a disk or tape") { files ->
        val f = files.firstOrNull() ?: return@browseFiles
        try {
            if (f.extension.lowercase() != "zip") {
                if (putIn(f.name, f.readBytes(), f)) mediaSet = emptyList()
                return@browseFiles
            }
            val all = unzipAllSupported(f.readBytes()).filter { (n, d) ->
                val ext = n.substringAfterLast('.', "").lowercase()
                ext in MEDIA && ext != "prg" && Machines.forFile(ext, d, profile) === profile
            }
            if (all.isEmpty()) { error("No ${profile.familyName} disk or tape in ${f.name}"); return@browseFiles }
            mediaSet = all
            if (all.size == 1) putIn(all[0].first, all[0].second, null) else chooseMedia("Insert from ${f.name}", all)
        } catch (e: Exception) {
            error(e.message ?: e.toString())
        }
    }

    private fun unzipAllSupported(zip: ByteArray): List<Pair<String, ByteArray>> {
        val out = ArrayList<Pair<String, ByteArray>>()
        ZipInputStream(ByteArrayInputStream(zip)).use { z ->
            while (true) {
                val entry = z.nextEntry ?: break
                val n = entry.name.substringAfterLast('/')
                if (!entry.isDirectory && !n.startsWith(".") && n.substringAfterLast('.', "").lowercase() in SUPPORTED) {
                    out += n to z.readBytes()
                }
            }
        }
        return out.sortedBy { it.first.lowercase() }
    }

    private fun unzipFirstSupported(zip: ByteArray): Pair<String, ByteArray>? {
        ZipInputStream(ByteArrayInputStream(zip)).use { z ->
            while (true) {
                val entry = z.nextEntry ?: return null
                val n = entry.name.substringAfterLast('/')
                if (!entry.isDirectory && n.substringAfterLast('.', "").lowercase() in SUPPORTED) {
                    return n to z.readBytes()
                }
            }
        }
    }

    // ------------------------------------------------------------ states & session

    private fun stateDir() = File(filesDir, "states").apply { mkdirs() }
    private fun safeName() = prefs.gameName.ifEmpty { "nogame" }.replace(Regex("[^A-Za-z0-9 ._-]"), "_")
    private fun quickFile() = File(stateDir(), safeName() + ".kbs")

    private fun quickSave() {
        try {
            quickFile().writeBytes(emu.saveState())
            toast("State saved")
        } catch (e: Exception) {
            toast("Save failed: ${e.message}")
        }
    }

    private fun quickLoad() {
        val f = quickFile()
        if (!f.exists()) { toast("No saved state for this game yet"); return }
        if (emu.loadState(f.readBytes())) toast("State loaded") else toast("That save state is not valid")
    }

    private fun currentFile(ext: String) = File(filesDir, "current.$ext")

    private fun saveCurrentFile(bytes: ByteArray, ext: String) {
        filesDir.listFiles()?.filter { it.name.startsWith("current.") }?.forEach { it.delete() }
        currentFile(ext).writeBytes(bytes)
        prefs.currentExt = ext
    }

    private fun sessionFile() = File(filesDir, "autosave.kbs")

    // ------------------------------------------------------------ PC hard disks

    /** Where PC hard disk images live: KilobyteDuo/PC in the user's storage (or app storage). */
    private fun pcDir(): File {
        val ext = File(Storage.root, "PC")
        return if (Storage.ready() && (ext.isDirectory || ext.mkdirs())) ext
            else File(filesDir, "pc").apply { mkdirs() }
    }

    /** The hard disk file of the running computer (PC or Apricot Xi), or "". */
    private var hardDiskPath: String
        get() = when (profile) {
            PcProfile -> prefs.pcHardDisk; Pc1512Profile -> prefs.pc1512HardDisk; Pc1640Profile -> prefs.pc1640HardDisk; Pc486Profile -> prefs.pc486HardDisk; PentiumProfile -> prefs.pentiumHardDisk; IMacProfile -> prefs.imacHardDisk; ApricotProfile -> prefs.apricotHardDisk; PlexusProfile -> prefs.plexusHardDisk; TriplexProfile -> prefs.triplexHardDisk; M20Profile -> prefs.m20HardDisk; C900Profile -> prefs.c900HardDisk
            ArchimedesProfile -> prefs.archimedesHardDisk; Apple2gsProfile -> prefs.apple2gsHardDisk; BbcProfile -> prefs.bbcHardDisk
            AmigaProfile -> amigaHardDisk; LisaProfile -> prefs.lisaHardDisk; MacProfile -> prefs.macHardDisk; AtariStProfile -> prefs.stHardDisk; Apple2Profile -> prefs.apple2HardDisk; else -> ""
        }
        set(v) {
            when (profile) {
                PcProfile -> prefs.pcHardDisk = v; Pc1512Profile -> prefs.pc1512HardDisk = v; Pc1640Profile -> prefs.pc1640HardDisk = v; Pc486Profile -> prefs.pc486HardDisk = v; PentiumProfile -> prefs.pentiumHardDisk = v; IMacProfile -> prefs.imacHardDisk = v; ApricotProfile -> prefs.apricotHardDisk = v; PlexusProfile -> prefs.plexusHardDisk = v; TriplexProfile -> prefs.triplexHardDisk = v; M20Profile -> prefs.m20HardDisk = v; C900Profile -> prefs.c900HardDisk = v
                ArchimedesProfile -> prefs.archimedesHardDisk = v
                BbcProfile -> prefs.bbcHardDisk = v
                Apple2gsProfile -> prefs.apple2gsHardDisk = v
                AmigaProfile -> amigaHardDisk = v
                LisaProfile -> prefs.lisaHardDisk = v
                MacProfile -> prefs.macHardDisk = v
                AtariStProfile -> prefs.stHardDisk = v
                Apple2Profile -> prefs.apple2HardDisk = v
                else -> {}
            }
        }

    private fun hasHardDisks(p: MachineProfile) = p === PcProfile || p === Pc1512Profile || p === Pc1640Profile || isIdePc(p) || p === ApricotProfile || p === PlexusProfile || p === TriplexProfile || p === M20Profile || p === C900Profile || p === ArchimedesProfile || p === Apple2gsProfile || p === BbcProfile ||
        p === LisaProfile || p === AmigaProfile || (p === MacProfile && emu.model == 1) || p === AtariStProfile || (p === Apple2Profile && emu.model != 7)

    private var amigaHardDisk: String
        get() = prefs.amigaHardDisk(emu.model)
        set(v) = prefs.setAmigaHardDisk(emu.model, v)

    /** Where Amiga hard files live: KilobyteDuo/Amiga. */
    private fun amigaDir(): File {
        val ext = File(Storage.root, "Amiga")
        return if (Storage.ready() && (ext.isDirectory || ext.mkdirs())) ext
            else File(filesDir, "amiga").apply { mkdirs() }
    }

    /** Where Apple II hard disk volumes live: KilobyteDuo/AppleII. */
    private fun apple2Dir(): File {
        val ext = File(Storage.root, "AppleII")
        return if (Storage.ready() && (ext.isDirectory || ext.mkdirs())) ext
            else File(filesDir, "apple2").apply { mkdirs() }
    }

    /** Where Atari ST hard disk images live: KilobyteDuo/AtariST. */
    private fun stDir(): File {
        val ext = File(Storage.root, "AtariST")
        return if (Storage.ready() && (ext.isDirectory || ext.mkdirs())) ext
            else File(filesDir, "atarist").apply { mkdirs() }
    }

    /** Where Mac SCSI hard disk images live: KilobyteDuo/Mac. */
    private fun macDir(): File {
        val ext = File(Storage.root, "Mac")
        return if (Storage.ready() && (ext.isDirectory || ext.mkdirs())) ext
            else File(filesDir, "mac").apply { mkdirs() }
    }

    /** Where Lisa ProFile images live: KilobyteDuo/Lisa. */
    private fun lisaDir(): File {
        val ext = File(Storage.root, "Lisa")
        return if (Storage.ready() && (ext.isDirectory || ext.mkdirs())) ext
            else File(filesDir, "lisa").apply { mkdirs() }
    }

    /** A fresh copy of the bundled ProFile with the Lisa Office System, in the Lisa folder. */
    private fun copyLisaOffice(): File {
        var n = 1
        var f = File(lisaDir(), "LisaOffice.dc42")
        while (f.exists()) { n++; f = File(lisaDir(), "LisaOffice$n.dc42") }
        try { assets.open("roms/lisa-office.dc42").use { input -> f.outputStream().use { input.copyTo(it) } } }
        catch (e: java.io.IOException) { throw IllegalStateException("The Lisa Office System disk isn't included in this version of ${Product.NAME}") }
        return f
    }

    /** Where Apple IIGS hard disk images live: KilobyteDuo/AppleIIGS. */
    private fun apple2gsDir(): File {
        val ext = File(Storage.root, "AppleIIGS")
        return if (Storage.ready() && (ext.isDirectory || ext.mkdirs())) ext
            else File(filesDir, "apple2gs").apply { mkdirs() }
    }

    /** Where Archimedes hard disc images live: KilobyteDuo/Archimedes. */
    private fun archimedesDir(): File {
        val ext = File(Storage.root, "Archimedes")
        return if (Storage.ready() && (ext.isDirectory || ext.mkdirs())) ext
            else File(filesDir, "archimedes").apply { mkdirs() }
    }

    /** Where Triple X hard disc images live: KilobyteDuo/TripleX. */
    private fun triplexDir(): File {
        val ext = File(Storage.root, "TripleX")
        return if (Storage.ready() && (ext.isDirectory || ext.mkdirs())) ext
            else File(filesDir, "triplex").apply { mkdirs() }
    }

    /**
     * A Triple X hard disc is up to 1 GB: too big to read whole. Its own file is
     * used where there is one; otherwise it's copied to its folder piece by piece.
     */
    private fun loadTriplexDisc(uri: Uri, file: File?, name: String): Boolean {
        if (!Machines.isAvailable(TriplexProfile)) return false
        val gz = name.lowercase().endsWith(".img.gz")
        if (!gz && !name.lowercase().endsWith(".img")) return false
        fun open() = contentResolver.openInputStream(uri)?.let { if (gz) java.util.zip.GZIPInputStream(it) else it }
        val head = ByteArray(16)
        val n = open()?.use { s -> var got = 0; while (got < 16) { val k = s.read(head, got, 16 - got); if (k < 0) break; got += k }; got } ?: return false
        if (n < 16 || !TriplexProfile.isTriplexDisk(head)) return false
        fun use(f: File) {
            if (profile !== TriplexProfile) switchTo(TriplexProfile, 1) else saveHardDisk(sync = true)
            prefs.triplexHardDisk = f.absolutePath
            if (emu.attachHardDiskFile(f.absolutePath) != 0) { error("Couldn't open ${f.name}"); return }
            prefs.gameName = f.name.substringBeforeLast('.')
            sessionFile().delete()
            prefs.sessionGame = ""
            toast("${f.name} is the hard disc")
        }
        if (file != null && !gz) { use(file); return true }
        val to = File(triplexDir(), if (gz) name.dropLast(3) else name)
        if (to.exists()) { use(to); return true }
        toast("Copying the hard disc: this takes a minute or two")
        Thread {
            val part = File(to.path + ".part")
            try {
                open()!!.use { i -> part.outputStream().use { o -> i.copyTo(o, 1 shl 20) } }
                if (!part.renameTo(to)) throw java.io.IOException("couldn't name it")
                ui.post { use(to) }
            } catch (e: Exception) {
                part.delete()
                ui.post { error("Couldn't copy the hard disc: ${e.message}") }
            }
        }.start()
        return true
    }

    /** Where Plexus hard disk images live: KilobyteDuo/Plexus. */
    private fun plexusDir(): File {
        val ext = File(Storage.root, "Plexus")
        return if (Storage.ready() && (ext.isDirectory || ext.mkdirs())) ext
            else File(filesDir, "plexus").apply { mkdirs() }
    }

    /** Where Commodore 900 hard disc images live: KilobyteDuo/C900. */
    private fun c900Dir(): File {
        val ext = File(Storage.root, "C900")
        return if (Storage.ready() && (ext.isDirectory || ext.mkdirs())) ext
            else File(filesDir, "c900").apply { mkdirs() }
    }

    /** Where Olivetti M20 hard disc images live: KilobyteDuo/M20. */
    private fun m20Dir(): File {
        val ext = File(Storage.root, "M20")
        return if (Storage.ready() && (ext.isDirectory || ext.mkdirs())) ext
            else File(filesDir, "m20").apply { mkdirs() }
    }

    /** Where Apricot hard disk images live: KilobyteDuo/Apricot. */
    private fun apricotDir(): File {
        val ext = File(Storage.root, "Apricot")
        return if (Storage.ready() && (ext.isDirectory || ext.mkdirs())) ext
            else File(filesDir, "apricot").apply { mkdirs() }
    }

    private fun isHardDiskFile(f: File): Boolean = when (profile) {
        PcProfile, Pc1512Profile, Pc1640Profile -> isPcHardDisk(f)
        Pc486Profile, PentiumProfile -> Pc486Profile.isHardDisk(f.name.substringAfterLast('.', "").lowercase(), f.length())
        IMacProfile -> IMacProfile.isHardDisk(f.name.substringAfterLast('.', "").lowercase(), f.length())
        ApricotProfile -> f.name.substringAfterLast('.', "").lowercase() == "hdd"
        PlexusProfile -> f.name.substringAfterLast('.', "").lowercase() == "img"
        C900Profile -> f.length() > 2949120 && f.name.substringAfterLast('.', "").lowercase() in setOf("img", "hdd", "bin")
        M20Profile -> f.length() > 2949120 && f.name.substringAfterLast('.', "").lowercase() in setOf("img", "hdd")
        TriplexProfile -> f.length() > 2949120 && f.name.substringAfterLast('.', "").lowercase() == "img"
        ArchimedesProfile -> f.name.substringAfterLast('.', "").lowercase() == "hdf"
        BbcProfile -> isBbcHardDisc(f)
        AmigaProfile -> f.name.substringAfterLast('.', "").lowercase() == "hdf"
        LisaProfile -> LisaProfile.isHardDisk(f.length())
        AtariStProfile -> f.name.substringAfterLast('.', "").lowercase() == "hd"
        Apple2Profile -> Apple2Profile.isHardDisk(f.name.substringAfterLast('.', "").lowercase(), f.length())
        MacProfile -> MacProfile.isHardDisk(f.name.substringAfterLast('.', "").lowercase(), f.inputStream().use { s -> ByteArray(2).also { s.read(it) } }, f.length())
        Apple2gsProfile -> Apple2gsProfile.isHardDisk(f.name.substringAfterLast('.', "").lowercase(), f.length().coerceAtMost(Int.MAX_VALUE.toLong()).toInt())
        else -> false
    }

    private fun isPcHardDisk(f: File): Boolean {
        val ext = f.name.substringAfterLast('.', "").lowercase()
        return ext in PC_HARD_DISKS || (ext in setOf("img", "ima") && f.length() > 2949120)
    }

    /** Put the remembered hard disk in (the PC starts from it if it's bootable). */
    private fun attachPcHardDisk() {
        if (!hasHardDisks(profile)) return
        if (profile === LisaProfile && prefs.lisaHardDisk != "-" && (prefs.lisaHardDisk.isEmpty() || !File(prefs.lisaHardDisk).exists())) {
            // First start (or its file has gone): the Lisa comes with the Office System on its ProFile.
            try { prefs.lisaHardDisk = copyLisaOffice().absolutePath } catch (_: Exception) {}
        }
        val path = hardDiskPath
        if (path.isEmpty()) return
        val f = File(path)
        try {
            if (!f.exists()) return
            // The Plexus reads its (large) disk file itself.
            if (emu.attachHardDiskFile(path) >= 0) {
                if (profile === AmigaProfile && emu.getOption(NativeMachine.OPT_HD_UNREADABLE) > 0)
                    toast("This Kickstart can't read some or all of ${f.name}, as it needs a newer file system")
                return
            }
            emu.load(f.readBytes(), "hdd", false)
            emu.reset()
        } catch (_: Exception) {
        }
    }

    private var hdSaving = false

    /** Write the PC's hard disk back to its file when it has changed. */
    private fun saveHardDisk(sync: Boolean) {
        if (!hasHardDisks(profile) || hardDiskPath.isEmpty() || hdSaving) return
        if (!emu.hardDiskModified) return
        if (profile === PlexusProfile || profile === TriplexProfile || profile === ArchimedesProfile || profile === Apple2gsProfile || profile === AmigaProfile || profile === LisaProfile || profile === MacProfile || profile === AtariStProfile || profile === Apple2Profile || isIdePc(profile) || profile === BbcProfile) {
            // Only the parts that changed go back into the file.
            val path = hardDiskPath
            val flush = {
                if (emu.flushHardDiskFile(path) > 0) ui.post { toast("Couldn't save the hard disk") }
                hdSaving = false
            }
            hdSaving = true
            if (sync) flush() else Thread { flush() }.start()
            return
        }
        val img = emu.takeHardDisk()
        if (img.isEmpty()) return
        val f = File(hardDiskPath)
        val write = {
            try {
                val tmp = File(f.parentFile, "." + f.name + ".writing")
                tmp.writeBytes(img)
                if (!tmp.renameTo(f)) { f.writeBytes(img); tmp.delete() }
            } catch (e: Exception) {
                ui.post { toast("Couldn't save the hard disk: ${e.message}") }
            }
            hdSaving = false
        }
        hdSaving = true
        if (sync) write() else Thread { write() }.start()
    }

    // ---- 486 and Pentium PCs, and the iMac: IDE hard disk and CD-ROM drive

    private fun isIdePc(p: MachineProfile) = p === Pc486Profile || p === PentiumProfile || p === IMacProfile

    /** The CD image in the running PC's drive, or "". */
    private var cdPath: String
        get() = if (profile === PentiumProfile) prefs.pentiumCd else if (profile === IMacProfile) prefs.imacCd else prefs.pc486Cd
        set(v) { if (profile === PentiumProfile) prefs.pentiumCd = v else if (profile === IMacProfile) prefs.imacCd = v else prefs.pc486Cd = v }

    /** Opened a CD image, or a hard disk for these PCs: use the file where it is. */
    private fun loadIdePcByPath(f: File): Boolean {
        val ext = f.name.substringAfterLast('.', "").lowercase()
        val target = loadHint ?: profile
        val cd = IMacProfile.isCd(ext)               // (a PC takes a .toast or .cdr too: it's the same as an .iso)
        val hd = isIdePc(target) && if (target === IMacProfile) IMacProfile.isHardDisk(ext, f.length()) else Pc486Profile.isHardDisk(ext, f.length())
        if (!cd && !hd) return false
        // A CD opened from another computer goes to the 486, or a Mac's sort to the iMac.
        val pc = if (isIdePc(target)) target else if (ext == "toast" || ext == "cdr") IMacProfile else Pc486Profile
        if (profile !== pc) switchTo(pc, prefs.model(pc))
        if (cd) {
            val err = emu.attachCdFile(f.absolutePath)
            if (err != null) { error(err); return true }
            cdPath = f.absolutePath
            // A computer that isn't running from a hard disk starts from the CD.
            if (hardDiskPath.isEmpty() || !File(hardDiskPath).exists()) {
                emu.setOptionValue(NativeMachine.OPT_BOOT_CD, 1)
                emu.reset()
                toast("${f.name} is in: starting from it")
            } else toast("${f.name} is in the CD-ROM drive")
        } else {
            saveHardDisk(sync = true)
            hardDiskPath = f.absolutePath
            if (emu.attachHardDiskFile(f.absolutePath) != 0) { error("Couldn't open ${f.name}"); return true }
            emu.setOptionValue(NativeMachine.OPT_BOOT_CD, 0)
            attachCd()
            toast("${f.name} is the hard disk")
        }
        prefs.gameName = f.name.substringBeforeLast('.')
        return true
    }

    /** Put the remembered CD back in the drive. */
    private fun attachCd() {
        if (!isIdePc(profile)) return
        val path = cdPath
        if (path.isEmpty() || !File(path).exists()) return
        emu.attachCdFile(path)
    }

    private fun idePcHardDiskMenu() {
        val mac = profile === IMacProfile
        val items = if (mac) arrayListOf("Make a new blank hard disk (Drive Setup on the Mac OS CD prepares it)…")
            else arrayListOf("Make a new hard disk with FreeDOS…", "Make a new blank hard disk (to install an operating system on)…")
        val has = hardDiskPath.isNotEmpty() && File(hardDiskPath).exists()
        if (has) items += "Remove the hard disk"
        val name = if (has) File(hardDiskPath).name else "none (open an IMG, HDD or VHD file to use one)"
        show(dialog().setTitle("Hard disk (IDE): $name")
            .setItems(items.toTypedArray()) { _, which ->
                when (if (mac) which + 1 else which) {
                    0 -> newIdePcHardDisk(freedos = true)
                    1 -> newIdePcHardDisk(freedos = false)
                    else -> {
                        saveHardDisk(sync = true)
                        hardDiskPath = ""
                        emu.removeHardDisk()
                        emu.reset()
                        toast("Hard disk removed")
                    }
                }
            }
            .setNegativeButton("Cancel", null))
    }

    private fun newIdePcHardDisk(freedos: Boolean) {
        val sizes = if (freedos) intArrayOf(64, 128, 256, 500) else if (profile === PentiumProfile || profile === IMacProfile) intArrayOf(2000, 4000, 8000) else intArrayOf(256, 500, 1000, 2000)
        val which = if (profile === PentiumProfile) "Pentium" else if (profile === IMacProfile) "iMac" else "486"
        show(dialog().setTitle(if (freedos) "New FreeDOS hard disk" else "New blank hard disk")
            .setItems(sizes.map { if (it >= 1000) "${it / 1000} GB" else "$it MB" }.toTypedArray()) { _, i ->
                val mb = sizes[i]
                withStorageAccess {
                    try {
                        saveHardDisk(sync = true)
                        var n = 1
                        while (File(pcDir(), "$which hard disk $n.img").exists()) n++
                        val f = File(pcDir(), "$which hard disk $n.img")
                        val config = "SWITCHES=/F\r\nIDLEHALT=1\r\nSHELL=COMMAND.COM /E:1024 /P\r\nFILES=40\r\nBUFFERS=20\r\nLASTDRIVE=Z\r\n"
                        val autoexec = PC_AUTOEXEC + "SET BLASTER=A220 I5 D1 H5 T6\r\n"
                        val r = NativeMachine.nPcMakeHardDiskFile(f.absolutePath, mb, if (freedos) asset("pc-freedos.img") else null, config, autoexec)
                        if (r != 0) { f.delete(); throw IllegalStateException("Couldn't make the disk (is there room?)") }
                        hardDiskPath = f.absolutePath
                        if (emu.attachHardDiskFile(f.absolutePath) != 0) throw IllegalStateException("Couldn't open ${f.name}")
                        emu.setOptionValue(NativeMachine.OPT_BOOT_CD, if (freedos) 0 else 1)
                        attachCd()
                        if (!freedos) emu.reset()
                        toast(if (freedos) "Made ${f.name}: FreeDOS starts from it"
                            else "Made ${f.name}: start an operating system's installer from a CD or floppy")
                    } catch (e: Exception) {
                        error(e.message ?: e.toString())
                    }
                }
            }
            .setNegativeButton("Cancel", null))
    }

    private fun cdMenu() {
        val has = cdPath.isNotEmpty() && File(cdPath).exists()
        val fromCd = emu.getOption(NativeMachine.OPT_BOOT_CD) == 1
        val items = arrayListOf("Open a CD image (ISO or CUE)…", "Start from the CD: ${onOff(fromCd)}")
        if (has) items += "Eject"
        val name = if (has) File(cdPath).name else "empty"
        show(dialog().setTitle("CD-ROM drive: $name")
            .setItems(items.toTypedArray()) { _, which ->
                when (which) {
                    0 -> browseFiles("CD image") { files ->
                        val f = files.firstOrNull() ?: return@browseFiles
                        if (!IMacProfile.isCd(f.name.substringAfterLast('.', "").lowercase())) { error("Pick an .ISO, .CUE, .TOAST or .CDR file"); return@browseFiles }
                        val err = emu.attachCdFile(f.absolutePath)
                        if (err != null) error(err) else { cdPath = f.absolutePath; toast("${f.name} is in the CD-ROM drive") }
                    }
                    1 -> confirm(if (fromCd) "Start from the hard disk again? The computer restarts." else "Start from the CD? The computer restarts.") {
                        emu.setOptionValue(NativeMachine.OPT_BOOT_CD, if (fromCd) 0 else 1)
                        emu.reset()
                    }
                    else -> { emu.ejectCd(); cdPath = ""; toast("CD ejected") }
                }
            }
            .setNegativeButton("Cancel", null))
    }

    private fun pcHardDiskMenu() {
        val items = arrayListOf("Make a new hard disk (FreeDOS)…")
        val has = prefs.pcHardDisk.isNotEmpty() && File(prefs.pcHardDisk).exists()
        if (has) items += "Remove the hard disk"
        val name = if (has) File(prefs.pcHardDisk).name else "none (open an HDD or VHD file to use one)"
        show(dialog().setTitle("Hard disk (C:): $name")
            .setItems(items.toTypedArray()) { _, which ->
                when (which) {
                    0 -> newPcHardDisk()
                    1 -> {
                        saveHardDisk(sync = true)
                        prefs.pcHardDisk = ""
                        emu.removeHardDisk()
                        emu.reset()
                        toast("Hard disk removed")
                    }
                }
            }
            .setNegativeButton("Cancel", null))
    }

    // ---- BBC Micro / Master: Acorn Winchester (SASI) on the 1 MHz bus

    private fun isBbcHardDisc(f: File) = f.name.substringAfterLast('.', "").lowercase() == "dat" && f.length() >= 1_000_000

    /** Where BBC hard disc images live: KilobyteDuo/BBC. */
    private fun bbcDir(): File {
        val ext = File(Storage.root, "BBC")
        return if (Storage.ready() && (ext.isDirectory || ext.mkdirs())) ext
            else File(filesDir, "bbc").apply { mkdirs() }
    }

    private fun bbcHardDiscMenu() {
        val sizes = intArrayOf(20, 40, 60)
        val items = ArrayList(sizes.map { "Make a new $it MB Winchester (formatted, empty)…" })
        items += "Open a hard disc image (.DAT)…"
        val has = prefs.bbcHardDisk.isNotEmpty() && File(prefs.bbcHardDisk).exists()
        if (has) items += "Remove the hard disc"
        val name = if (has) File(prefs.bbcHardDisk).name else "none"
        show(dialog().setTitle("Winchester: $name")
            .setItems(items.toTypedArray()) { _, which ->
                when {
                    which < sizes.size -> newBbcHardDisc(sizes[which])
                    which == sizes.size -> browseFiles("Hard disc image") { files ->
                        val f = files.firstOrNull() ?: return@browseFiles
                        if (!isBbcHardDisc(f)) { error("Pick a .DAT hard disc image"); return@browseFiles }
                        attachBbcHardDisc(f)
                    }
                    else -> {
                        saveHardDisk(sync = true)
                        prefs.bbcHardDisk = ""
                        emu.removeHardDisk()
                        toast("Hard disc removed")
                    }
                }
            }
            .setNegativeButton("Cancel", null))
    }

    private fun attachBbcHardDisc(f: File) {
        saveHardDisk(sync = true)
        prefs.bbcHardDisk = f.absolutePath
        if (emu.attachHardDiskFile(f.absolutePath) != 0) { error("Couldn't open ${f.name}"); return }
        toast("${f.name} is drive 0: type *ADFS")
    }

    /** A blank old-map ADFS Winchester, a whole number of 4-head, 33-sector cylinders. */
    private fun newBbcHardDisc(megabytes: Int) {
        withStorageAccess {
            try {
                var n = 1
                while (File(bbcDir(), "Winchester $n.dat").exists()) n++
                val f = File(bbcDir(), "Winchester $n.dat")
                val secs = megabytes * 4096 / 132 * 132
                java.io.RandomAccessFile(f, "rw").use { r ->
                    r.setLength(secs.toLong() * 256)
                    r.seek(0)
                    r.write(BlankDisks.adfsMap(secs))
                }
                attachBbcHardDisc(f)
            } catch (e: Exception) {
                error(e.message ?: e.toString())
            }
        }
    }

    private fun archimedesHardDiscMenu() {
        val sizes = intArrayOf(20, 40, 64)
        val items = ArrayList(sizes.map { "Make a new $it MB hard disc (formatted, empty)…" })
        val has = prefs.archimedesHardDisk.isNotEmpty() && File(prefs.archimedesHardDisk).exists()
        if (has) items += "Remove the hard disc"
        val name = if (has) File(prefs.archimedesHardDisk).name else "none (open an HDF file to use one)"
        show(dialog().setTitle("Hard disc (:4): $name")
            .setItems(items.toTypedArray()) { _, which ->
                if (which < sizes.size) { newArchimedesHardDisc(sizes[which]); return@setItems }
                saveHardDisk(sync = true)
                prefs.archimedesHardDisk = ""
                emu.removeHardDisk()
                emu.reset()
                toast("Hard disc removed")
            }
            .setNegativeButton("Cancel", null))
    }

    /** A blank ADFS hard disc (E format on the ST506 controller), ready to use as :4. */
    private fun newArchimedesHardDisc(megabytes: Int) {
        withStorageAccess {
            try {
                saveHardDisk(sync = true)
                var n = 1
                while (File(archimedesDir(), "HardDisc $n.hdf").exists()) n++
                val f = File(archimedesDir(), "HardDisc $n.hdf")
                if (NativeMachine.nArcMakeHardDisc(f.absolutePath, megabytes, "HardDisc$n") != 0) throw IllegalStateException("Couldn't write ${f.name}")
                prefs.archimedesHardDisk = f.absolutePath
                if (emu.attachHardDiskFile(f.absolutePath) != 0) throw IllegalStateException("Couldn't open ${f.name}")
                toast("Made ${f.name}: it's :4 on the icon bar")
            } catch (e: Exception) {
                error(e.message ?: e.toString())
            }
        }
    }

    private fun amigaHardDiskMenu() {
        val sizes = intArrayOf(50, 100, 250)
        val items = ArrayList(sizes.map { "Make a new $it MB hard file (empty${if (emu.model == 1200) " FFS" else ""})…" })
        val has = amigaHardDisk.isNotEmpty() && File(amigaHardDisk).exists()
        if (has) items += "Remove the hard disk"
        val name = if (has) File(amigaHardDisk).name else "none (open an HDF file to use one)"
        show(dialog().setTitle("Hard disk (${if (emu.model == 1200) "IDE" else "add-on"}): $name")
            .setItems(items.toTypedArray()) { _, which ->
                if (which < sizes.size) { newAmigaHardDisk(sizes[which]); return@setItems }
                saveHardDisk(sync = true)
                amigaHardDisk = ""
                emu.removeHardDisk()
                emu.reset()
                toast("Hard disk removed")
            }
            .setNegativeButton("Cancel", null))
    }

    /** A blank hard file, one partition: in the old file system for the A500, as Kickstart 1.3 has no other. */
    private fun newAmigaHardDisk(megabytes: Int) {
        withStorageAccess {
            try {
                saveHardDisk(sync = true)
                var n = 1
                while (File(amigaDir(), "Work$n.hdf").exists()) n++
                val f = File(amigaDir(), "Work$n.hdf")
                if (NativeMachine.nAmigaMakeHardDisk(f.absolutePath, megabytes, "Work$n", emu.model != 1200) != 0) throw IllegalStateException("Couldn't write ${f.name}")
                amigaHardDisk = f.absolutePath
                if (emu.attachHardDiskFile(f.absolutePath) != 0) throw IllegalStateException("Couldn't open ${f.name}")
                toast("Made ${f.name}: install Workbench onto it from floppy")
            } catch (e: Exception) {
                error(e.message ?: e.toString())
            }
        }
    }

    /** A blank disk (BlankDisks) in this computer's folder, put in the drive and written back as it's used. */
    private fun newBlankDisk() {
        val kinds = blankKinds()
        show(dialog().setTitle("New blank disk")
            .setItems(kinds.map { it.label }.toTypedArray()) { _, which ->
                val k = kinds[which]
                withStorageAccess {
                    try {
                        val folder = profile.familyName.replace(Regex("[^A-Za-z0-9+ -]"), "").trim()
                        val ext0 = File(Storage.root, "$folder")
                        val dir = if (Storage.ready() && (ext0.isDirectory || ext0.mkdirs())) ext0
                            else File(filesDir, "blank").apply { mkdirs() }
                        var n = 1
                        val stem = if (BlankDisks.isCpm(k)) "CPM" else "Blank"
                        while (File(dir, "$stem$n.${k.ext}").exists()) n++
                        val f = File(dir, "$stem$n.${k.ext}")
                        f.writeBytes(k.asset?.let { a -> bundled(a) } ?: k.make("BLANK$n"))
                        saveModifiedDisk()
                        emu.diskEject()
                        val bytes = f.readBytes()
                        if (k.asset == BlankDisks.CPM_PCW && emu.model == 9512) switchTo(PcwProfile, 8256)      // (it can't start an 8256's discs)
                        if (k.asset == BlankDisks.CPM_PLUS3 && emu.model != 3) switchTo(SpectrumProfile, 3)     // (the one with a disk drive)
                        val err = emu.load(bytes, k.ext, k.asset in listOf(BlankDisks.CPM_CPC, BlankDisks.CPM_PCW, BlankDisks.CPM_PLUS3, BlankDisks.CPM_ALTAIR, BlankDisks.CPM_KAYPRO, BlankDisks.CPM_OSBORNE1, BlankDisks.CPM_SORCERER))
                        if (err != null) throw IllegalStateException(err)
                        saveCurrentFile(bytes, k.ext)
                        prefs.diskSourcePath = f.absolutePath
                        lastWrittenDisk = null
                        val hint = if (k.asset == BlankDisks.CPM_BBC) fitZ80(k.hint) else k.hint
                        show(dialog().setTitle("${f.name} is in the drive").setMessage(hint).setPositiveButton("OK", null))
                    } catch (e: Exception) {
                        error(e.message ?: e.toString())
                    }
                }
            }
            .setNegativeButton("Cancel", null))
    }

    /** A blank formatted PET disk in the PET folder, put in the drive (and written back as it's used). */
    private fun newPetDisk() {
        val kinds = arrayOf("8050 (.D80, 500K)", "8250 (.D82, 1 MB)", "4040 / 2031 (.D64, 170K)")
        show(dialog().setTitle("New blank disk")
            .setItems(kinds) { _, which ->
                withStorageAccess {
                    try {
                        val kind = intArrayOf(1, 2, 0)[which]
                        val ext = arrayOf("d64", "d80", "d82")[kind]
                        val ext0 = File(Storage.root, "PET")
                        val dir = if (Storage.ready() && (ext0.isDirectory || ext0.mkdirs())) ext0
                            else File(filesDir, "pet").apply { mkdirs() }
                        var n = 1
                        while (File(dir, "Blank$n.$ext").exists()) n++
                        val f = File(dir, "Blank$n.$ext")
                        f.writeBytes(NativeMachine.nPetMakeDisk(kind, "BLANK$n"))
                        saveModifiedDisk()
                        emu.diskEject()
                        val bytes = f.readBytes()
                        val err = emu.load(bytes, ext, false)
                        if (err != null) throw IllegalStateException(err)
                        saveCurrentFile(bytes, ext)
                        prefs.diskSourcePath = f.absolutePath
                        lastWrittenDisk = null
                        toast("Made ${f.name} and put it in the drive")
                    } catch (e: Exception) {
                        error(e.message ?: e.toString())
                    }
                }
            }
            .setNegativeButton("Cancel", null))
    }

    /** A blank Microdrive cartridge in the QL folder, put in MDV1; FORMAT mdv1_name prepares it. */
    private fun newQlCartridge() {
        withStorageAccess {
            try {
                val ext0 = File(Storage.root, "QL")
                val dir = if (Storage.ready() && (ext0.isDirectory || ext0.mkdirs())) ext0
                    else File(filesDir, "ql").apply { mkdirs() }
                var n = 1
                while (File(dir, "Blank$n.mdv").exists()) n++
                val f = File(dir, "Blank$n.mdv")
                val bytes = ByteArray(174930)
                f.writeBytes(bytes)
                saveModifiedDisk()
                emu.diskEject()
                val err = emu.load(bytes, "mdv", false)
                if (err != null) throw IllegalStateException(err)
                saveCurrentFile(bytes, "mdv")
                prefs.diskSourcePath = f.absolutePath
                lastWrittenDisk = null
                toast("Made ${f.name} and put it in MDV1")
            } catch (e: Exception) {
                error(e.message ?: e.toString())
            }
        }
    }

    /** A blank Microdrive cartridge for the Spectrum's Interface 1, put in Microdrive 1. */
    private fun newSpectrumCartridge() {
        withStorageAccess {
            try {
                val ext0 = File(Storage.root, "Spectrum")
                val dir = if (Storage.ready() && (ext0.isDirectory || ext0.mkdirs())) ext0
                    else File(filesDir, "spectrum").apply { mkdirs() }
                var n = 1
                while (File(dir, "Blank$n.mdr").exists()) n++
                val f = File(dir, "Blank$n.mdr")
                // 180 unformatted blocks of 543 bytes, then the write-protect flag.
                val bytes = ByteArray(180 * 543 + 1) { 0xFF.toByte() }
                bytes[bytes.size - 1] = 0
                f.writeBytes(bytes)
                saveModifiedDisk()
                if (emu.model !in listOf(16, 48, 128, 2)) emu.model = 48
                val err = emu.load(bytes, "mdr", false)
                if (err != null) throw IllegalStateException(err)
                saveCurrentFile(bytes, "mdr")
                prefs.diskSourcePath = f.absolutePath
                lastWrittenDisk = null
                toast("Made ${f.name} and put it in Microdrive 1. In 48K BASIC: FORMAT \"m\";1;\"name\"")
            } catch (e: Exception) {
                error(e.message ?: e.toString())
            }
        }
    }

    /** A blank RX50 (400K) in the Rainbow folder, put in drive A; MS-DOS's FORMAT or CP/M's FORMAT prepares it. */
    private fun newRainbowDisk() {
        withStorageAccess {
            try {
                val ext0 = File(Storage.root, "Rainbow")
                val dir = if (Storage.ready() && (ext0.isDirectory || ext0.mkdirs())) ext0
                    else File(filesDir, "rainbow").apply { mkdirs() }
                var n = 1
                while (File(dir, "Blank$n.img").exists()) n++
                val f = File(dir, "Blank$n.img")
                val bytes = ByteArray(409600) { 0xE5.toByte() }
                f.writeBytes(bytes)
                saveModifiedDisk()
                emu.diskEject()
                val err = emu.load(bytes, "img", false)
                if (err != null) throw IllegalStateException(err)
                saveCurrentFile(bytes, "img")
                prefs.diskSourcePath = f.absolutePath
                lastWrittenDisk = null
                toast("Made ${f.name} and put it in drive A")
            } catch (e: Exception) {
                error(e.message ?: e.toString())
            }
        }
    }

    private fun apple2HardDiskMenu() {
        val sizes = intArrayOf(8, 16, 32)
        val items = ArrayList(sizes.map { "Make a new $it MB ProDOS volume (empty)…" })
        val has = prefs.apple2HardDisk.isNotEmpty() && File(prefs.apple2HardDisk).exists()
        if (has) items += "Remove the hard disk"
        val name = if (has) File(prefs.apple2HardDisk).name else "none (open an .HDV volume to use one)"
        show(dialog().setTitle("Hard disk (slot 7): $name")
            .setItems(items.toTypedArray()) { _, which ->
                if (which < sizes.size) {
                    withStorageAccess {
                        try {
                            saveHardDisk(sync = true)
                            var n = 1
                            while (File(apple2Dir(), "HardDisk$n.hdv").exists()) n++
                            val f = File(apple2Dir(), "HardDisk$n.hdv")
                            if (NativeMachine.nGsMakeHardDisk(f.absolutePath, sizes[which], "HARDDISK$n") != 0) throw IllegalStateException("Couldn't write ${f.name}")
                            prefs.apple2HardDisk = f.absolutePath
                            if (emu.attachHardDiskFile(f.absolutePath) != 0) throw IllegalStateException("Couldn't open ${f.name}")
                            toast("Made ${f.name}: start ProDOS from a floppy and it's /HARDDISK$n")
                        } catch (e: Exception) {
                            error(e.message ?: e.toString())
                        }
                    }
                    return@setItems
                }
                saveHardDisk(sync = true)
                prefs.apple2HardDisk = ""
                emu.removeHardDisk()
                emu.reset()
                toast("Hard disk removed")
            }
            .setNegativeButton("Cancel", null))
    }

    private fun stHardDiskMenu() {
        val sizes = intArrayOf(32, 128, 256)
        val items = ArrayList(sizes.map { "Make a new $it MB hard disk (FAT16)…" })
        val has = prefs.stHardDisk.isNotEmpty() && File(prefs.stHardDisk).exists()
        if (has) items += "Remove the hard disk"
        val name = if (has) File(prefs.stHardDisk).name else "none (open an .HD hard disk image to use one)"
        show(dialog().setTitle("Hard disk (ACSI): $name")
            .setItems(items.toTypedArray()) { _, which ->
                if (which < sizes.size) {
                    withStorageAccess {
                        try {
                            saveHardDisk(sync = true)
                            var n = 1
                            while (File(stDir(), "HardDisk$n.hd").exists()) n++
                            val f = File(stDir(), "HardDisk$n.hd")
                            FatHardDisk.write(f, sizes[which])
                            prefs.stHardDisk = f.absolutePath
                            if (emu.attachHardDiskFile(f.absolutePath) != 0) throw IllegalStateException("Couldn't open ${f.name}")
                            toast(if (emu.model == 200) "Made ${f.name}: it's drive C" else "Made ${f.name}: EmuTOS uses it as drive C; Atari's TOS needs a hard disk driver")
                        } catch (e: Exception) {
                            error(e.message ?: e.toString())
                        }
                    }
                    return@setItems
                }
                saveHardDisk(sync = true)
                prefs.stHardDisk = ""
                emu.removeHardDisk()
                emu.reset()
                toast("Hard disk removed")
            }
            .setNegativeButton("Cancel", null))
    }

    private fun macHardDiskMenu() {
        val sizes = intArrayOf(20, 40, 80)
        val items = ArrayList(sizes.map { "Make a new $it MB SCSI disk…" })
        val has = prefs.macHardDisk.isNotEmpty() && File(prefs.macHardDisk).exists()
        if (has) items += "Remove the hard disk"
        val name = if (has) File(prefs.macHardDisk).name else "none (open an .HDA hard disk image to use one)"
        show(dialog().setTitle("Hard disk (SCSI): $name")
            .setItems(items.toTypedArray()) { _, which ->
                if (which < sizes.size) {
                    withStorageAccess {
                        try {
                            saveHardDisk(sync = true)
                            var n = 1
                            while (File(macDir(), "HardDisk$n.hda").exists()) n++
                            val f = File(macDir(), "HardDisk$n.hda")
                            val driver = bundled("roms/mac-scsi-driver.bin")
                            MacHardDisk.write(f, sizes[which], driver)
                            prefs.macHardDisk = f.absolutePath
                            if (emu.attachHardDiskFile(f.absolutePath) != 0) throw IllegalStateException("Couldn't open ${f.name}")
                            toast("Made ${f.name}: when the Mac asks, initialise it")
                        } catch (e: Exception) {
                            error(e.message ?: e.toString())
                        }
                    }
                    return@setItems
                }
                saveHardDisk(sync = true)
                prefs.macHardDisk = ""
                emu.removeHardDisk()
                emu.reset()
                toast("Hard disk removed")
            }
            .setNegativeButton("Cancel", null))
    }

    private fun lisaHardDiskMenu() {
        val items = arrayListOf("Start again with a fresh Lisa Office System…", "Make a new blank 10 MB ProFile…")
        val has = prefs.lisaHardDisk.isNotEmpty() && File(prefs.lisaHardDisk).exists()
        if (has) items += "Remove the ProFile"
        val name = if (has) File(prefs.lisaHardDisk).name else "none (open a ProFile .dc42 image to use one)"
        show(dialog().setTitle("Hard disk (ProFile): $name")
            .setItems(items.toTypedArray()) { _, which ->
                when (which) {
                    0, 1 -> withStorageAccess {
                        try {
                            saveHardDisk(sync = true)
                            val f = if (which == 0) copyLisaOffice() else {
                                var n = 1
                                while (File(lisaDir(), "ProFile$n.dc42").exists()) n++
                                File(lisaDir(), "ProFile$n.dc42").also {
                                    if (NativeMachine.nLisaMakeHardDisk(it.absolutePath, 19456) != 0) throw IllegalStateException("Couldn't write ${it.name}")
                                }
                            }
                            prefs.lisaHardDisk = f.absolutePath
                            if (emu.attachHardDiskFile(f.absolutePath) != 0) throw IllegalStateException("Couldn't open ${f.name}")
                            toast(if (which == 0) "Made ${f.name}: a fresh Lisa Office System" else "Made ${f.name}: install an operating system from floppies onto it")
                        } catch (e: Exception) {
                            error(e.message ?: e.toString())
                        }
                    }
                    else -> {
                        saveHardDisk(sync = true)
                        prefs.lisaHardDisk = "-"
                        emu.removeHardDisk()
                        emu.reset()
                        toast("ProFile removed")
                    }
                }
            }
            .setNegativeButton("Cancel", null))
    }

    private fun apple2gsHardDiskMenu() {
        val sizes = intArrayOf(8, 16, 32)
        val items = ArrayList(sizes.map { "Make a new $it MB ProDOS volume (empty)…" })
        val has = prefs.apple2gsHardDisk.isNotEmpty() && File(prefs.apple2gsHardDisk).exists()
        if (has) items += "Remove the hard disk"
        val name = if (has) File(prefs.apple2gsHardDisk).name else "none (open an HDV, or a 2MG/PO volume over 1.6 MB, to use one)"
        show(dialog().setTitle("Hard disk (SmartPort): $name")
            .setItems(items.toTypedArray()) { _, which ->
                if (which < sizes.size) { newApple2gsHardDisk(sizes[which]); return@setItems }
                saveHardDisk(sync = true)
                prefs.apple2gsHardDisk = ""
                emu.removeHardDisk()
                emu.reset()
                toast("Hard disk removed")
            }
            .setNegativeButton("Cancel", null))
    }

    /** A blank ProDOS volume for the SmartPort card's second unit. */
    private fun newApple2gsHardDisk(megabytes: Int) {
        withStorageAccess {
            try {
                saveHardDisk(sync = true)
                var n = 1
                while (File(apple2gsDir(), "HardDisk$n.hdv").exists()) n++
                val f = File(apple2gsDir(), "HardDisk$n.hdv")
                if (NativeMachine.nGsMakeHardDisk(f.absolutePath, megabytes, "HARD$n") != 0) throw IllegalStateException("Couldn't write ${f.name}")
                prefs.apple2gsHardDisk = f.absolutePath
                if (emu.attachHardDiskFile(f.absolutePath) != 0) throw IllegalStateException("Couldn't open ${f.name}")
                toast("Made ${f.name}: the volume /HARD$n")
            } catch (e: Exception) {
                error(e.message ?: e.toString())
            }
        }
    }

    private fun triplexHardDiskMenu() {
        val has = prefs.triplexHardDisk.isNotEmpty() && File(prefs.triplexHardDisk).exists()
        val name = if (has) File(prefs.triplexHardDisk).name else "none"
        val msg = "The Triple X runs Torch's Unix from a hard disc image. Open one (IMG, or IMG.GZ) to put it in; " +
            "Unix's changes are saved back into it.\n\n" +
            "To switch off, open a Shell, type su, then /etc/powerdown. Any key switches it on again."
        val d = dialog().setTitle("Hard disc: $name").setMessage(msg)
        if (has) d.setPositiveButton("Remove the hard disc") { _, _ ->
            saveHardDisk(sync = true)
            prefs.triplexHardDisk = ""
            emu.removeHardDisk()
            emu.reset()
            toast("Hard disc removed")
        }
        show(d.setNegativeButton("Close", null))
    }

    private fun plexusHardDiskMenu() {
        val has = prefs.plexusHardDisk.isNotEmpty() && File(prefs.plexusHardDisk).exists()
        val name = if (has) File(prefs.plexusHardDisk).name else "none"
        val msg = "The Plexus runs UNIX System V from a hard disk image. Open one (IMG, or IMG.GZ as it comes " +
            "from the plexus-p20 project) to put it in; it's kept in KilobyteDuo/Plexus and UNIX's changes are saved back into it.\n\n" +
            "Log in as root (no password). Type init 2 for multi-user mode; shut down with sync before switching off."
        val d = dialog().setTitle("Hard disk: $name").setMessage(msg)
        if (has) d.setPositiveButton("Remove the hard disk") { _, _ ->
            saveHardDisk(sync = true)
            prefs.plexusHardDisk = ""
            emu.removeHardDisk()
            emu.reset()
            toast("Hard disk removed")
        }
        show(d.setNegativeButton("Close", null))
    }

    private fun c900HardDiskMenu() {
        val items = arrayListOf("Make a new 20 MB disc with OpenCoherent on it…", "Make a new 20 MB disc (blank)…")
        val has = prefs.c900HardDisk.isNotEmpty() && File(prefs.c900HardDisk).exists()
        if (has) items += "Remove the hard disc"
        val name = if (has) File(prefs.c900HardDisk).name else "none (open an image to use one)"
        show(dialog().setTitle("Hard disc: $name")
            .setItems(items.toTypedArray()) { _, which ->
                if (which < 2) newC900HardDisk(which == 0) else {
                    saveHardDisk(sync = true)
                    prefs.c900HardDisk = ""
                    emu.removeHardDisk()
                    toast("Hard disc removed")
                }
            }
            .setNegativeButton("Cancel", null))
    }

    /** With OpenCoherent (Michal Pleban's continuation of Commodore's Coherent; BSD licence), or blank for its installation floppies. */
    private fun newC900HardDisk(coherent: Boolean) {
        withStorageAccess {
            try {
                val img = if (coherent) java.util.zip.GZIPInputStream(bundled("disks/c900-opencoherent.imz").inputStream()).use { it.readBytes() }
                    else ByteArray(C900Profile.HARD_DISC)
                saveHardDisk(sync = true)
                var n = 1
                while (File(c900Dir(), "C900 hard disc $n.hdd").exists()) n++
                val f = File(c900Dir(), "C900 hard disc $n.hdd")
                f.writeBytes(img)
                prefs.c900HardDisk = f.absolutePath
                val err = emu.load(img, "hdd", true)
                if (err != null) throw IllegalStateException(err)
                toast(if (coherent) "Made ${f.name}: log in as root (there's no password)" else "Made ${f.name}: Coherent's installation floppies set it up")
            } catch (e: Exception) {
                error(e.message ?: e.toString())
            }
        }
    }

    private fun m20HardDiskMenu() {
        val items = arrayListOf("Make a new 9 MB disc (empty, ready for CP/M)…")
        val has = prefs.m20HardDisk.isNotEmpty() && File(prefs.m20HardDisk).exists()
        if (has) items += "Remove the hard disc"
        val name = if (has) File(prefs.m20HardDisk).name else "none (open an HDD file to use one)"
        show(dialog().setTitle("Hard disc: $name")
            .setItems(items.toTypedArray()) { _, which ->
                if (which == 0) newM20HardDisk() else {
                    saveHardDisk(sync = true)
                    prefs.m20HardDisk = ""
                    emu.removeHardDisk()
                    toast("Hard disc removed")
                }
            }
            .setNegativeButton("Cancel", null))
    }

    /** 180 cylinders of 6 heads and 33 sectors, as CP/M-8000 finds an empty disc (all E5h); PCOS's own VFORMAT and HDISK set it up for PCOS. */
    private fun newM20HardDisk() {
        withStorageAccess {
            try {
                val img = ByteArray(M20Profile.HARD_DISC) { 0xE5.toByte() }
                saveHardDisk(sync = true)
                var n = 1
                while (File(m20Dir(), "M20 hard disc $n.hdd").exists()) n++
                val f = File(m20Dir(), "M20 hard disc $n.hdd")
                f.writeBytes(img)
                prefs.m20HardDisk = f.absolutePath
                val err = emu.load(img, "hdd", true)
                if (err != null) throw IllegalStateException(err)
                toast("Made ${f.name}: it's drive C in CP/M-8000")
            } catch (e: Exception) {
                error(e.message ?: e.toString())
            }
        }
    }

    private fun apricotHardDiskMenu() {
        val items = arrayListOf("Make a new 10 MB disk (formatted, empty)…", "Make a new 20 MB disk (formatted, empty)…")
        val has = prefs.apricotHardDisk.isNotEmpty() && File(prefs.apricotHardDisk).exists()
        if (has) items += "Remove the Winchester disk"
        val name = if (has) File(prefs.apricotHardDisk).name else "none (open an HDD file to use one)"
        show(dialog().setTitle("Winchester disk: $name")
            .setItems(items.toTypedArray()) { _, which ->
                when (which) {
                    0, 1 -> newApricotHardDisk(if (which == 0) 306 else 612)
                    2 -> {
                        saveHardDisk(sync = true)
                        prefs.apricotHardDisk = ""
                        emu.removeHardDisk()
                        emu.reset()
                        toast("Winchester disk removed")
                    }
                }
            }
            .setNegativeButton("Cancel", null))
    }

    /**
     * An Xi disk (4 heads, 16 sectors of 512 bytes a track) as ACT's factory formatter
     * and FORMAT leave it: the label sector, then two empty FATs. FORMAT /S or COPY
     * puts MS-DOS on it.
     */
    private fun newApricotHardDisk(cylinders: Int) {
        withStorageAccess {
            try {
                val img = ByteArray(cylinders * 4 * 16 * 512)
                val labels = bundled("roms/apricot-hd-labels.bin")
                System.arraycopy(labels, if (cylinders > 306) 512 else 0, img, 0, 512)
                for (fat in intArrayOf(16, 24)) { img[fat * 512] = 0xF9.toByte(); img[fat * 512 + 1] = 0xFF.toByte(); img[fat * 512 + 2] = 0xFF.toByte() }
                var n = 1
                while (File(apricotDir(), "Winchester $n.hdd").exists()) n++
                val f = File(apricotDir(), "Winchester $n.hdd")
                f.writeBytes(img)
                prefs.apricotHardDisk = f.absolutePath
                val err = emu.load(img, "hdd", true)
                if (err != null) throw IllegalStateException(err)
                toast("Made ${f.name} (drive A:): FORMAT A:/S or COPY from a system floppy puts MS-DOS on it")
            } catch (e: Exception) {
                error(e.message ?: e.toString())
            }
        }
    }

    /** The PC1512's or PC1640's hard disk: a blank 10 or 20 MB disk (the HD10 and HD20 geometries) to set up with FDISK and FORMAT C:/S. */
    private fun pc1512HardDiskMenu() {
        val items = arrayListOf("Make a new 20 MB hard disk (blank)…", "Make a new 10 MB hard disk (blank)…")
        val model = if (profile === Pc1640Profile) "PC1640" else "PC1512"
        val has = hardDiskPath.isNotEmpty() && File(hardDiskPath).exists()
        if (has) items += "Remove the hard disk"
        val name = if (has) File(hardDiskPath).name else "none (open an HDD file to use one)"
        show(dialog().setTitle("Hard disk (C:): $name")
            .setItems(items.toTypedArray()) { _, which ->
                when (which) {
                    0, 1 -> withStorageAccess {
                        try {
                            // Tandon TM262 (615 x 4 x 17) or TM252 (306 x 4 x 17), 512-byte sectors
                            val cyls = if (which == 0) 615 else 306
                            val img = ByteArray(cyls * 4 * 17 * 512)
                            var n = 1
                            while (File(pcDir(), "$model hard disk $n.hdd").exists()) n++
                            val f = File(pcDir(), "$model hard disk $n.hdd")
                            f.writeBytes(img)
                            hardDiskPath = f.absolutePath
                            val err = emu.load(img, "hdd", true)
                            if (err != null) throw IllegalStateException(err)
                            toast("Made ${f.name}: start MS-DOS from floppy, then FDISK and FORMAT C:/S")
                        } catch (e: Exception) {
                            error(e.message ?: e.toString())
                        }
                    }
                    2 -> {
                        saveHardDisk(sync = true)
                        hardDiskPath = ""
                        emu.removeHardDisk()
                        emu.reset()
                        toast("Hard disk removed")
                    }
                }
            }
            .setNegativeButton("Cancel", null))
    }

    private fun newPcHardDisk() {
        val sizes = intArrayOf(10, 20, 32, 64, 128)
        show(dialog().setTitle("New hard disk")
            .setItems(sizes.map { "$it MB" + if (it == 32) " (largest for old DOS versions)" else "" }.toTypedArray()) { _, which ->
                val mb = sizes[which]
                withStorageAccess {
                    try {
                        val img = NativeMachine.nPcMakeHardDisk(mb, asset("pc-freedos.img"), emptyArray(), emptyArray(), PC_AUTOEXEC)
                            ?: throw IllegalStateException("Couldn't make the disk")
                        var n = 1
                        while (File(pcDir(), "Hard disk $n.hdd").exists()) n++
                        val f = File(pcDir(), "Hard disk $n.hdd")
                        f.writeBytes(img)
                        prefs.pcHardDisk = f.absolutePath
                        val err = emu.load(img, "hdd", true)
                        if (err != null) throw IllegalStateException(err)
                        toast("Made ${f.name}: FreeDOS starts from it")
                    } catch (e: Exception) {
                        error(e.message ?: e.toString())
                    }
                }
            }
            .setNegativeButton("Cancel", null))
    }

    private fun zipHasPcProgram(zip: ByteArray): Boolean {
        ZipInputStream(ByteArrayInputStream(zip)).use { z ->
            while (true) {
                val e = z.nextEntry ?: return false
                if (!e.isDirectory && e.name.substringAfterLast('.', "").lowercase() in PC_PROGRAMS) return true
            }
        }
    }

    /**
     * A DOS game as a ZIP of its files: put them on a FreeDOS hard disk (kept in
     * KilobyteDuo/PC, so saved games last) that starts the game.
     */
    private fun loadPcProgramZip(name: String, zip: ByteArray) {
        val base = name.substringBeforeLast('.')
        val hdFile = File(pcDir(), "$base.hdd")
        val img: ByteArray
        if (hdFile.exists()) img = hdFile.readBytes()
        else {
            val entries = ArrayList<Pair<String, ByteArray>>()
            ZipInputStream(ByteArrayInputStream(zip)).use { z ->
                while (true) {
                    val e = z.nextEntry ?: break
                    if (!e.isDirectory) entries += e.name.replace('\\', '/') to z.readBytes()
                }
            }
            // Drop a single top folder that holds everything.
            val tops = entries.map { it.first.substringBefore('/', "") }.toSet()
            val strip = if (tops.size == 1 && tops.first().isNotEmpty() && entries.all { it.first.contains('/') }) tops.first() + "/" else ""
            val files = entries.map { it.first.removePrefix(strip) to it.second }
            // Run the game's program if there's an obvious one.
            val progs = files.filter { !it.first.contains('/') && it.first.substringAfterLast('.', "").lowercase() in PC_PROGRAMS }
            val run = progs.singleOrNull()?.first
                ?: progs.firstOrNull { it.first.substringBeforeLast('.').equals(base.take(8), true) }?.first
                ?: progs.firstOrNull { it.first.lowercase().let { n -> n.startsWith("start") || n.startsWith("play") || n.startsWith("game") } }?.first
            val total = files.sumOf { it.second.size.toLong() }
            val mb = maxOf(10, ((total * 5 / 4) / (1024 * 1024) + 4).toInt()).coerceAtMost(500)
            val autoexec = PC_AUTOEXEC + "C:\r\nCD \\GAME\r\n" + (run?.let { "${it.substringBeforeLast('.')}\r\n" } ?: "DIR /W\r\n")
            img = NativeMachine.nPcMakeHardDisk(mb, asset("pc-freedos.img"),
                files.map { "GAME/" + it.first }.toTypedArray(), files.map { it.second }.toTypedArray(), autoexec)
                ?: throw IllegalStateException("$name doesn't fit on a hard disk")
            hdFile.writeBytes(img)
        }
        if (profile !== PcProfile) switchTo(PcProfile, prefs.model(PcProfile))
        prefs.pcHardDisk = hdFile.absolutePath
        val err = emu.load(img, "hdd", true)
        if (err != null) throw IllegalStateException(err)
        prefs.gameName = base
        sessionFile().delete()
        prefs.sessionGame = ""
        toast("Loaded $base")
    }

    /** Keep changes the game made to its disk (saved games, high scores) for "Resume". */
    // ---- Tapes: what's SAVEd goes into the tape file that's in (or a new one).
    private var lastWrittenTape: ByteArray? = null

    private fun saveModifiedTape() {
        try {
            if (!emu.tapeModified) return
            val img = emu.tapeImage()
            val ext = emu.tapeImageExt()
            if (img.isEmpty() || ext.isEmpty() || img.contentEquals(lastWrittenTape)) return
            var target = prefs.tapeSourcePath.takeIf { it.isNotEmpty() && it.lowercase().endsWith(".$ext") }?.let { File(it) }
            if (target == null) {
                val folder = profile.familyName.replace(Regex("[^A-Za-z0-9+ -]"), "").trim()
                val ext0 = File(Storage.root, "$folder")
                val dir = if (Storage.ready() && (ext0.isDirectory || ext0.mkdirs())) ext0
                    else File(filesDir, "tapes").apply { mkdirs() }
                var n = 1
                while (File(dir, "Saved tape $n.$ext").exists()) n++
                target = File(dir, "Saved tape $n.$ext")
                prefs.tapeSourcePath = target.absolutePath
                ui.post { toast("Saving to ${target.name}") }
            }
            val tmp = File(target.parentFile, "." + target.name + ".writing")
            tmp.writeBytes(img)
            if (!tmp.renameTo(target)) { target.writeBytes(img); tmp.delete() }
            lastWrittenTape = img
        } catch (e: Exception) {
            ui.post { toast("Couldn't save the tape: ${e.message}") }
        }
    }

    /** Take the tape out: the next SAVE starts a new tape file. */
    private fun newBlankTape() {
        withStorageAccess {
            saveModifiedDisk()
            emu.tapeEject()
            prefs.tapeSourcePath = ""
            lastWrittenTape = null
            toast("Blank tape in: SAVE now makes a new tape file")
        }
    }

    private fun saveModifiedDisk() {
        saveModifiedTape()
        try {
            val path = prefs.drive1Path(profile)
            if (path.isNotEmpty() && emu.floppyDrives() > 1 && emu.driveModified(1)) {
                val img = emu.driveImage(1)
                if (img.isNotEmpty() && !img.contentEquals(lastWrittenDrive1)) {
                    val f = File(path)
                    val tmp = File(f.parentFile, "." + f.name + ".writing")
                    tmp.writeBytes(img)
                    if (!tmp.renameTo(f)) { f.writeBytes(img); tmp.delete() }
                    lastWrittenDrive1 = img
                }
            }
        } catch (e: Exception) {
            ui.post { toast("Couldn't save ${driveName()}: ${e.message}") }
            prefs.setDrive1Path(profile, "")
        }
        try {
            if (prefs.currentExt in WRITABLE_DISKS && emu.diskModified) {
                val img = emu.diskImage()
                if (img.isNotEmpty() && !img.contentEquals(lastWrittenDisk)) {
                    currentFile(prefs.currentExt).writeBytes(img)
                    writeBackDisk(img)
                    lastWrittenDisk = img
                }
            }
        } catch (_: Exception) {
        }
    }

    private var lastWrittenDisk: ByteArray? = null
    private var diskWriteTicks = 0

    /** Write a changed disk straight into the user's own image file, as a real drive would. */
    private fun writeBackDisk(img: ByteArray) {
        val path = prefs.diskSourcePath
        if (path.isEmpty()) return
        val f = File(path)
        if (!f.name.lowercase().endsWith("." + prefs.currentExt)) return
        try {
            val tmp = File(f.parentFile, "." + f.name + ".writing")
            tmp.writeBytes(img)
            if (!tmp.renameTo(f)) { f.writeBytes(img); tmp.delete() }
        } catch (e: Exception) {
            toast("Couldn't save to ${f.name}: ${e.message}")
            prefs.diskSourcePath = ""
        }
    }

    /** Remember exactly where we were in the current game (only if a game is loaded). */
    /** Where a computer's battery-backed settings are kept between runs. */
    private fun nonVolatileFile(p: MachineProfile) = File(File(filesDir, "nvram").apply { mkdirs() }, "${p.family}.bin")

    private fun saveNonVolatile() {
        try {
            val d = emu.nonVolatile()
            if (d.isNotEmpty()) nonVolatileFile(profile).writeBytes(d)
        } catch (_: Exception) {
        }
    }

    private fun loadNonVolatile() {
        try {
            val f = nonVolatileFile(profile)
            if (f.exists()) emu.setNonVolatile(f.readBytes())
        } catch (_: Exception) {
        }
    }

    private fun saveSession() {
        saveNonVolatile()
        saveHardDisk(sync = true)
        if (prefs.gameName.isEmpty()) return
        saveModifiedDisk()
        try {
            sessionFile().writeBytes(emu.saveState())
            prefs.sessionGame = prefs.gameName
            prefs.sessionFamily = profile.family
        } catch (_: Exception) {
        }
    }

    private fun restoreSession() {
        try {
            val fam = Machines.forFamily(prefs.sessionFamily)
            if (fam !== profile) switchTo(fam, prefs.model(fam))
            emu.tapeEject()
            emu.diskEject()
            val ext = prefs.currentExt
            if (ext in MEDIA) {
                val f = currentFile(ext)
                if (f.exists()) emu.load(f.readBytes(), ext, false)
            }
            if (emu.loadState(sessionFile().readBytes())) {
                prefs.gameName = prefs.sessionGame
                toast("Resumed ${prefs.gameName}")
            } else {
                toast("Couldn't resume the last game")
            }
        } catch (e: Exception) {
            toast("Couldn't resume the last game")
        }
    }
}

/** Free replacements used when a ROM file isn't there. */
private val FREE_ROMS = mapOf(
    "c64-basic.rom" to "openroms-basic.rom",
    "c64-kernal.rom" to "openroms-kernal.rom",
    "c64-chargen.rom" to "openroms-chargen.rom",
    "tos100uk.img" to "emutos-192uk.img",
    "tos102uk.img" to "emutos-192uk.img",
    "tos104uk.img" to "emutos-192uk.img",
)

/** The usual size of each ROM file (a missing one is replaced by zeros of this size). */
/** ROM files a computer can use but doesn't need (it starts without them, unannounced). */
private val OPTIONAL_ROMS = setOf("pcw-printer.rom", "atom-nfs.rom", "rm480z-mq2.rom", "nimbus-eeprom.bin")
private val COPRO_NAMES = arrayOf("None", "6502 Second Processor", "32016 Second Processor", "Z80 Second Processor", "Torch Z80 Communicator", "80186 Second Processor", "Master Turbo (65C102, 4 MHz)", "ARM Second Processor")
private const val MDFS_ROM = "sj-mdfs103.rom"

private val ELK_ADFS = arrayOf("Acorn ADFS 1.00", "PRES ADFS 1.13", "PRES ADFS 1.15")
private val ELK_DFS = arrayOf("ACP 1770 DFS 2.10", "ACP Advanced 1770 DFS 2.00")

private val ROM_SIZES = mapOf("openbios-ppc.elf" to 677196, "imac-video.ndrv" to 18752, "acornsys-dos3.rom" to 4096, "acornsys-dos5.rom" to 4096, "acornsys-char80.rom" to 2048, "acornsys-basic.rom" to 4096, "acornsys-float.rom" to 4096, "atom-nfs.rom" to 4096, "lynx.rom" to 73728, "newbrain.rom" to 185344, "sol20.rom" to 8192, "sorcerer.rom" to 30720, "triplex.rom" to 16388, "m20.rom" to 16384, "c900.rom" to 32768, "coco-disk.rom" to 8192, "dragondos.rom" to 8192, "electron-adfs.rom" to 16384, "electron-dfs.rom" to 16384, "electron-plus1.rom" to 4096, "pcw-printer.rom" to 1024, "electron-adfs113.rom" to 16384, "electron-adfs115.rom" to 16384, "electron-dfs200.rom" to 16384, "apple2-disk2.rom" to 256, "apple2-ssc.rom" to 2048, "apple2-video.rom" to 2048, "apple2.rom" to 12288, "apple2e-enh.rom" to 16384, "apple2e-video.rom" to 4096, "apple2e.rom" to 16384, "apple2gs.chr" to 4096, "apple2gs.rom" to 262144, "apple2plus.rom" to 12288, "apricot-bios.rom" to 16384, "archimedes-cmos.bin" to 256, "ataribas.rom" to 8192, "atarixl.rom" to 16384, "atom-basic.rom" to 4096, "atom-dos.rom" to 4096, "atom-float.rom" to 4096, "atom-kernel.rom" to 4096, "amcom-enet614b.rom" to 16384, "amcom-enet623m.rom" to 16384, "amcom-wfs634b.rom" to 16384, "bbc-adfs130.rom" to 16384, "bbc-dnfs.rom" to 16384, "bbcmaster-anfs425.rom" to 16384, "bbc-basic2.rom" to 16384, "bbc-dfs226.rom" to 16384, "bbc-os12.rom" to 16384, "bbc-teletext.rom" to 46080, "bbc-tube6502.rom" to 2048, "bbcbplus-mos200.rom" to 16384, "bbcmc-mos510.rom" to 65536, "bbc-pandora200.rom" to 32768, "bbcabc-mos200.rom" to 16384, "bbc-tubez80.rom" to 4096, "bbctorch-cccp102.rom" to 8192, "bbctorch-mcp121abl.rom" to 16384, "bbctorch-mcp121abw.rom" to 16384, "bbctorch-mcp122abm.rom" to 16384, "bbc-znos101.rom" to 8192, "bbc-m512bios.rom" to 16384, "bbc-ats30.rom" to 16384, "bbc-dfs8271.rom" to 16384, "bbc-tube65c102.rom" to 4096, "bbc-armeval101.rom" to 16384, "bbcmaster-mos320.cmos" to 64, "bbcmaster-mos320.rom" to 131072, "c128-basic.rom" to 32768, "c128-chargen.rom" to 8192, "c128-kernal.rom" to 16384, "c64-1541.rom" to 16384, "c64-basic.rom" to 8192, "c64-chargen.rom" to 4096, "c64-kernal.rom" to 8192, "cga-font.rom" to 2048, "coco2.rom" to 16384, "cpc-amsdos.rom" to 16384, "cpc-rs232.rom" to 8192, "cpc464.rom" to 32768, "cpc6128.rom" to 32768, "dragon32.rom" to 16384, "dragon64.rom" to 32768, "electron-os100.rom" to 16384, "emutos-192uk.img" to 196608, "kick13.rom" to 262144, "kick204.rom" to 524288, "kick31.rom" to 524288, "lisa.rom" to 16640, "mac-system3.img" to 819200, "mac-system608.img" to 819200, "macplus.rom" to 131072, "max80-boot.rom" to 512, "rm380z.rom" to 7680, "rm480z.rom" to 40960, "rm480z-mq2.rom" to 8192, "nimbus.rom" to 65536, "nimbus-hexec.rom" to 4096, "nimbus-eeprom.bin" to 32, "osborne1.rom" to 6144, "osbexec.rom" to 8192, "kayproii.rom" to 6144, "msx-disk.rom" to 16384, "msx-rs232.rom" to 16384, "msx1-bios.rom" to 32768, "msx2-bios.rom" to 32768, "msx2-sub.rom" to 16384, "oric-atmos.rom" to 16384, "oric-microdisc.rom" to 8192, "oric1.rom" to 16384, "pc-freedos.img" to 368640, "seabios.bin" to 131072, "vgabios-stdvga.bin" to 39424, "vgabios-cirrus.bin" to 39424, "pcxt.rom" to 65536, "pc1512.rom" to 24576, "pc1640.rom" to 49152, "pet.rom" to 79872, "plexus-u15.rom" to 32768, "plexus-u17.rom" to 32768, "plus4-3plus1-hi.rom" to 16384, "plus4-3plus1-lo.rom" to 16384, "plus4-basic.rom" to 16384, "plus4-kernal.rom" to 16384, "ql-ipc.rom" to 2048, "ql-js.rom" to 49152, "ql-minerva.rom" to 49152, "ql-tk2.rom" to 16384, "rainbow.rom" to 37376, "riscos311.rom" to 2097152, "spectrum-if1.rom" to 8192, "spectrum-pentagon.rom" to 32768, "spectrum-plus2.rom" to 32768, "spectrum-plus3.rom" to 65536, "spectrum-trdos.rom" to 16384, "spectrum128-0.rom" to 16384, "spectrum128-1.rom" to 16384, "spectrum48.rom" to 16384, "tandy1000.rom" to 65536, "ti99-rs232.rom" to 4096, "ti99.rom" to 81920, "tos100uk.img" to 196608, "tos102uk.img" to 196608, "tos104uk.img" to 196608, "trs80-model1.rom" to 12288, "trs80-model3.rom" to 14336, "vic20-basic.rom" to 8192, "vic20-chargen.rom" to 4096, "vic20-kernal-ntsc.rom" to 8192, "vic20-kernal.rom" to 8192, "victor9k-bios.rom" to 8192, "victor9k-gcr.rom" to 2048, "victor9k-kb.rom" to 1024, "victor9k-scp.rom" to 1024, "zx81.rom" to 8192)
