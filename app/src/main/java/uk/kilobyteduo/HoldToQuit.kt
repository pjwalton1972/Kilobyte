// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
package uk.kilobyteduo

/**
 * Started by a front-end: Select and Start held together for a second go back
 * to it. Select usually opens the menu, so its press waits a moment to see
 * whether Start's coming too; Start's goes straight on. E is a key event.
 *
 * [later] runs something after so many milliseconds and gives back what
 * cancels it; [pass] gives an event to the computer; [quit] goes back.
 */
class HoldToQuit<E>(private val later: (Long, () -> Unit) -> (() -> Unit), private val pass: (E) -> Unit, private val quit: () -> Unit) {
    private var startDown = false
    private var selectWaiting: E? = null
    private var both = false
    private var cancel: () -> Unit = {}

    /** True if the event's dealt with here; otherwise it's the computer's as usual. */
    fun key(start: Boolean, down: Boolean, repeat: Boolean, e: E, copy: E = e): Boolean {
        if (down && repeat) return both || (!start && selectWaiting != null)
        if (both) {
            if (down) return true
            cancel()
            both = false
            if (!start) return true                     // (Start is still down, if the computer was told so)
            val told = startDown
            startDown = false
            return !told
        }
        if (start) {
            if (down && selectWaiting != null) { hold(); return true }
            startDown = down
            return false
        }
        if (down) {
            if (startDown) { hold(); return true }
            selectWaiting = copy
            cancel = later(300) { val w = selectWaiting; selectWaiting = null; if (w != null) pass(w) }
            return true
        }
        val waiting = selectWaiting ?: return false
        // a tap: its press now, and its release a moment later so that the computer sees it
        cancel()
        selectWaiting = null
        pass(waiting)
        later(60) { pass(copy) }
        return true
    }

    /** The app's been left: nothing's held any more. */
    fun reset() {
        cancel()
        selectWaiting = null
        both = false
        startDown = false
    }

    private fun hold() {
        cancel()
        selectWaiting = null
        both = true
        cancel = later(1000) { if (both) quit() }
    }
}
