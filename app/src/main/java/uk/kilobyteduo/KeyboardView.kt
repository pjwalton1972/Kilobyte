// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
package uk.kilobyteduo

import android.annotation.SuppressLint
import android.content.Context
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Paint
import android.graphics.RectF
import android.graphics.Typeface
import android.util.TypedValue
import android.view.HapticFeedbackConstants
import android.view.MotionEvent
import android.view.View
import kotlin.math.max
import kotlin.math.min

/**
 * Multi-touch on-screen keyboard drawn from a [KeyboardLayout].
 * Shift-type keys latch on tap (apply to the next key), lock on a second tap,
 * and unlock on a third. Latching both Spectrum shifts gives Extended mode.
 */
@SuppressLint("ViewConstructor")
class KeyboardView(
    context: Context,
    layout: KeyboardLayout,
    private val sink: (code: Int, down: Boolean) -> Unit,
) : View(context) {

    private class KeyRect(val def: KeyDef, val rect: RectF)
    private enum class Mod { OFF, LATCHED, LOCKED }

    var layout: KeyboardLayout = layout
        private set
    private val keys = ArrayList<KeyRect>()
    private val pointerKeys = HashMap<Int, KeyRect>()
    private val pressed = HashMap<KeyRect, Int>()
    private val modState = HashMap<Int, Mod>()

    private val density = resources.displayMetrics.density
    private val facePaint = Paint(Paint.ANTI_ALIAS_FLAG)
    private val sidePaint = Paint(Paint.ANTI_ALIAS_FLAG)
    private val brandPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        typeface = Typeface.create(Typeface.DEFAULT, Typeface.BOLD_ITALIC)
    }
    private val stripePaint = Paint(Paint.ANTI_ALIAS_FLAG)
    private val stripePath = android.graphics.Path()
    private val labelPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = Color.WHITE; textAlign = Paint.Align.CENTER; typeface = Typeface.DEFAULT_BOLD
    }
    private val keywordPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = 0xFFCFCFD8.toInt(); textAlign = Paint.Align.CENTER
    }
    private val symbolPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = 0xFFFF5A4E.toInt(); textAlign = Paint.Align.RIGHT; typeface = Typeface.DEFAULT_BOLD
    }

    /** The text on the keyboard's display (the Apricot MicroScreen): 2 lines of 40. */
    var lcdText = ""
        set(v) { if (v != field) { field = v; invalidate() } }
    private val lcdPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply { typeface = Typeface.MONOSPACE }

    private val panelPath = android.graphics.Path()

    /**
     * The MicroScreen: a grey panel with a slanted left edge holding the LCD and
     * the keys under it (as on the Apricot keyboard). The LCD spans exactly the
     * keys below it, its 40 columns spread evenly, so each key's label sits over it.
     */
    private fun drawLcd(canvas: Canvas) {
        val gap = keys.firstOrNull { it.def.code == KeyDef.LCD } ?: return
        val lr = gap.rect
        val below = keys.filter { !it.def.isGap && it.rect.top >= lr.bottom - 1f && it.rect.top < lr.bottom + unitH * 0.6f &&
            it.rect.centerX() > lr.left && it.rect.centerX() < lr.right }
        val left = below.minOfOrNull { it.rect.left } ?: lr.left
        val right = below.maxOfOrNull { it.rect.right } ?: lr.right
        val bottom = (below.maxOfOrNull { it.rect.bottom } ?: lr.bottom) + 2f * density
        val top = lr.top
        val slant = (bottom - top) * 0.4f
        val pl = max(0f, left - 6f * density)
        val pr = min(width.toFloat(), right + 6f * density)
        panelPath.reset()
        panelPath.moveTo(max(0f, pl - slant * 0.2f), top)
        panelPath.lineTo(pr, top)
        panelPath.lineTo(pr, bottom)
        panelPath.lineTo(max(0f, pl - slant), bottom)
        panelPath.close()
        lcdPaint.color = 0xFFB7BCBB.toInt()
        canvas.drawPath(panelPath, lcdPaint)
        // the window, as wide as the keys under it
        val r = RectF(left, lr.top + 3f * density, right, lr.bottom - 1f * density)
        lcdPaint.color = 0xFF5E6264.toInt()
        canvas.drawRoundRect(r, 3f * density, 3f * density, lcdPaint)
        r.inset(2.5f * density, 2.5f * density)
        lcdPaint.color = 0xFF9AA67A.toInt()
        canvas.drawRect(r, lcdPaint)
        // 40 cells a line; the glyphs fill each cell's height, narrowed to its width if need be
        val cellW = r.width() / 40f
        val lineH = r.height() / 2f
        lcdPaint.textScaleX = 1f
        lcdPaint.textSize = lineH * 0.86f
        val cw = lcdPaint.measureText("M")
        lcdPaint.textScaleX = min(1.15f, cellW * 0.94f / cw)
        lcdPaint.textAlign = Paint.Align.CENTER
        lcdPaint.color = 0xFF1C2214.toInt()
        val text = lcdText.padEnd(80)
        for (line in 0..1) {
            val y = r.top + lineH * line + lineH * 0.5f + lcdPaint.textSize * 0.36f
            for (i in 0 until 40) {
                val c = text[line * 40 + i]
                if (c != ' ') canvas.drawText(c.toString(), r.left + cellW * (i + 0.5f), y, lcdPaint)
            }
        }
        lcdPaint.textAlign = Paint.Align.LEFT
        lcdPaint.textScaleX = 1f
    }

    /** Indicator lights that are on (bit n = theme.leds[n]). */
    var ledState = 0
        set(v) { if (v != field) { field = v; invalidate() } }
    private val ledPaint = Paint(Paint.ANTI_ALIAS_FLAG)
    private val ledLabelPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply { textAlign = Paint.Align.CENTER }

    /** The machine's indicator lights, in the layout's LEDS gap. */
    private fun drawLeds(canvas: Canvas) {
        val t = layout.theme
        if (t.leds.isEmpty() || layout.rows.isEmpty()) return
        val gap = keys.firstOrNull { it.def.code == KeyDef.LEDS } ?: run { drawHeaderLeds(canvas); return }
        val r = gap.rect
        val n = t.leds.size
        val cellW = r.width() / n
        val dot = min(cellW, r.height()) * 0.09f
        ledLabelPaint.textSize = min(r.height() * 0.17f, cellW * 0.22f)
        ledLabelPaint.color = 0xFF8C8C8C.toInt()
        for (i in 0 until n) {
            val cx = r.left + cellW * (i + 0.5f)
            val lines = t.leds[i].split('\n')
            var ty = r.top + r.height() * 0.3f
            for (line in lines) { canvas.drawText(line, cx, ty, ledLabelPaint); ty += ledLabelPaint.textSize * 1.05f }
            val cy = r.top + r.height() * 0.72f
            val on = ledState and (1 shl i) != 0
            if (on) {
                ledPaint.color = 0x66FF2030
                canvas.drawCircle(cx, cy, dot * 2.2f, ledPaint)
            }
            ledPaint.color = if (on) 0xFFFF3040.toInt() else 0xFF3A1416.toInt()
            canvas.drawCircle(cx, cy, dot, ledPaint)
        }
    }

    private fun headerLedsWidth(): Float {
        val hp = headerPx.toFloat()
        ledLabelPaint.textSize = hp * 0.36f
        val dot = hp * 0.13f
        val labels = layout.theme.leds.map { it.replace('\n', ' ') }
        return labels.sumOf { (dot * 2 + 5f * density + ledLabelPaint.measureText(it)).toDouble() }.toFloat() + 14f * density * (labels.size - 1)
    }

    /** Lights in a line at the top right, just above the keys: "● caps lock" etc. */
    private fun drawHeaderLeds(canvas: Canvas) {
        val t = layout.theme
        val hp = headerPx.toFloat()
        if (hp <= 0f) return
        ledLabelPaint.textAlign = Paint.Align.LEFT
        ledLabelPaint.textSize = hp * 0.36f
        ledLabelPaint.color = 0xFF9A9A9A.toInt()
        val dot = hp * 0.13f
        val gap = 14f * density
        val labels = t.leds.map { it.replace('\n', ' ') }
        val widths = labels.map { dot * 2 + 5f * density + ledLabelPaint.measureText(it) }
        var x = width - 12f * density - widths.sum() - gap * (labels.size - 1)
        val cy = hp * 0.55f
        for ((i, label) in labels.withIndex()) {
            val on = ledState and (1 shl i) != 0
            if (on) {
                ledPaint.color = 0x66FF2030
                canvas.drawCircle(x + dot, cy, dot * 2f, ledPaint)
            }
            ledPaint.color = if (on) 0xFFFF3040.toInt() else 0xFF3A1416.toInt()
            canvas.drawCircle(x + dot, cy, dot, ledPaint)
            canvas.drawText(label, x + dot * 2 + 5f * density, cy + ledLabelPaint.textSize * 0.36f, ledLabelPaint)
            x += widths[i] + gap
        }
        ledLabelPaint.textAlign = Paint.Align.CENTER
    }

    /** Upper limit on the keyboard's height in pixels (set for single-screen overlays). */
    var maxHeightPx = Int.MAX_VALUE
        set(v) { field = v; requestLayout() }

    /** Space below the keys (case colour), so the keyboard sits a little higher. */
    var bottomGapPx = TypedValue.applyDimension(TypedValue.COMPLEX_UNIT_MM, 5f, resources.displayMetrics).toInt()
        set(v) { field = v; requestLayout() }

    private val headerPx: Int get() = if (layout.theme.brand.isNotEmpty()) (26 * density).toInt() else 0

    init {
        isHapticFeedbackEnabled = true
    }

    /** Height that gives keys roughly the shape of the real thing (a little wider than tall). */
    override fun onMeasure(widthMeasureSpec: Int, heightMeasureSpec: Int) {
        val w = MeasureSpec.getSize(widthMeasureSpec)
        val units = layout.rows.sumOf { rowFactor(it).toDouble() }.toFloat()
        val desired = (unitWidth(w.toFloat()) * KEY_ASPECT * units + edge * 2).toInt() + headerPx + bottomGapPx
        val h = resolveSize(minOf(desired, maxHeightPx), heightMeasureSpec)
        setMeasuredDimension(w, h)
    }

    companion object {
        private const val KEY_ASPECT = 0.92f   // key height / key width
    }

    /** A row holding a display (the Apricot's MicroScreen) is twice as tall as a row of keys. */
    private fun rowFactor(row: List<KeyDef>): Float {
        val i = layout.rows.indexOf(row)
        if (i >= 0 && i < layout.rowHeights.size) return layout.rowHeights[i]
        return if (row.any { it.code == KeyDef.LCD }) 2f else 1f
    }

    /** Margin round the keys. */
    private val edge: Float get() = 5f * density

    /** The widest row, in key widths: every row is laid on this one grid. */
    private fun gridUnits(): Float = layout.rows.maxOf { r -> r.sumOf { it.weight.toDouble() } }.toFloat()

    /** Width of a standard (weight 1) key. */
    private fun unitWidth(w: Float): Float = (w - edge * 2) / gridUnits()

    /** Switch to another keyboard (e.g. when the machine model changes). */
    fun setLayout(l: KeyboardLayout) {
        if (l === layout) return
        releaseAll()
        layout = l
        requestLayout()
        if (width > 0 && height > 0) onSizeChanged(width, height, width, height)
        invalidate()
    }

    // Sizes worked out for the current layout and size.
    private var unitW = 0f
    private var unitH = 0f
    private var keyGap = 0f
    private var charSize = 0f          // one-character legends
    private var wordSize = 0f          // words ("SHIFT", "RETURN"), the same on every key where they fit

    override fun onSizeChanged(w: Int, h: Int, oldw: Int, oldh: Int) {
        keys.clear()
        val rows = layout.rows
        val total = gridUnits()
        unitW = (w - edge * 2) / total
        unitH = (h - headerPx - bottomGapPx - edge * 2) / rows.sumOf { rowFactor(it).toDouble() }.toFloat()
        keyGap = (unitW * 0.08f).coerceIn(1.5f * density, 4f * density)
        var y = headerPx + edge
        for (row in rows) {
            val rowH = unitH * rowFactor(row)
            // Every row on the same grid. A row shorter than the widest makes up the
            // difference in its widest gap (so the blocks to its right line up), or
            // failing that its widest key (the space bar, RETURN...).
            val rowUnits = row.sumOf { it.weight.toDouble() }.toFloat()
            val extra = total - rowUnits
            val gaps = row.indices.filter { row[it].code == KeyDef.GAP }
            val pool = gaps.ifEmpty { row.indices.toList() }
            val stretch = if (extra > 0.01f) pool.last { i -> row[i].weight >= pool.maxOf { row[it].weight } } else -1
            // A row between two gaps (a lone space bar) stays in the middle.
            val centred = extra > 0.01f && row.size > 1 && row.first().code == KeyDef.GAP && row.last().code == KeyDef.GAP
            var x = edge
            for ((i, k) in row.withIndex()) {
                val add = when {
                    centred -> if (i == 0 || i == row.size - 1) extra / 2f else 0f
                    i == stretch -> extra
                    else -> 0f
                }
                val cw = unitW * (k.weight + add)
                keys += KeyRect(k, RectF(x + keyGap / 2f, y + keyGap / 2f, x + cw - keyGap / 2f, y + rowH - keyGap / 2f))
                x += cw
            }
            y += rowH
        }
        // A standard key's face, for the legend sizes.
        val face = faceOf(RectF(0f, 0f, unitW - keyGap, unitH - keyGap), false)
        charSize = min(face.height() * 0.62f, face.width() * 0.62f)
        // Keys with words along the bottom have less room: keep the main legends one size throughout.
        if (layout.allKeys.any { it.keyword.isNotEmpty() }) charSize = min(charSize, face.height() * 0.88f * 0.7f * 0.8f)
        symbolPaint.textSize = charSize * 0.5f
        keywordPaint.textSize = charSize * 0.42f
        // Words: the size most of them fit at (a few long ones are narrowed instead).
        val fits = keys.filter { !it.def.isGap && isWordy(it.def.label) }.map { kr ->
            val f = faceOf(kr.rect, false)
            val lines = kr.def.label.split('\n')
            wordPaint.textSize = 100f
            val widest = lines.maxOf { wordPaint.measureText(it) }
            min(100f * f.width() * 0.86f / widest, f.height() * 0.8f / (lines.size + 0.3f))
        }.sorted()
        wordSize = if (fits.isEmpty()) charSize * 0.5f
            else min(charSize * 0.62f, fits[fits.size / 3].coerceAtLeast(charSize * 0.34f))
        claimEdges()
    }

    private fun isWordy(label: String) = label.contains('\n') || label.codePointCount(0, label.length) > 3

    /** The top face of a keycap (raised above its skirt; pressed down into it). */
    private fun faceOf(r: RectF, down: Boolean): RectF {
        val side = min(2.5f * density, r.width() * 0.07f)
        val lip = min(4.5f * density, r.height() * 0.13f)
        val sink = if (down) lip * 0.6f else 0f
        return RectF(r.left + side, r.top + side * 0.5f + sink, r.right - side, r.bottom - lip + sink)
    }

    private val wordPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        textAlign = Paint.Align.CENTER; typeface = Typeface.create("sans-serif-condensed", Typeface.BOLD)
    }

    /** Draw [text] centred at [cx] on [baseline], no wider than [maxW] (narrowing the letters, then shrinking them). */
    private fun drawFitted(canvas: Canvas, text: String, cx: Float, baseline: Float, maxW: Float, paint: Paint) {
        val size = paint.textSize
        val w = paint.measureText(text)
        if (w > maxW && w > 0f) {
            val scale = maxW / w
            if (scale >= 0.78f) paint.textScaleX = scale
            else { paint.textScaleX = 0.78f; paint.textSize = size * scale / 0.78f }
        }
        canvas.drawText(text, cx, baseline, paint)
        paint.textScaleX = 1f
        paint.textSize = size
    }

    private fun luma(c: Int): Int = (((c shr 16) and 0xFF) * 3 + ((c shr 8) and 0xFF) * 6 + (c and 0xFF)) / 10

    private fun darker(c: Int, f: Float): Int {
        val r = ((c shr 16) and 0xFF) * f
        val g = ((c shr 8) and 0xFF) * f
        val b = (c and 0xFF) * f
        return (0xFF shl 24) or (r.toInt() shl 16) or (g.toInt() shl 8) or b.toInt()
    }

    private fun lighter(c: Int, amount: Int): Int {
        val r = minOf(255, ((c shr 16) and 0xFF) + amount)
        val g = minOf(255, ((c shr 8) and 0xFF) + amount)
        val b = minOf(255, (c and 0xFF) + amount)
        return (0xFF shl 24) or (r shl 16) or (g shl 8) or b
    }

    /** The machine's name plate and colour stripes along the top of the case. */
    private fun drawHeader(canvas: Canvas) {
        val t = layout.theme
        val hp = headerPx.toFloat()
        if (hp <= 0f) return
        brandPaint.textSize = hp * 0.58f
        // Leave room for the stripes, or for lights drawn up here.
        val reserved = if (t.leds.isNotEmpty() && keys.none { it.def.code == KeyDef.LEDS }) headerLedsWidth() + 24f * density
            else if (t.stripes.isNotEmpty()) t.stripes.size * 13f * density + hp * 0.6f + 28f * density else 12f * density
        val brandW = brandPaint.measureText(t.brand) + brandPaint.measureText(t.brandAccent)
        val room = width - 12f * density - reserved
        if (brandW > room && brandW > 0f) brandPaint.textSize *= room / brandW
        var x = 12f * density
        val base = hp * 0.72f
        brandPaint.color = t.brandColor
        canvas.drawText(t.brand, x, base, brandPaint)
        x += brandPaint.measureText(t.brand)
        if (t.brandAccent.isNotEmpty()) {
            brandPaint.color = t.brandAccentColor
            canvas.drawText(t.brandAccent, x, base, brandPaint)
        }
        // Slanted stripes at the right, like the Spectrum rainbow / CPC colour bars.
        val sw = 13f * density
        val slant = hp * 0.6f
        var sx = width - 14f * density - t.stripes.size * sw - slant
        val top = hp * 0.2f
        val bottom = hp * 0.85f
        for (c in t.stripes) {
            stripePaint.color = c
            stripePath.reset()
            stripePath.moveTo(sx + slant, top)
            stripePath.lineTo(sx + slant + sw, top)
            stripePath.lineTo(sx + sw, bottom)
            stripePath.lineTo(sx, bottom)
            stripePath.close()
            canvas.drawPath(stripePath, stripePaint)
            sx += sw
        }
    }

    override fun onDraw(canvas: Canvas) {
        val t = layout.theme
        canvas.drawColor(t.case)
        drawHeader(canvas)
        drawLeds(canvas)
        drawLcd(canvas)
        for (k in keys) {
            if (k.def.isGap) continue
            val st = modState[k.def.code] ?: Mod.OFF
            val down = pressed.containsKey(k) || (k.def.modifier && st != Mod.OFF)
            var face = when (k.def.style) {
                KeyDef.SPECIAL -> t.special
                KeyDef.FUNCTION -> t.function
                else -> t.key
            }
            val labelColor = when (k.def.style) {
                KeyDef.SPECIAL -> t.specialLabel
                KeyDef.FUNCTION -> t.functionLabel
                else -> t.label
            }
            if (k.def.modifier && st == Mod.LATCHED) face = 0xFF2C6CC4.toInt()
            if (k.def.modifier && st == Mod.LOCKED) face = 0xFFC0392B.toInt()
            if (pressed.containsKey(k)) face = lighter(face, 40)
            // Keycap: a darker skirt with the top face raised above it.
            val rr = k.rect
            val rad = min(6f * density, min(rr.width(), rr.height()) * 0.16f)
            // Dark keys show their sides as a lighter edge (they'd vanish into a dark case otherwise).
            sidePaint.color = if (luma(face) < 70) lighter(face, 24) else darker(face, 0.6f)
            canvas.drawRoundRect(rr, rad, rad, sidePaint)
            val top = faceOf(rr, down)
            facePaint.color = face
            canvas.drawRoundRect(top, rad * 0.75f, rad * 0.75f, facePaint)
            drawLegends(canvas, k.def, top, labelColor)
        }
    }

    /**
     * The printing on a key: the main legend in the middle; a shifted symbol above it
     * (or in the corner, Sinclair style); a keyword along the bottom. Everything is
     * sized to the key and kept inside it.
     */
    private fun drawLegends(canvas: Canvas, def: KeyDef, face: RectF, labelColor: Int) {
        val t = layout.theme
        val inner = RectF(face.left + face.width() * 0.06f, face.top + face.height() * 0.06f,
            face.right - face.width() * 0.06f, face.bottom - face.height() * 0.06f)
        val box = RectF(inner)
        val sym = def.symbol
        if (sym.isNotEmpty()) {
            symbolPaint.color = t.symbol
            val corner = t.cornerSymbols
            if (corner) {
                // Top right, with the main legend moved over to make room (as on the Spectrum).
                symbolPaint.textAlign = Paint.Align.RIGHT
                symbolPaint.textSize = min(charSize * 0.4f, inner.height() * 0.3f)
                val sw = symbolPaint.measureText(sym)
                if (sw > inner.width() * 0.5f) symbolPaint.textSize *= inner.width() * 0.5f / sw
                canvas.drawText(sym, inner.right, inner.top + symbolPaint.textSize * 0.85f, symbolPaint)
                if (!isWordy(def.label)) box.right -= min(symbolPaint.measureText(sym) * 0.9f, box.width() * 0.45f)
            } else {
                // Its own line above the main legend.
                val band = inner.height() * (if (t.cornerSymbols || def.keyword.isNotEmpty()) 0.3f else 0.4f)
                symbolPaint.textAlign = Paint.Align.CENTER
                symbolPaint.textSize = min(if (sym.length <= 2) charSize * 0.5f else wordSize * 0.9f, band * 0.92f)
                drawFitted(canvas, sym, inner.centerX(), inner.top + band * 0.5f + symbolPaint.textSize * 0.36f, inner.width(), symbolPaint)
                box.top += band
            }
        }
        if (def.keyword.isNotEmpty()) {
            val band = inner.height() * (if (sym.isNotEmpty() && !t.cornerSymbols) 0.25f else 0.3f)
            keywordPaint.color = if (def.keywordColor != 0) def.keywordColor else
                if (def.style == KeyDef.NORMAL) t.keyword else labelColor
            keywordPaint.textSize = min(wordSize * 0.8f, band * 0.95f)
            drawFitted(canvas, def.keyword, inner.centerX(), inner.bottom - band * 0.12f, inner.width() * 1.04f, keywordPaint)
            box.bottom -= band
        }
        if (def.label.isEmpty()) return
        var lines = def.label.split('\n')
        val wordy = isWordy(def.label)
        val p = if (wordy) wordPaint else labelPaint
        p.color = labelColor
        if (wordy) {
            p.textSize = min(wordSize, box.height() * 0.8f / (lines.size + 0.25f))
            // A long single line that won't fit: break it at a space if that reads better.
            if (lines.size == 1 && def.label.contains(' ') && p.measureText(def.label) > box.width()) {
                val i = def.label.indices.filter { def.label[it] == ' ' }.minBy { kotlin.math.abs(it - def.label.length / 2) }
                val two = listOf(def.label.substring(0, i), def.label.substring(i + 1))
                val size2 = min(wordSize, box.height() * 0.8f / 2.25f)
                p.textSize = size2
                if (two.maxOf { p.measureText(it) } <= box.width() * 1.1f) lines = two
                else p.textSize = min(wordSize, box.height() * 0.8f / 1.25f)
            }
        } else {
            p.textSize = min(charSize, box.height() * (if (box.top > inner.top) 1.0f else 0.8f))
            // Three letters (F10, ESC, DEL): a little smaller, and narrowed if need be.
            if (def.label.codePointCount(0, def.label.length) == 3) p.textSize *= 0.72f
        }
        val lineH = p.textSize * 1.08f
        val cap = p.textSize * 0.72f
        var base = box.centerY() - (lines.size - 1) * lineH / 2f + cap / 2f
        for (line in lines) {
            drawFitted(canvas, line, box.centerX(), base, box.width(), p)
            base += lineH
        }
    }

    /**
     * The key under a finger. A touch that lands in the gap between keys or the
     * margin at the keyboard's edge goes to the nearest key, within a short reach,
     * so the keys on the outside edges are as easy to hit as the rest.
     */
    private fun keyAt(x: Float, y: Float): KeyRect? {
        keys.firstOrNull { !it.def.isGap && it.rect.contains(x, y) }?.let { return it }
        val reach = edge + keyGap + 6f * density
        var best: KeyRect? = null
        var bestD = reach * reach
        for (k in keys) {
            if (k.def.isGap) continue
            val dx = when { x < k.rect.left -> k.rect.left - x; x > k.rect.right -> x - k.rect.right; else -> 0f }
            val dy = when { y < k.rect.top -> k.rect.top - y; y > k.rect.bottom -> y - k.rect.bottom; else -> 0f }
            val d = dx * dx + dy * dy
            if (d < bestD) { bestD = d; best = k }
        }
        return best
    }

    /**
     * With gesture navigation, a swipe in from either side of the screen means
     * Back, and Android holds on to touches near the edges to watch for one. The
     * keyboard asks for its edges back, so the keys there (RETURN, DELETE, SHIFT,
     * CTRL...) take the first touch. Android grants at most 200dp of each edge, so
     * on a tall keyboard it's the 200dp around the middle of the edge keys.
     */
    private fun claimEdges() {
        if (android.os.Build.VERSION.SDK_INT < 29 || keys.isEmpty()) return
        val strip = (32 * density).toInt()
        val most = 200 * density
        val out = ArrayList<android.graphics.Rect>()
        for (right in listOf(false, true)) {
            val side = keys.filter { !it.def.isGap && if (right) it.rect.right >= width - edge - keyGap * 2 else it.rect.left <= edge + keyGap * 2 }
            if (side.isEmpty()) continue
            var top = side.minOf { it.rect.top }
            var bottom = side.maxOf { it.rect.bottom }
            if (bottom - top > most) {
                val mid = side.map { it.rect.centerY() }.sorted()[side.size / 2]
                top = (mid - most / 2).coerceAtLeast(top)
                bottom = top + most
            }
            out += if (right) android.graphics.Rect(width - strip, top.toInt(), width, bottom.toInt())
                   else android.graphics.Rect(0, top.toInt(), strip, bottom.toInt())
        }
        systemGestureExclusionRects = out
    }

    @SuppressLint("ClickableViewAccessibility")
    override fun onTouchEvent(e: MotionEvent): Boolean {
        when (e.actionMasked) {
            MotionEvent.ACTION_DOWN, MotionEvent.ACTION_POINTER_DOWN -> {
                val i = e.actionIndex
                val k = keyAt(e.getX(i), e.getY(i)) ?: return true
                pointerKeys[e.getPointerId(i)] = k
                press(k)
            }
            MotionEvent.ACTION_MOVE -> {
                for (i in 0 until e.pointerCount) {
                    val id = e.getPointerId(i)
                    val old = pointerKeys[id] ?: continue
                    if (old.def.modifier) continue
                    val now = keyAt(e.getX(i), e.getY(i))
                    if (now != null && now != old && !now.def.modifier) {
                        release(old, slide = true)
                        pointerKeys[id] = now
                        press(now)
                    }
                }
            }
            MotionEvent.ACTION_UP, MotionEvent.ACTION_POINTER_UP -> {
                pointerKeys.remove(e.getPointerId(e.actionIndex))?.let { release(it, slide = false) }
            }
            MotionEvent.ACTION_CANCEL -> {
                for (k in pointerKeys.values) release(k, slide = true)
                pointerKeys.clear()
            }
        }
        return true
    }

    private fun press(k: KeyRect) {
        performHapticFeedback(HapticFeedbackConstants.KEYBOARD_TAP)
        if (k.def.modifier) {
            tapModifier(k.def.code)
        } else {
            val n = pressed[k] ?: 0
            pressed[k] = n + 1
            if (n == 0) {
                if (k.def.shift >= 0) sink(k.def.shift, true)
                sink(k.def.code, true)
            }
        }
        invalidate()
    }

    private fun release(k: KeyRect, slide: Boolean) {
        if (k.def.modifier) return
        val n = pressed[k] ?: return
        if (n <= 1) {
            pressed.remove(k)
            sink(k.def.code, false)
            if (k.def.shift >= 0) sink(k.def.shift, false)
            if (!slide) releaseLatched()
        } else pressed[k] = n - 1
        invalidate()
    }

    private fun tapModifier(code: Int) {
        when (modState[code] ?: Mod.OFF) {
            Mod.OFF -> {
                modState[code] = Mod.LATCHED
                sink(code, true)
                checkExtendedMode()
            }
            Mod.LATCHED -> modState[code] = Mod.LOCKED
            Mod.LOCKED -> {
                modState[code] = Mod.OFF
                sink(code, false)
            }
        }
    }

    /** Both shifts latched = a CAPS+SYMBOL press (Extended mode): release both shortly after. */
    private fun checkExtendedMode() {
        if (!layout.extendedMode) return
        val mods = layout.allKeys.filter { it.modifier }.map { it.code }
        if (mods.size >= 2 && mods.all { modState[it] == Mod.LATCHED }) {
            postDelayed({
                for (c in mods) if (modState[c] == Mod.LATCHED) { modState[c] = Mod.OFF; sink(c, false) }
                invalidate()
            }, 120)
        }
    }

    private fun releaseLatched() {
        for ((code, st) in modState.entries.toList()) {
            if (st == Mod.LATCHED) {
                modState[code] = Mod.OFF
                sink(code, false)
            }
        }
    }

    /** Release everything (e.g. when the app pauses). */
    fun releaseAll() {
        for (k in pressed.keys) {
            sink(k.def.code, false)
            if (k.def.shift >= 0) sink(k.def.shift, false)
        }
        pressed.clear()
        pointerKeys.clear()
        for ((code, st) in modState) if (st != Mod.OFF) sink(code, false)
        modState.clear()
        invalidate()
    }
}
