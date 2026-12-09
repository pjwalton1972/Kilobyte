// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
package uk.kilobyteduo
import android.view.KeyEvent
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
