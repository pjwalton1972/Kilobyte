// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
package uk.kilobyteduo

import android.annotation.SuppressLint
import android.content.Context
import android.graphics.Bitmap
import android.graphics.BitmapShader
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Matrix
import android.graphics.Paint
import android.graphics.Path
import android.graphics.PorterDuff
import android.graphics.PorterDuffXfermode
import android.graphics.RadialGradient
import android.graphics.Rect
import android.graphics.RectF
import android.graphics.Shader
import android.view.View
import kotlin.math.max
import kotlin.math.min

/**
 * Draws the emulated display, scaled to fit whichever screen it's on, with the
 * chosen monitor colour and screen effects (scanlines, shadow mask, glow, a
 * curved tube).
 */
@SuppressLint("ViewConstructor")
class ScreenView(context: Context, private val emu: Emulator) : View(context) {

    enum class Scale(val label: String) { INTEGER("Sharp (integer scale)"), FIT("Fit screen"), STRETCH("Stretch") }

    var scale = Scale.INTEGER
        set(v) { field = v; invalidate() }
    var scanlines = false
        set(v) { field = v; invalidate() }
    /** Show only the picture, without the computer's border. */
    var borderless = false
        set(v) { field = v; invalidate() }
    var monitor = Monitor.ORIGINAL
        set(v) { field = v; paint.colorFilter = v.filter; glowPaint.colorFilter = v.filter; invalidate() }
    /** An aperture grille over the picture. */
    var mask = false
        set(v) { field = v; invalidate() }
    /** Bright parts bleed light round them. */
    var glow = false
        set(v) { field = v; invalidate() }
    /** A curved tube: the picture bows, with rounded, darker corners. */
    var curve = false
        set(v) { field = v; invalidate() }

    private val src = Rect()
    private val dst = Rect()
    private val full = RectF()
    private val paint = Paint()
    private val scanPaint = Paint().apply { color = 0x55000000 }

    // curvature
    private val meshW = 32
    private val meshH = 24
    private val verts = FloatArray((meshW + 1) * (meshH + 1) * 2)
    private val tube = Path()
    private val vignettePaint = Paint()
    private var vignetteFor = Rect()

    // scanlines drawn through the mesh: one dark row in three
    private var scanBmp: Bitmap? = null
    private val scanBmpPaint = Paint().apply { isFilterBitmap = false }

    // glow: a small blurred copy added on top
    private var glowBmp: Bitmap? = null
    private val glowCanvas = Canvas()
    private val glowDown = Paint().apply { isFilterBitmap = true }
    private val glowPaint = Paint().apply {
        isFilterBitmap = true
        alpha = 120
        xfermode = PorterDuffXfermode(PorterDuff.Mode.ADD)
    }

    // shadow mask: red, green and blue stripes multiplied over the picture
    private val maskPaint = Paint().apply { xfermode = PorterDuffXfermode(PorterDuff.Mode.MULTIPLY) }
    private val maskShader: BitmapShader by lazy {
        val tile = Bitmap.createBitmap(3, 1, Bitmap.Config.ARGB_8888)
        tile.setPixel(0, 0, Color.rgb(255, 150, 150))
        tile.setPixel(1, 0, Color.rgb(150, 255, 150))
        tile.setPixel(2, 0, Color.rgb(150, 150, 255))
        BitmapShader(tile, Shader.TileMode.REPEAT, Shader.TileMode.REPEAT)
    }
    private val maskMatrix = Matrix()

    init {
        setBackgroundColor(Color.BLACK)
    }

    override fun onDraw(canvas: Canvas) {
        val w = width
        val h = height
        val area = emu.displayArea
        if (borderless && area.size == 4 && area[2] > 0 && area[3] > 0 &&
            area[0] + area[2] <= emu.width && area[1] + area[3] <= emu.height) {
            src.set(area[0], area[1], area[0] + area[2], area[1] + area[3])
        } else src.set(0, 0, emu.width, emu.height)
        val bw = src.width()
        val bh = src.height()
        val aspect = emu.pixelAspect
        val vw = bw * aspect          // width in square pixels
        when (scale) {
            Scale.INTEGER -> {
                val s = max(1, min((w / vw).toInt(), h / bh))
                val dw = (vw * s).toInt()
                val dh = bh * s
                dst.set((w - dw) / 2, (h - dh) / 2, (w - dw) / 2 + dw, (h - dh) / 2 + dh)
                // Crisp when every source pixel maps to a whole number of screen pixels.
                paint.isFilterBitmap = (dw % bw) != 0 || curve
            }
            Scale.FIT -> {
                val s = min(w / vw, h.toFloat() / bh)
                val dw = (vw * s).toInt()
                val dh = (bh * s).toInt()
                dst.set((w - dw) / 2, (h - dh) / 2, (w - dw) / 2 + dw, (h - dh) / 2 + dh)
                paint.isFilterBitmap = true
            }
            Scale.STRETCH -> {
                dst.set(0, 0, w, h)
                paint.isFilterBitmap = true
            }
        }

        synchronized(emu.bitmapLock) {
            val b = emu.bitmap
            if (src.right > b.width || src.bottom > b.height) src.set(0, 0, b.width, b.height)
            // Where the whole bitmap lands, so that src fills dst.
            val sx = dst.width().toFloat() / src.width()
            val sy = dst.height().toFloat() / src.height()
            full.set(dst.left - src.left * sx, dst.top - src.top * sy, 0f, 0f)
            full.right = full.left + b.width * sx
            full.bottom = full.top + b.height * sy

            canvas.save()
            if (curve) {
                buildMesh()
                val r = min(dst.width(), dst.height()) * 0.045f
                tube.reset()
                tube.addRoundRect(RectF(dst), r, r, Path.Direction.CW)
                canvas.clipPath(tube)
                canvas.drawBitmapMesh(b, meshW, meshH, verts, 0, null, 0, paint)
            } else {
                canvas.clipRect(dst)
                canvas.drawBitmap(b, src, dst, paint)
            }

            if (glow) {
                val gw = max(1, b.width / 5)
                val gh = max(1, b.height / 5)
                var g = glowBmp
                if (g == null || g.width != gw || g.height != gh) {
                    g = Bitmap.createBitmap(gw, gh, Bitmap.Config.ARGB_8888)
                    glowBmp = g
                }
                g!!.eraseColor(Color.BLACK)
                glowCanvas.setBitmap(g)
                glowCanvas.drawBitmap(b, null, Rect(0, 0, gw, gh), glowDown)
                glowCanvas.setBitmap(null)
                if (curve) canvas.drawBitmapMesh(g, meshW, meshH, verts, 0, null, 0, glowPaint)
                else canvas.drawBitmap(g, null, full, glowPaint)
            }

            if (scanlines) {
                val lineH = dst.height().toFloat() / bh
                if (lineH >= 2.5f) {
                    if (curve) {
                        var s = scanBmp
                        if (s == null || s.height != b.height * 3) {
                            s = Bitmap.createBitmap(1, b.height * 3, Bitmap.Config.ARGB_8888)
                            for (y in 0 until b.height) s.setPixel(0, y * 3 + 2, 0x66000000)
                            scanBmp = s
                        }
                        canvas.drawBitmapMesh(s!!, meshW, meshH, verts, 0, null, 0, scanBmpPaint)
                    } else {
                        var y = dst.top + lineH * 0.66f
                        val l = dst.left.toFloat()
                        val r = dst.right.toFloat()
                        for (i in 0 until bh) {
                            canvas.drawRect(l, y, r, y + lineH * 0.34f, scanPaint)
                            y += lineH
                        }
                    }
                }
            }
        }

        if (mask) {
            // About one stripe per 1.2 device pixels: fine enough not to swamp small pictures.
            val stripe = max(1f, resources.displayMetrics.density * 0.8f)
            maskMatrix.setScale(stripe, stripe)
            maskShader.setLocalMatrix(maskMatrix)
            maskPaint.shader = maskShader
            canvas.drawRect(dst, maskPaint)
        }

        if (curve) {
            if (vignetteFor != dst) {
                vignetteFor = Rect(dst)
                val radius = max(dst.width(), dst.height()) * 0.75f
                vignettePaint.shader = RadialGradient(dst.exactCenterX(), dst.exactCenterY(), radius,
                    intArrayOf(0x00000000, 0x00000000, 0x70000000), floatArrayOf(0f, 0.6f, 1f), Shader.TileMode.CLAMP)
            }
            canvas.drawRect(dst, vignettePaint)
        }
        canvas.restore()
    }

    /** The mesh for a curved tube: each point of the picture moved toward the middle, more at the corners. */
    private fun buildMesh() {
        val cx = dst.exactCenterX()
        val cy = dst.exactCenterY()
        val hw = dst.width() / 2f
        val hh = dst.height() / 2f
        val k = 0.07f
        var i = 0
        for (y in 0..meshH) {
            val py = full.top + full.height() * y / meshH
            val ny = (py - cy) / hh
            for (x in 0..meshW) {
                val px = full.left + full.width() * x / meshW
                val nx = (px - cx) / hw
                verts[i++] = cx + nx / (1f + k * ny * ny) * hw
                verts[i++] = cy + ny / (1f + k * nx * nx) * hh
            }
        }
    }
}
