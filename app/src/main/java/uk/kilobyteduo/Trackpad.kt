// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
package uk.kilobyteduo

import android.annotation.SuppressLint
import android.content.Context
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Paint
import android.graphics.RectF
import android.os.Handler
import android.os.Looper
import android.os.SystemClock
import android.view.MotionEvent
import android.view.View
import kotlin.math.hypot

/**
 * Turns finger movement on a view into mouse movement, like a laptop trackpad:
 * drag to move, tap to click, two-finger tap for the right button, and
 * tap then touch again and drag to hold the left button down (drag and drop).
 */
class TouchMouse(private val view: View, private val input: InputRouter) {
    private val ui = Handler(Looper.getMainLooper())
    private val slop = 10f * view.resources.displayMetrics.density
    private var lastX = 0f
    private var lastY = 0f
    private var downX = 0f
    private var downY = 0f
    private var downTime = 0L
    private var lastTapUp = 0L
    private var moved = false
    private var fingers = 0
    private var dragging = false
    private var active = false

    /** Mouse units per pixel of finger movement: crossing the pad moves about 400 units. */
    private val scale: Float get() = 400f / maxOf(1, view.width).toFloat()

    fun onTouch(e: MotionEvent): Boolean {
        val now = SystemClock.uptimeMillis()
        when (e.actionMasked) {
            MotionEvent.ACTION_DOWN -> {
                active = true
                lastX = e.x; lastY = e.y; downX = e.x; downY = e.y
                downTime = now; moved = false; fingers = 1
                // A second touch straight after a tap holds the button for dragging.
                if (now - lastTapUp < 280) {
                    dragging = true
                    input.mouseButton(0, true)
                }
            }
            MotionEvent.ACTION_POINTER_DOWN, MotionEvent.ACTION_POINTER_UP -> {
                fingers = maxOf(fingers, e.pointerCount)
                // Carry on from whichever finger is first now, without a jump.
                val i = if (e.actionMasked == MotionEvent.ACTION_POINTER_UP && e.actionIndex == 0) 1 else 0
                if (i < e.pointerCount) { lastX = e.getX(i); lastY = e.getY(i) }
            }
            MotionEvent.ACTION_MOVE -> {
                if (!active) return false
                val x = e.getX(0); val y = e.getY(0)
                if (!moved && hypot(x - downX, y - downY) > slop) moved = true
                if (moved && fingers == 1) input.mouseMove((x - lastX) * scale, (y - lastY) * scale)
                lastX = x; lastY = y
            }
            MotionEvent.ACTION_UP -> {
                if (!active) return false
                active = false
                if (dragging) {
                    dragging = false
                    input.mouseButton(0, false)
                } else if (!moved && now - downTime < 300) {
                    click(if (fingers >= 2) 1 else 0)
                    lastTapUp = if (fingers >= 2) 0L else now
                }
            }
            MotionEvent.ACTION_CANCEL -> {
                active = false
                if (dragging) { dragging = false; input.mouseButton(0, false) }
            }
        }
        return true
    }

    /** Press and let go, held long enough for the machine to notice. */
    private fun click(button: Int) {
        input.mouseButton(button, true)
        ui.postDelayed({ input.mouseButton(button, false) }, 90)
    }
}

/** Bottom-screen trackpad for mouse computers, with left and right buttons under it. */
@SuppressLint("ViewConstructor")
class TrackpadView(context: Context, private val input: InputRouter) : View(context) {
    private val density = resources.displayMetrics.density
    private val mouse = TouchMouse(this, input)
    private val pad = RectF()
    private val left = RectF()
    private val right = RectF()
    private var leftId = -1
    private var rightId = -1
    private var padId = -1
    var caseColour = 0xFFCFCDC6.toInt()
        set(v) { field = v; invalidate() }

    private val paint = Paint(Paint.ANTI_ALIAS_FLAG)
    private val text = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        textAlign = Paint.Align.CENTER
        textSize = 15f * density
    }

    override fun onSizeChanged(w: Int, h: Int, oldw: Int, oldh: Int) {
        val m = 10f * density
        val btnH = minOf(70f * density, h * 0.3f)
        pad.set(m, m, w - m, h - btnH - 2 * m)
        left.set(m, h - btnH - m, w / 2f - m / 2, h - m)
        right.set(w / 2f + m / 2, h - btnH - m, w - m, h - m)
    }

    override fun onDraw(c: Canvas) {
        c.drawColor(caseColour)
        val lum = 0.299 * Color.red(caseColour) + 0.587 * Color.green(caseColour) + 0.114 * Color.blue(caseColour)
        val dark = lum > 140
        val r = 14f * density
        paint.color = if (dark) 0xFF3B3B40.toInt() else 0xFF2A2A2F.toInt()
        c.drawRoundRect(pad, r, r, paint)
        text.color = 0xFF9A9AA2.toInt()
        val cy = pad.centerY()
        c.drawText("Drag to move  ·  tap to click", pad.centerX(), cy - 10f * density, text)
        c.drawText("two-finger tap: right button  ·  tap, then hold and drag: drag", pad.centerX(), cy + 14f * density, text)
        for ((rect, held, label) in listOf(Triple(left, leftId >= 0, "Left"), Triple(right, rightId >= 0, "Right"))) {
            paint.color = if (held) 0xFF6A6A72.toInt() else if (dark) 0xFF55555B.toInt() else 0xFF44444A.toInt()
            c.drawRoundRect(rect, r, r, paint)
            text.color = Color.WHITE
            c.drawText(label, rect.centerX(), rect.centerY() + 6f * density, text)
        }
    }

    @SuppressLint("ClickableViewAccessibility")
    override fun onTouchEvent(e: MotionEvent): Boolean {
        val i = e.actionIndex
        val id = e.getPointerId(i)
        when (e.actionMasked) {
            MotionEvent.ACTION_DOWN, MotionEvent.ACTION_POINTER_DOWN -> {
                val x = e.getX(i); val y = e.getY(i)
                when {
                    left.contains(x, y) -> { leftId = id; input.mouseButton(0, true); invalidate() }
                    right.contains(x, y) -> { rightId = id; input.mouseButton(1, true); invalidate() }
                    padId < 0 -> { padId = id; mouse.onTouch(single(e, i, MotionEvent.ACTION_DOWN)) }
                    else -> mouse.onTouch(e)   // second finger on the pad: two-finger tap
                }
            }
            MotionEvent.ACTION_MOVE -> {
                val p = e.findPointerIndex(padId)
                if (p >= 0) mouse.onTouch(single(e, p, MotionEvent.ACTION_MOVE))
            }
            MotionEvent.ACTION_UP, MotionEvent.ACTION_POINTER_UP, MotionEvent.ACTION_CANCEL -> {
                val cancel = e.actionMasked == MotionEvent.ACTION_CANCEL
                if (id == leftId || (cancel && leftId >= 0)) { leftId = -1; input.mouseButton(0, false); invalidate() }
                if (id == rightId || (cancel && rightId >= 0)) { rightId = -1; input.mouseButton(1, false); invalidate() }
                if (id == padId || cancel) {
                    padId = -1
                    mouse.onTouch(single(e, i, if (cancel) MotionEvent.ACTION_CANCEL else MotionEvent.ACTION_UP))
                } else if (padId >= 0 && e.actionMasked == MotionEvent.ACTION_POINTER_UP &&
                    !left.contains(e.getX(i), e.getY(i)) && !right.contains(e.getX(i), e.getY(i))) {
                    mouse.onTouch(e)
                }
            }
        }
        return true
    }

    /** A one-finger copy of an event, so the pad only sees its own finger. */
    private fun single(e: MotionEvent, index: Int, action: Int): MotionEvent {
        val ev = MotionEvent.obtain(e.downTime, e.eventTime, action, e.getX(index), e.getY(index), 0)
        post { ev.recycle() }
        return ev
    }
}
