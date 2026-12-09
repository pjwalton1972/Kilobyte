// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
package uk.kilobyteduo

import android.app.Presentation
import android.content.Context
import android.os.Bundle
import android.view.Display
import android.view.KeyEvent
import android.view.MotionEvent
import android.view.View
import android.view.Window
import android.view.WindowInsets
import android.view.WindowInsetsController
import android.view.WindowManager

/**
 * Shows a view on the handheld's second display. Button presses that arrive
 * here (after the user touches this screen it can take input focus) are
 * passed back to the activity so the controls keep working.
 */
class SecondScreen(
    outer: Context,
    display: Display,
    private val content: View,
    private val keyHandler: (KeyEvent) -> Boolean,
    private val motionHandler: (MotionEvent) -> Boolean,
) : Presentation(outer, display, android.R.style.Theme_Material_NoActionBar_Fullscreen) {

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        setContentView(content)
        window?.let { hideSystemUi(it) }
    }

    override fun dispatchKeyEvent(event: KeyEvent): Boolean =
        keyHandler(event) || super.dispatchKeyEvent(event)

    override fun dispatchGenericMotionEvent(ev: MotionEvent): Boolean =
        motionHandler(ev) || super.dispatchGenericMotionEvent(ev)
}

fun hideSystemUi(w: Window) {
    w.setDecorFitsSystemWindows(false)
    w.attributes = w.attributes.apply {
        layoutInDisplayCutoutMode = WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_SHORT_EDGES
    }
    w.insetsController?.let {
        it.hide(WindowInsets.Type.systemBars())
        it.systemBarsBehavior = WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE
    }
}
