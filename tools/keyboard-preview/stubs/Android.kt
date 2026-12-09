// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
@file:Suppress("unused", "UNUSED_PARAMETER")
package android.graphics

import java.awt.BasicStroke
import java.awt.Font
import java.awt.Graphics2D
import java.awt.RenderingHints
import java.awt.geom.GeneralPath
import java.awt.geom.RoundRectangle2D
import java.awt.geom.Ellipse2D
import java.awt.geom.Rectangle2D

object Color { const val WHITE = -1; const val BLACK = 0xFF000000.toInt(); const val TRANSPARENT = 0 }

class Typeface(val style: Int, val family: String) {
    companion object {
        const val NORMAL = 0; const val BOLD = 1; const val ITALIC = 2; const val BOLD_ITALIC = 3
        @JvmField val DEFAULT = Typeface(0, "SansSerif")
        @JvmField val DEFAULT_BOLD = Typeface(1, "SansSerif")
        @JvmField val MONOSPACE = Typeface(0, "Monospaced")
        @JvmField val SANS_SERIF = Typeface(0, "SansSerif")
        @JvmField val SERIF = Typeface(0, "Serif")
        fun create(f: Typeface?, style: Int) = Typeface(style, f?.family ?: "SansSerif")
        fun create(name: String?, style: Int) = Typeface(style, when (name) { "monospace" -> "Monospaced"; "serif" -> "Serif"; "sans-serif-condensed" -> "SansSerif"; else -> "SansSerif" })
    }
}

class RectF(@JvmField var left: Float = 0f, @JvmField var top: Float = 0f, @JvmField var right: Float = 0f, @JvmField var bottom: Float = 0f) {
    constructor(r: RectF) : this(r.left, r.top, r.right, r.bottom)
    fun width() = right - left
    fun height() = bottom - top
    fun centerX() = (left + right) / 2f
    fun centerY() = (top + bottom) / 2f
    fun contains(x: Float, y: Float) = x >= left && x < right && y >= top && y < bottom
    fun inset(dx: Float, dy: Float) { left += dx; right -= dx; top += dy; bottom -= dy }
    fun set(l: Float, t: Float, r: Float, b: Float) { left = l; top = t; right = r; bottom = b }
    fun offset(dx: Float, dy: Float) { left += dx; right += dx; top += dy; bottom += dy }
}

class Path {
    val p = GeneralPath()
    fun reset() = p.reset()
    fun moveTo(x: Float, y: Float) = p.moveTo(x, y)
    fun lineTo(x: Float, y: Float) = p.lineTo(x, y)
    fun quadTo(x1: Float, y1: Float, x2: Float, y2: Float) = p.quadTo(x1, y1, x2, y2)
    fun close() = p.closePath()
    fun addRoundRect(r: RectF, rx: Float, ry: Float, dir: Direction) = p.append(RoundRectangle2D.Float(r.left, r.top, r.width(), r.height(), rx * 2, ry * 2), false)
    enum class Direction { CW, CCW }
}

open class Shader
class LinearGradient(val x0: Float, val y0: Float, val x1: Float, val y1: Float, val c0: Int, val c1: Int, val tile: TileMode) : Shader()
enum class TileMode { CLAMP }
object ShaderTileMode

class Paint(flags: Int = 0) {
    companion object { const val ANTI_ALIAS_FLAG = 1 }
    enum class Align { LEFT, CENTER, RIGHT }
    enum class Style { FILL, STROKE, FILL_AND_STROKE }
    var color: Int = 0xFF000000.toInt()
    var textSize: Float = 12f
    var textAlign: Align = Align.LEFT
    var typeface: Typeface? = null
    var textScaleX: Float = 1f
    var style: Style = Style.FILL
    var strokeWidth: Float = 0f
    var shader: Shader? = null
    var isFakeBoldText = false
    var letterSpacing = 0f
    var alpha: Int
        get() = (color ushr 24) and 0xFF
        set(v) { color = (color and 0xFFFFFF) or (v shl 24) }
    fun font(): Font {
        val tf = typeface ?: Typeface.DEFAULT
        var st = Font.PLAIN
        if (tf.style and 1 != 0 || isFakeBoldText) st = st or Font.BOLD
        if (tf.style and 2 != 0) st = st or Font.ITALIC
        var f = Font(tf.family, st, 1).deriveFont(textSize)
        if (textScaleX != 1f) f = f.deriveFont(java.awt.geom.AffineTransform.getScaleInstance(textScaleX.toDouble(), 1.0))
        return f
    }
    fun measureText(s: String): Float = Canvas.measure(this, s)
    fun setShadowLayer(r: Float, dx: Float, dy: Float, c: Int) {}
    fun clearShadowLayer() {}
    fun getTextBounds(s: String, start: Int, end: Int, out: android.graphics.Rect) {
        val w = measureText(s.substring(start, end)); out.set(0, (-textSize * 0.72f).toInt(), w.toInt(), 0)
    }
}
class Rect(var left: Int = 0, var top: Int = 0, var right: Int = 0, var bottom: Int = 0) {
    fun set(l: Int, t: Int, r: Int, b: Int) { left = l; top = t; right = r; bottom = b }
    fun width() = right - left; fun height() = bottom - top
}

class Canvas(val g: Graphics2D) {
    companion object {
        private val img = java.awt.image.BufferedImage(1, 1, java.awt.image.BufferedImage.TYPE_INT_ARGB)
        private val mg = img.createGraphics().apply { setRenderingHint(RenderingHints.KEY_FRACTIONALMETRICS, RenderingHints.VALUE_FRACTIONALMETRICS_ON) }
        fun measure(p: Paint, s: String): Float { mg.font = p.font(); return mg.fontMetrics.getStringBounds(s, mg).width.toFloat() }
    }
    init {
        g.setRenderingHint(RenderingHints.KEY_ANTIALIASING, RenderingHints.VALUE_ANTIALIAS_ON)
        g.setRenderingHint(RenderingHints.KEY_TEXT_ANTIALIASING, RenderingHints.VALUE_TEXT_ANTIALIAS_ON)
        g.setRenderingHint(RenderingHints.KEY_FRACTIONALMETRICS, RenderingHints.VALUE_FRACTIONALMETRICS_ON)
    }
    private fun col(c: Int) = java.awt.Color(c, true)
    private fun apply(p: Paint) {
        val sh = p.shader
        if (sh is LinearGradient) g.paint = java.awt.GradientPaint(sh.x0, sh.y0, col(sh.c0), sh.x1, sh.y1, col(sh.c1))
        else g.color = col(p.color)
        g.stroke = BasicStroke(maxOf(p.strokeWidth, 1f))
    }
    private fun shape(s: java.awt.Shape, p: Paint) { apply(p); if (p.style == Paint.Style.STROKE) g.draw(s) else g.fill(s) }
    fun drawColor(c: Int) { g.color = col(c); g.fillRect(0, 0, 100000, 100000) }
    fun drawRect(r: RectF, p: Paint) = shape(Rectangle2D.Float(r.left, r.top, r.width(), r.height()), p)
    fun drawRect(l: Float, t: Float, r: Float, b: Float, p: Paint) = shape(Rectangle2D.Float(l, t, r - l, b - t), p)
    fun drawRoundRect(r: RectF, rx: Float, ry: Float, p: Paint) = shape(RoundRectangle2D.Float(r.left, r.top, r.width(), r.height(), rx * 2, ry * 2), p)
    fun drawCircle(cx: Float, cy: Float, r: Float, p: Paint) = shape(Ellipse2D.Float(cx - r, cy - r, r * 2, r * 2), p)
    fun drawOval(r: RectF, p: Paint) = shape(Ellipse2D.Float(r.left, r.top, r.width(), r.height()), p)
    fun drawPath(path: Path, p: Paint) = shape(path.p, p)
    fun drawLine(x0: Float, y0: Float, x1: Float, y1: Float, p: Paint) { apply(p); g.draw(java.awt.geom.Line2D.Float(x0, y0, x1, y1)) }
    fun drawText(s: String, x: Float, y: Float, p: Paint) {
        apply(p); g.font = p.font()
        val w = measure(p, s)
        val dx = when (p.textAlign) { Paint.Align.CENTER -> -w / 2; Paint.Align.RIGHT -> -w; else -> 0f }
        g.drawString(s, x + dx, y)
    }
    fun save(): Int { stack.add(g.transform); clips.add(g.clip); return stack.size }
    fun restore() { g.transform = stack.removeAt(stack.size - 1); g.clip = clips.removeAt(clips.size - 1) }
    private val stack = ArrayList<java.awt.geom.AffineTransform>()
    private val clips = ArrayList<java.awt.Shape?>()
    fun clipRect(r: RectF) { g.clip(Rectangle2D.Float(r.left, r.top, r.width(), r.height())) }
    fun clipPath(p: Path) { g.clip(p.p) }
    fun rotate(deg: Float, px: Float, py: Float) { g.rotate(Math.toRadians(deg.toDouble()), px.toDouble(), py.toDouble()) }
    fun translate(dx: Float, dy: Float) { g.translate(dx.toDouble(), dy.toDouble()) }
    fun scale(sx: Float, sy: Float) { g.scale(sx.toDouble(), sy.toDouble()) }
}
