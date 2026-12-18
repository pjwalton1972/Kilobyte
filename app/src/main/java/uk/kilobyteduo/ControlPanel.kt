// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
package uk.kilobyteduo

import android.annotation.SuppressLint
import android.content.Context
import android.graphics.Color
import android.graphics.drawable.GradientDrawable
import android.graphics.drawable.RippleDrawable
import android.content.res.ColorStateList
import android.view.MotionEvent
import android.view.Gravity
import android.view.View
import android.widget.LinearLayout
import android.widget.TextView

/** Bottom-screen panel: a toolbar of actions above the machine's keyboard. */
@SuppressLint("ViewConstructor")
class ControlPanel(
    context: Context,
    private val layout: KeyboardLayout,
    private val input: InputRouter,
    private val onButton: (Int) -> Unit,
) : LinearLayout(context) {

    companion object {
        const val OPEN = 1
        const val TAPE = 2
        const val SAVE = 3
        const val LOAD = 4
        const val RESET = 5
        const val JOY = 6
        const val MENU = 7
        const val HIDE = 8
        const val LAYOUT = 9
        const val MOUSE = 10
        /** The switch above the keys: the large keyboard, the classic one, the trackpad. */
        const val SHOW_LARGE = 11
        const val SHOW_CLASSIC = 12
        const val SHOW_PAD = 13

        /** The panel has a screen to itself (the Duo's second screen, a phone beside a TV). */
        const val DUAL = 0
        /** Over the bottom of the game, shown and hidden as wanted (one landscape screen). */
        const val OVERLAY = 1
        /** Below the game, sharing the screen (portrait, or under a foldable's hinge). */
        const val STACKED = 2
    }

    private val density = resources.displayMetrics.density
    // ~5 mm under the keys on the bottom screen, so thumbs don't sit on the bezel.
    private val gapPx = android.util.TypedValue.applyDimension(
        android.util.TypedValue.COMPLEX_UNIT_MM, 5f, resources.displayMetrics).toInt()
    private val layoutName get() = layout.name
    val keyboard = KeyboardView(context, layout) { code, down ->
        if (down) input.pressKey(code) else input.releaseKey(code)
    }
    private val tapeBtn: TextView
    private val joyBtn: TextView
    private val hideBtn: TextView
    private val layoutBtn: TextView
    private val mouseBtn: TextView
    /** Shown instead of the keyboard on mouse computers when chosen. */
    val trackpad = TrackpadView(context, input).apply { visibility = View.GONE }
    private val infoMouse: TouchMouse
    private var mouseMachine = false
    private val info: TextView
    private var lastInfo = ""
    // Declared before init {}, which already calls setInfo().
    private var battery = ""
    private var lastArgs: () -> Unit = {}
    private val buttons = ArrayList<TextView>()
    /** A small switch just above the keys, when there's more than one thing to show there. */
    private val switchRow = LinearLayout(context).apply {
        orientation = HORIZONTAL
        gravity = Gravity.END or Gravity.CENTER_VERTICAL
        visibility = View.GONE
    }
    private val switchGroup = LinearLayout(context).apply { orientation = HORIZONTAL }
    /** On a phone or tablet (no info area): the battery and the drive, at the left of the switch row. */
    private val status = TextView(context).apply {
        textSize = 12f
        maxLines = 1
        ellipsize = android.text.TextUtils.TruncateAt.END
        gravity = Gravity.START or Gravity.CENTER_VERTICAL
        importantForAccessibility = View.IMPORTANT_FOR_ACCESSIBILITY_YES
    }
    private var statusText = ""
    private var classicAvailable = false
    private var classicShown = false
    private var padShown = false
    private var keysShown = true
    private var caseColour = Color.BLACK
    private var switchNext: () -> Unit = {}
    private var lastSwitch = 0L
    // (a second touch within a moment is the same tap: a finger's bounce, or two fingers)
    private fun switchTap(act: () -> Unit) {
        val now = android.os.SystemClock.uptimeMillis()
        if (now - lastSwitch < 350) return
        lastSwitch = now
        post { act() }
    }
    private fun next() = switchNext()

    init {
        orientation = VERTICAL
        setBackgroundColor(AppLook.current.panel)
        val bar = LinearLayout(context).apply {
            orientation = HORIZONTAL
            setPadding(dp(5), dp(5), dp(5), 0)
        }
        fun add(label: String, id: Int, weight: Float = 1f): TextView {
            val tv = TextView(context).apply {
                text = label
                textSize = 15f
                gravity = Gravity.CENTER
                isAllCaps = false
                setOnClickListener { onButton(id) }
            }
            styleButton(tv)
            buttons += tv
            bar.addView(tv, LayoutParams(0, LayoutParams.MATCH_PARENT, weight).apply {
                marginEnd = dp(5)
            })
            return tv
        }
        add("📂 Open", OPEN)
        tapeBtn = add("▶ Tape", TAPE)
        add("💾 Save", SAVE)
        add("⟲ Load", LOAD)
        add("Reset", RESET, 0.8f)
        layoutBtn = add("⌨ Layout", LAYOUT, 0.9f)
        mouseBtn = add("🖱 Pad", MOUSE, 0.8f).apply { visibility = View.GONE }
        joyBtn = add("🕹 Kemp", JOY)
        hideBtn = add("⌨ Hide", HIDE, 0.8f)
        add("☰ Menu", MENU, 0.9f)
        addView(bar, LayoutParams(LayoutParams.MATCH_PARENT, dp(52)))
        // The settings are in a panel that's swiped in, so no toolbar: the screen
        // and keys get the space.
        bar.visibility = View.GONE
        info = TextView(context).apply {
            setTextColor(0xFFCFCFD8.toInt())
            textSize = 16f
            gravity = Gravity.CENTER
            setPadding(dp(12), dp(4), dp(12), dp(4))
        }
        addView(info, LayoutParams(LayoutParams.MATCH_PARENT, 0, 1f))
        applyInfoColours(layout.theme.case)
        switchRow.setPadding(dp(8), dp(4), dp(20), dp(4))
        switchRow.addView(status, LayoutParams(0, LayoutParams.MATCH_PARENT, 1f).apply { marginStart = dp(6); marginEnd = dp(8) })
        switchRow.addView(switchGroup, LayoutParams(LayoutParams.WRAP_CONTENT, LayoutParams.MATCH_PARENT))
        addView(switchRow, LayoutParams(LayoutParams.MATCH_PARENT, dp(42)))
        // The switch sits at the right-hand edge, where gesture navigation watches
        // for a swipe meaning Back and would swallow taps: it asks for that edge back.
        // Android lets an app take back only 200dp of each edge, which the keys can
        // use up, so the switch also sits in clear of the strip the gesture uses.
        switchRow.addOnLayoutChangeListener { v, l, t, r, b, _, _, _, _ ->
            if (android.os.Build.VERSION.SDK_INT >= 29) {
                v.systemGestureExclusionRects = listOf(android.graphics.Rect(0, 0, r - l, b - t))
                val inset = v.rootWindowInsets?.systemGestureInsets?.right ?: 0
                val want = maxOf(dp(20), inset + dp(10))
                if (v.paddingRight != want) v.post { v.setPadding(dp(8), dp(4), want, dp(4)) }
            }
        }
        addView(keyboard, LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT))
        addView(trackpad, LayoutParams(LayoutParams.MATCH_PARENT, dp(260)))
        // On mouse computers the space above the keyboard doubles as a small trackpad.
        infoMouse = TouchMouse(info, input)
        // A swipe down over this space (above the keys) opens the settings panel.
        var swipeY = -1f
        info.setOnTouchListener { _, e ->
            if (mouseMachine) return@setOnTouchListener infoMouse.onTouch(e)
            when (e.actionMasked) {
                MotionEvent.ACTION_DOWN -> swipeY = e.y
                MotionEvent.ACTION_MOVE -> if (swipeY >= 0 && e.y - swipeY > dp(40)) { swipeY = -1f; onButton(MENU) }
                MotionEvent.ACTION_UP, MotionEvent.ACTION_CANCEL -> swipeY = -1f
            }
            true
        }
        setInfo("", layoutName, tapeLoaded = false, tapePlaying = false)
    }

    /** Shows the loaded game and tape status in the space above the keyboard. */
    fun setInfo(game: String, machine: String, tapeLoaded: Boolean, tapePlaying: Boolean, diskLoaded: Boolean = false,
                driveBusy: Boolean = false, hasTape: Boolean = true, hardDisk: String = "") {
        val title = game.ifEmpty { machine }
        val tape = when {
            driveBusy -> "Disk drive running ●"
            hasTape && tapePlaying && tapeLoaded -> "Tape playing ▶"
            hasTape && tapeLoaded -> "Tape stopped"
            diskLoaded -> "Disk in drive A"
            hardDisk.isNotEmpty() -> "Hard disk: $hardDisk"
            hasTape -> "No tape inserted"
            else -> "No disk inserted"
        }
        lastArgs = { setInfo(game, machine, tapeLoaded, tapePlaying, diskLoaded, driveBusy, hasTape, hardDisk) }
        var text = if (game.isEmpty()) "$title\n$tape" else "$title\n$machine  ·  $tape"
        if (battery.isNotEmpty()) text += "\n$battery"
        // (a phone shows no info area: the same, short, beside the switch)
        val short = when {
            driveBusy -> "● Drive"
            hasTape && tapePlaying && tapeLoaded -> "▶ Tape"
            else -> ""
        }
        val st = listOf(battery, short).filter { it.isNotEmpty() }.joinToString("   ")
        if (st != statusText) { statusText = st; status.text = st; refreshSwitch() }
        text += if (Product.RETROBEEB) "\nSwipe down here for discs and settings" else "\nSwipe down here for settings"
        if (text == lastInfo) return
        lastInfo = text
        val s = android.text.SpannableString(text)
        s.setSpan(android.text.style.RelativeSizeSpan(1.6f), 0, title.length, 0)
        s.setSpan(android.text.style.StyleSpan(android.graphics.Typeface.BOLD), 0, title.length, 0)
        s.setSpan(android.text.style.ForegroundColorSpan(titleColour), 0, title.length, 0)
        info.text = s
    }

    /** Battery level line under the game info (bottom screen). */
    fun setBattery(text: String) {
        if (text == battery) return
        battery = text
        lastArgs()
    }

    private fun dp(v: Int) = (v * density).toInt()

    fun setKeyboardLayout(l: KeyboardLayout) {
        keyboard.setLayout(l)
        applyInfoColours(l.theme.case)
        trackpad.caseColour = l.theme.case
        refreshSwitch()
    }

    /**
     * Fills the switch above the keys with what this computer has: the large
     * keyboard, its classic keyboard and the trackpad. With only one, it hides.
     */
    private fun refreshSwitch() {
        val choices = ArrayList<Pair<String, Int>>()
        choices += "⌨ Large" to SHOW_LARGE
        if (classicAvailable) choices += "⌨ Classic" to SHOW_CLASSIC
        if (mouseMachine) choices += "🖱 Trackpad" to SHOW_PAD
        val current = when {
            padShown && mouseMachine -> SHOW_PAD
            classicShown && classicAvailable -> SHOW_CLASSIC
            else -> SHOW_LARGE
        }
        val showStatus = mode != DUAL && statusText.isNotEmpty()
        status.visibility = if (showStatus) View.VISIBLE else View.GONE
        switchRow.visibility = if (keysShown && (choices.size > 1 || showStatus)) View.VISIBLE else View.GONE
        switchRow.setBackgroundColor(caseColour)
        switchGroup.removeAllViews()
        val lum = 0.299 * Color.red(caseColour) + 0.587 * Color.green(caseColour) + 0.114 * Color.blue(caseColour)
        val light = lum > 140
        val ink = if (light) 0xFF2A2620.toInt() else 0xFFE6E6EE.toInt()
        status.setTextColor(ink)
        switchGroup.visibility = if (choices.size > 1) View.VISIBLE else View.GONE
        val radius = 13f * density
        switchGroup.background = GradientDrawable().apply {
            cornerRadius = radius
            setColor(if (light) 0x1A000000 else 0x26FFFFFF)
            setStroke(dp(1), if (light) 0x40000000 else 0x50FFFFFF)
        }
        for ((label, id) in choices) {
            val on = id == current
            switchGroup.addView(TextView(context).apply {
                text = label
                textSize = 12f
                gravity = Gravity.CENTER
                setPadding(dp(12), 0, dp(12), 0)
                setTextColor(if (on) caseColour else ink)
                if (on) background = GradientDrawable().apply { cornerRadius = radius; setColor(ink) }
                contentDescription = if (on) "$label, showing" else "Show the ${label.drop(2).lowercase()}"
                // The one showing moves on to the next, so a tap anywhere does something.
                // (On the touch itself rather than a click, which needs the finger to lift
                // cleanly: a click lost to a slip or a cancelled touch was a tap that did nothing.)
                setOnTouchListener { v, e ->
                    if (e.actionMasked == MotionEvent.ACTION_DOWN) { v.isPressed = true; switchTap { if (on) next() else onButton(id) } }
                    if (e.actionMasked == MotionEvent.ACTION_UP || e.actionMasked == MotionEvent.ACTION_CANCEL) v.isPressed = false
                    true
                }
            }, LayoutParams(LayoutParams.WRAP_CONTENT, LayoutParams.MATCH_PARENT))
        }
        switchNext = {
            val i = choices.indexOfFirst { it.second == current }
            onButton(choices[(i + 1) % choices.size].second)
        }
        // Tapping the strip beside the switch moves on too.
        switchRow.setOnTouchListener { _, e -> if (e.actionMasked == MotionEvent.ACTION_DOWN) switchTap { next() }; true }
    }

    /**
     * Mouse computers get the trackpad button, and the info area works as a
     * trackpad; `pad` swaps the keyboard for the full-size trackpad.
     */
    fun setMouseMode(available: Boolean, pad: Boolean) {
        mouseMachine = available
        mouseBtn.visibility = if (available) View.VISIBLE else View.GONE
        val showPad = available && pad
        if (showPad) {
            // As much room as the keys are allowed, not just what the (often
            // shorter, classic) keyboard happened to take.
            val screenH = resources.displayMetrics.heightPixels
            val room = if (keyboard.maxHeightPx < Int.MAX_VALUE) keyboard.maxHeightPx else (screenH * 0.42f).toInt()
            val h = maxOf(keyboard.height, room, dp(220))
            trackpad.layoutParams = trackpad.layoutParams.apply { height = h }
        }
        keyboard.visibility = if (showPad) View.GONE else View.VISIBLE
        trackpad.visibility = if (showPad) View.VISIBLE else View.GONE
        mouseBtn.text = if (showPad) "⌨ Keys" else "🖱 Pad"
        if (showPad) keyboard.releaseAll()
        padShown = pad
        refreshSwitch()
    }

    private var titleColour = Color.WHITE

    private fun styleButton(tv: TextView) {
        val look = AppLook.current
        tv.setTextColor(look.buttonText)
        tv.background = RippleDrawable(
            ColorStateList.valueOf(if (look.light) 0x30000000 else 0x40FFFFFF),
            GradientDrawable().apply {
                setColor(look.button); cornerRadius = 8f * resources.displayMetrics.density
                if (look.light) setStroke((resources.displayMetrics.density).toInt().coerceAtLeast(1), 0x33000000)
            },
            null,
        )
    }

    /** Recolour the bar for the current app look. */
    fun applyLook() {
        setBackgroundColor(AppLook.current.panel)
        for (b in buttons) styleButton(b)
    }

    /** Dark text on light keyboard cases (Atari 800XL), light text on dark ones. */
    private fun applyInfoColours(case: Int) {
        caseColour = case
        info.setBackgroundColor(case)
        val lum = 0.299 * Color.red(case) + 0.587 * Color.green(case) + 0.114 * Color.blue(case)
        val light = lum > 140
        titleColour = if (light) 0xFF15130F.toInt() else Color.WHITE
        info.setTextColor(if (light) 0xFF3A362F.toInt() else 0xFFCFCFD8.toInt())
        lastInfo = ""
        lastArgs()
    }

    /** The tape button shows only for computers that take tapes. */
    fun setTapeAvailable(available: Boolean) {
        tapeBtn.visibility = if (available) View.VISIBLE else View.GONE
    }

    fun setTapeState(loaded: Boolean, playing: Boolean) {
        tapeBtn.alpha = if (loaded) 1f else 0.4f
        tapeBtn.text = if (playing) "■ Stop" else "▶ Tape"
    }

    /** The layout button shows only for computers with two keyboards. */
    fun setLayoutChoice(available: Boolean, classic: Boolean) {
        layoutBtn.visibility = if (available) View.VISIBLE else View.GONE
        layoutBtn.text = if (classic) "⌨ Big keys" else "⌨ Classic"
        classicAvailable = available
        classicShown = classic
        refreshSwitch()
    }

    fun setJoystickText(text: String) {
        joyBtn.text = text
    }

    var mode = DUAL
        private set

    /** Arrange the panel for where it is; [maxKeyboardPx] caps the keyboard's height. */
    fun setMode(m: Int, maxKeyboardPx: Int = Int.MAX_VALUE) {
        mode = m
        hideBtn.visibility = if (m == DUAL) View.GONE else View.VISIBLE
        // Sharing a screen with the game: no info area, keys to the bottom edge.
        info.visibility = if (m == DUAL) View.VISIBLE else View.GONE
        keyboard.bottomGapPx = if (m == DUAL) gapPx else 0
        keyboard.maxHeightPx = maxKeyboardPx
        refreshSwitch()
    }

    /** Show or hide just the keys (stacked: the toolbar stays). */
    fun showKeys(show: Boolean) {
        keyboard.visibility = if (show) View.VISIBLE else View.GONE
        if (!show) keyboard.releaseAll()
        keysShown = show
        refreshSwitch()
    }
}
