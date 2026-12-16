// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
package uk.kilobyteduo

import android.content.Context
import android.graphics.ColorMatrix
import android.graphics.ColorMatrixColorFilter
import android.view.ContextThemeWrapper

/**
 * How the app's own parts look: the menus, dialogs and file browser (a dialog
 * theme) and the control bar above the keyboard.
 */
enum class AppLook(
    val label: String,
    val style: Int,
    val light: Boolean,
    val panel: Int,          // control bar background
    val button: Int,         // its buttons
    val buttonText: Int,
    val info: Int,           // the info line's text on dark keyboard cases
) {
    DARK("Dark", R.style.LookDark, false, 0xFF111114.toInt(), 0xFF24324A.toInt(), 0xFFFFFFFF.toInt(), 0xFFCFCFD8.toInt()),
    LIGHT("Light", R.style.LookLight, true, 0xFFE4E1DA.toInt(), 0xFFFFFFFF.toInt(), 0xFF1D1C1A.toInt(), 0xFFCFCFD8.toInt()),
    BLUE("Midnight blue", R.style.LookBlue, false, 0xFF0B1226.toInt(), 0xFF22386A.toInt(), 0xFFE3EAFF.toInt(), 0xFFC9D4F2.toInt()),
    BEIGE("Home computer beige", R.style.LookBeige, true, 0xFFD3C7AC.toInt(), 0xFFEFE7D4.toInt(), 0xFF2B2118.toInt(), 0xFFCFCFD8.toInt()),
    GREEN("Green screen", R.style.LookGreen, false, 0xFF040A04.toInt(), 0xFF0E2A12.toInt(), 0xFF57FF7A.toInt(), 0xFF57FF7A.toInt()),
    AMBER("Amber screen", R.style.LookAmber, false, 0xFF0C0701.toInt(), 0xFF2E1D04.toInt(), 0xFFFFB000.toInt(), 0xFFFFB000.toInt()),
    // The BBC Micro: its black keyboard surround, red function keys and cream case.
    BBC("BBC Micro", R.style.LookBbc, true, 0xFF1E1B19.toInt(), 0xFFC23B22.toInt(), 0xFFFFFFFF.toInt(), 0xFFE9E0CB.toInt());

    companion object {
        var current = DARK
        /** A context whose text colours suit the current look (for views shown in its dialogs). */
        fun themed(ctx: Context): Context = ContextThemeWrapper(ctx, current.style)
    }
}

/** The on-screen keyboard: each computer's own colours, or one style for all. */
enum class KeyStyle(val label: String) {
    MACHINE("The computer's own"),
    DARK("Dark"),
    LIGHT("Light"),
    GREEN("Green screen"),
    AMBER("Amber screen");

    fun apply(l: KeyboardLayout): KeyboardLayout {
        val t = l.theme
        val n = when (this) {
            MACHINE -> return l
            DARK -> KeyTheme(case = 0xFF151518.toInt(), key = 0xFF2C2C33.toInt(), label = 0xFFFFFFFF.toInt(),
                special = 0xFF40404A.toInt(), specialLabel = 0xFFFFFFFF.toInt(), function = 0xFF2E4672.toInt(),
                functionLabel = 0xFFFFFFFF.toInt(), keyword = 0xFFB9BDC7.toInt(), symbol = 0xFFFF9A6C.toInt(),
                brandColor = 0xFFE6E6EA.toInt(), brandAccentColor = 0xFF9DA3B0.toInt())
            LIGHT -> KeyTheme(case = 0xFFD9DBDF.toInt(), key = 0xFFFFFFFF.toInt(), label = 0xFF202124.toInt(),
                special = 0xFFC2C5CB.toInt(), specialLabel = 0xFF202124.toInt(), function = 0xFFB7CBEA.toInt(),
                functionLabel = 0xFF13233F.toInt(), keyword = 0xFF5F6368.toInt(), symbol = 0xFFC5221F.toInt(),
                brandColor = 0xFF202124.toInt(), brandAccentColor = 0xFF5F6368.toInt())
            GREEN -> KeyTheme(case = 0xFF020702.toInt(), key = 0xFF0A1A0C.toInt(), label = 0xFF57FF7A.toInt(),
                special = 0xFF10301A.toInt(), specialLabel = 0xFF57FF7A.toInt(), function = 0xFF164524.toInt(),
                functionLabel = 0xFFA8FFB8.toInt(), keyword = 0xFF2FB04A.toInt(), symbol = 0xFF9CFFB0.toInt(),
                brandColor = 0xFF57FF7A.toInt(), brandAccentColor = 0xFF2FB04A.toInt())
            AMBER -> KeyTheme(case = 0xFF080400.toInt(), key = 0xFF1C1103.toInt(), label = 0xFFFFB000.toInt(),
                special = 0xFF332006.toInt(), specialLabel = 0xFFFFB000.toInt(), function = 0xFF4A2E08.toInt(),
                functionLabel = 0xFFFFD27A.toInt(), keyword = 0xFFB87C00.toInt(), symbol = 0xFFFFD27A.toInt(),
                brandColor = 0xFFFFB000.toInt(), brandAccentColor = 0xFFB87C00.toInt())
        }
        // Keep the computer's name along the top and its indicator lights.
        val theme = n.copy(brand = t.brand, brandAccent = t.brandAccent, leds = t.leds)
        return KeyboardLayout(l.name, l.rows, theme, l.extendedMode, l.aligned, l.rowHeights)
    }
}

/** The colour of the picture: as the computer makes it, or one phosphor colour (by brightness). */
enum class Monitor(val label: String, private val r: Float, private val g: Float, private val b: Float) {
    ORIGINAL("As the computer makes it", 0f, 0f, 0f),
    GREEN("Green phosphor", 0.30f, 1.00f, 0.42f),
    AMBER("Amber phosphor", 1.00f, 0.66f, 0.05f),
    WHITE("White", 0.95f, 0.97f, 1.00f),
    PAPER("Paper white (warm)", 1.00f, 0.95f, 0.84f),
    BLUE("Blue-white", 0.72f, 0.86f, 1.00f);

    /** A filter turning each pixel's brightness into this phosphor's colour (null: unchanged). */
    val filter: ColorMatrixColorFilter? by lazy {
        if (this == ORIGINAL) null else {
            // Brightness, lifted a little so dim mono colours (a green or amber screen
            // the computer already draws) still reach full brightness.
            val k = 1.25f
            fun row(c: Float) = floatArrayOf(0.299f * k * c, 0.587f * k * c, 0.114f * k * c, 0f, 0f)
            ColorMatrixColorFilter(ColorMatrix(row(r) + row(g) + row(b) + floatArrayOf(0f, 0f, 0f, 1f, 0f)))
        }
    }
}
