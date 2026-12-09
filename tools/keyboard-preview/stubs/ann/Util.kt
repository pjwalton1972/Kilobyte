// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
package android.util
object TypedValue { const val COMPLEX_UNIT_MM = 5; const val COMPLEX_UNIT_DIP = 1
    fun applyDimension(unit: Int, v: Float, dm: android.view.View.DisplayMetrics) = if (unit == 5) v * dm.density * 160f / 25.4f else v * dm.density }
