// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
package uk.kilobyteduo

import android.content.Context
import android.content.Intent
import android.content.IntentFilter
import android.os.BatteryManager
import android.os.SystemClock
import kotlin.math.abs

/**
 * Battery level with an estimate of the time left. The estimate comes from
 * the charge left and the current being drawn (smoothed), or, where the
 * device doesn't report those, from how fast the level has been falling.
 */
class Battery(private val context: Context) {
    private val bm = context.getSystemService(BatteryManager::class.java)
    private var avgCurrentUa = 0.0
    private var startLevel = -1
    private var startTime = 0L
    private var lastText = ""
    private var lastUpdate = 0L

    fun text(): String {
        val now = SystemClock.elapsedRealtime()
        if (now - lastUpdate < 5000 && lastText.isNotEmpty()) return lastText
        lastUpdate = now
        val i = context.registerReceiver(null, IntentFilter(Intent.ACTION_BATTERY_CHANGED)) ?: return ""
        val level = i.getIntExtra(BatteryManager.EXTRA_LEVEL, -1)
        val scale = i.getIntExtra(BatteryManager.EXTRA_SCALE, 100)
        if (level < 0 || scale <= 0) return ""
        val pct = level * 100 / scale
        val status = i.getIntExtra(BatteryManager.EXTRA_STATUS, -1)
        val charging = status == BatteryManager.BATTERY_STATUS_CHARGING || status == BatteryManager.BATTERY_STATUS_FULL
        val icon = if (charging) "⚡" else if (pct <= 15) "🪫" else "🔋"
        lastText = if (charging) {
            startLevel = -1; avgCurrentUa = 0.0
            val ms = bm?.computeChargeTimeRemaining() ?: -1L
            when {
                status == BatteryManager.BATTERY_STATUS_FULL || pct >= 100 -> "$icon $pct%  ·  charged"
                ms > 0 -> "$icon $pct%  ·  charging, full in ${duration(ms / 60000.0)}"
                else -> "$icon $pct%  ·  charging"
            }
        } else {
            val mins = estimateMinutes(pct, now)
            if (mins != null) "$icon $pct%  ·  about ${duration(mins)} left" else "$icon $pct%"
        }
        return lastText
    }

    private fun estimateMinutes(pct: Int, now: Long): Double? {
        if (startLevel < 0 || pct > startLevel) { startLevel = pct; startTime = now }
        // Charge left / current drawn, if the battery reports them.
        var counter = (bm?.getLongProperty(BatteryManager.BATTERY_PROPERTY_CHARGE_COUNTER) ?: Long.MIN_VALUE).toDouble()
        var current = abs((bm?.getLongProperty(BatteryManager.BATTERY_PROPERTY_CURRENT_NOW) ?: Long.MIN_VALUE).toDouble())
        if (counter > 0 && counter < 100_000) counter *= 1000.0          // some devices report mAh / mA
        if (current > 0 && current < 10_000) current *= 1000.0
        if (counter > 0 && current in 20_000.0..20_000_000.0) {
            avgCurrentUa = if (avgCurrentUa == 0.0) current else avgCurrentUa * 0.8 + current * 0.2
            return counter / avgCurrentUa * 60.0
        }
        // Otherwise: how fast the level is falling.
        val dropped = startLevel - pct
        val elapsed = (now - startTime) / 60000.0
        if (dropped >= 2 && elapsed > 1) return pct * elapsed / dropped
        return null
    }

    private fun duration(mins: Double): String {
        val m = mins.toInt().coerceIn(0, 99 * 60)
        return if (m >= 60) "${m / 60} h ${m % 60} min" else "$m min"
    }
}
