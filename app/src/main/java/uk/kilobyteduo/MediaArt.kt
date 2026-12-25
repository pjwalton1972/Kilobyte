// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
package uk.kilobyteduo

import android.graphics.Bitmap
import android.graphics.Canvas
import android.graphics.LinearGradient
import android.graphics.Paint
import android.graphics.Path
import android.graphics.RectF
import android.graphics.Shader
import android.graphics.Typeface
import java.io.File
import java.util.zip.ZipFile

/**
 * Stand-in pictures for games without cover art: a cassette, a floppy disk or a
 * cartridge (whichever the game comes on) with the game's name on its label,
 * tinted for its computer.
 */
object MediaArt {
    enum class Kind { TAPE, DISK525, DISK35, CARTRIDGE, HARD_DISK }

    private val TAPE = setOf("tap", "tzx", "pzx", "csw", "szx", "rzx", "mdv", "mdr", "cdt", "uef", "cas", "p", "81", "p81", "t64", "sna", "z80", "cmd")
    private val CART = setOf("crt", "car", "rom", "a0", "ccc", "bin", "mx1", "mx2", "rpk")
    private val HARD = setOf("hdd", "vhd", "hdf")

    fun kindFor(file: File, p: MachineProfile): Kind {
        var ext = file.name.substringAfterLast('.', "").lowercase()
        if (ext == "zip") ext = try {
            ZipFile(file).use { z ->
                z.entries().asSequence().map { it.name.substringAfterLast('.', "").lowercase() }
                    .firstOrNull { it in p.fileTypes } ?: ""
            }
        } catch (e: Exception) { "" }
        return when {
            ext in TAPE -> Kind.TAPE
            ext in CART -> Kind.CARTRIDGE
            ext in HARD -> Kind.HARD_DISK
            ext == "dsk" && (p === CpcProfile || p === SpectrumProfile) -> Kind.DISK35
            ext == "st" || ext == "msa" -> Kind.DISK35
            p === LisaProfile && file.length() > 1_000_000 -> Kind.HARD_DISK
            p === MacProfile || p === AmigaProfile || p === LisaProfile -> Kind.DISK35
            ext == "dsk" && p === MsxProfile -> Kind.DISK35
            ext in setOf("atm") -> Kind.TAPE
            ext in setOf("img", "ima") && file.length() in 700_000..1_500_000 -> Kind.DISK35
            ext.isEmpty() -> defaultKind(p)
            else -> Kind.DISK525
        }
    }

    /** What a computer's games usually came on (for ZIPs of loose files). */
    private fun defaultKind(p: MachineProfile) = when (p) {
        PcProfile, Apple2Profile, BbcProfile, C64Profile, AtariProfile, PetProfile, RainbowProfile -> Kind.DISK525
        Ti99Profile -> Kind.CARTRIDGE
        CpcProfile, AtariStProfile, MacProfile, AmigaProfile, LisaProfile, Pc486Profile, PentiumProfile, IMacProfile -> Kind.DISK35
        else -> Kind.TAPE
    }

    /** The colour each computer's media are tinted with. */
    fun accent(p: MachineProfile): Int = when (p) {
        SpectrumProfile -> 0xFFD8332B.toInt()
        CpcProfile -> 0xFF2F7FC8.toInt()
        C64Profile -> 0xFF6C5EB5.toInt()
        Vic20Profile -> 0xFF8B6A3E.toInt()
        BbcProfile -> 0xFFC8282B.toInt()
        Apple2Profile -> 0xFF44A047.toInt()
        Zx81Profile -> 0xFF505055.toInt()
        AtariProfile -> 0xFFC86A1E.toInt()
        ElectronProfile -> 0xFF2E8B57.toInt()
        OricProfile -> 0xFFD8393B.toInt()
        DragonProfile -> 0xFFB52A22.toInt()
        CocoProfile -> 0xFF3A62B0.toInt()
        Trs80Profile -> 0xFFC9A86A.toInt()
        PcProfile -> 0xFF1F3C8C.toInt()
        AtariStProfile -> 0xFF4C5A6E.toInt()
        MacProfile -> 0xFF8A7F6A.toInt()
        LisaProfile -> 0xFF9C8F74.toInt()
        AmigaProfile -> 0xFF2E64C8.toInt()
        MsxProfile -> 0xFF3C3C46.toInt()
        Ti99Profile -> 0xFF2B2B2E.toInt()
        PetProfile -> 0xFF7A766C.toInt()
        RainbowProfile -> 0xFF1F3F8F.toInt()
        QlProfile -> 0xFFE0242C.toInt()
        else -> 0xFF607080.toInt()
    }

    /** "Elite (1984)(Acornsoft)[!]" -> "Elite" */
    fun cleanTitle(name: String): String {
        var t = name.substringBeforeLast('.')
        t = t.replace(Regex("[(\\[].*$"), "").replace('_', ' ').trim()
        return t.ifEmpty { name }
    }

    fun draw(kind: Kind, title: String, accent: Int): Bitmap {
        val w = 300; val h = 360
        val bmp = Bitmap.createBitmap(w, h, Bitmap.Config.ARGB_8888)
        val cv = Canvas(bmp)
        val p = Paint(Paint.ANTI_ALIAS_FLAG)
        when (kind) {
            Kind.TAPE -> tape(cv, p, w, h, title, accent)
            Kind.DISK525 -> disk525(cv, p, w, h, title, accent)
            Kind.DISK35 -> disk35(cv, p, w, h, title, accent)
            Kind.CARTRIDGE -> cartridge(cv, p, w, h, title, accent)
            Kind.HARD_DISK -> hardDisk(cv, p, w, h, title, accent)
        }
        return bmp
    }

    private fun darker(c: Int, f: Float): Int {
        val r = ((c shr 16) and 0xFF) * f; val g = ((c shr 8) and 0xFF) * f; val b = (c and 0xFF) * f
        return (0xFF shl 24) or (r.toInt().coerceIn(0, 255) shl 16) or (g.toInt().coerceIn(0, 255) shl 8) or b.toInt().coerceIn(0, 255)
    }

    private fun shadow(cv: Canvas, p: Paint, r: RectF, radius: Float) {
        p.shader = null
        p.color = 0x55000000
        cv.drawRoundRect(RectF(r.left + 6f, r.top + 8f, r.right + 6f, r.bottom + 8f), radius, radius, p)
    }

    /** The title in up to three lines, as large as fits the box. */
    private fun label(cv: Canvas, p: Paint, box: RectF, title: String, color: Int, maxSize: Float = 40f) {
        p.shader = null
        p.color = color
        p.typeface = Typeface.create(Typeface.DEFAULT, Typeface.BOLD)
        p.textAlign = Paint.Align.CENTER
        val words = title.split(' ').filter { it.isNotEmpty() }
        var size = maxSize
        var lines: List<String>
        while (true) {
            p.textSize = size
            lines = wrap(p, words, box.width())
            val fits = lines.size <= 3 && lines.all { p.measureText(it) <= box.width() } && lines.size * size * 1.15f <= box.height()
            if (fits || size <= 14f) break
            size -= 2f
        }
        if (lines.size > 3) lines = lines.take(3).let { it.dropLast(1) + (it.last().trimEnd() + "…") }
        val lh = size * 1.15f
        var y = box.centerY() - lh * lines.size / 2f + size * 0.85f
        for (l in lines) {
            var s = l
            while (s.length > 1 && p.measureText(s) > box.width()) s = s.dropLast(2) + "…"
            cv.drawText(s, box.centerX(), y, p)
            y += lh
        }
    }

    private fun wrap(p: Paint, words: List<String>, width: Float): List<String> {
        val out = ArrayList<String>()
        var cur = ""
        for (w in words) {
            val t = if (cur.isEmpty()) w else "$cur $w"
            if (p.measureText(t) <= width || cur.isEmpty()) cur = t else { out += cur; cur = w }
        }
        if (cur.isNotEmpty()) out += cur
        return out
    }

    private fun tape(cv: Canvas, p: Paint, w: Int, h: Int, title: String, accent: Int) {
        // A cassette on its side in the middle of the tile.
        val body = RectF(14f, 92f, w - 14f, 270f)
        shadow(cv, p, body, 14f)
        p.shader = LinearGradient(0f, body.top, 0f, body.bottom, 0xFF3A3A3F.toInt(), 0xFF1E1E22.toInt(), Shader.TileMode.CLAMP)
        cv.drawRoundRect(body, 14f, 14f, p)
        p.shader = null
        // Label with a coloured band
        val lab = RectF(body.left + 16f, body.top + 12f, body.right - 16f, body.bottom - 46f)
        p.color = 0xFFF2EEE4.toInt()
        cv.drawRoundRect(lab, 6f, 6f, p)
        p.color = accent
        cv.drawRect(lab.left, lab.bottom - 30f, lab.right, lab.bottom - 16f, p)
        // Window with the two reels
        val win = RectF(lab.centerX() - 62f, lab.bottom - 58f, lab.centerX() + 62f, lab.bottom - 24f)
        p.color = 0xFF2A2420.toInt()
        cv.drawRoundRect(win, 14f, 14f, p)
        p.color = 0xFFDDD6C8.toInt()
        for (cx in listOf(win.left + 22f, win.right - 22f)) {
            cv.drawCircle(cx, win.centerY(), 13f, p)
            p.color = 0xFF2A2420.toInt(); cv.drawCircle(cx, win.centerY(), 5f, p); p.color = 0xFFDDD6C8.toInt()
        }
        label(cv, p, RectF(lab.left + 10f, lab.top + 6f, lab.right - 10f, win.top - 4f), title, 0xFF1D1B19.toInt(), 34f)
        // The ramp along the bottom edge, with its screw holes
        val ramp = Path().apply {
            moveTo(body.left + 50f, body.bottom); lineTo(body.left + 66f, body.bottom - 30f)
            lineTo(body.right - 66f, body.bottom - 30f); lineTo(body.right - 50f, body.bottom); close()
        }
        p.color = 0xFF2C2C31.toInt()
        cv.drawPath(ramp, p)
        p.color = 0xFF111114.toInt()
        for (x in listOf(body.left + 90f, body.centerX() - 12f, body.centerX() + 12f, body.right - 90f)) cv.drawCircle(x, body.bottom - 14f, 5f, p)
    }

    private fun disk525(cv: Canvas, p: Paint, w: Int, h: Int, title: String, accent: Int) {
        val s = 272f
        val body = RectF((w - s) / 2, (h - s) / 2, (w + s) / 2, (h + s) / 2)
        shadow(cv, p, body, 4f)
        p.shader = LinearGradient(0f, body.top, 0f, body.bottom, 0xFF26262A.toInt(), 0xFF0F0F12.toInt(), Shader.TileMode.CLAMP)
        cv.drawRoundRect(body, 4f, 4f, p)
        p.shader = null
        // Write-protect notch and index hole
        p.color = 0xFF000000.toInt()
        // Label along the top
        val lab = RectF(body.left + 18f, body.top + 14f, body.right - 18f, body.top + 108f)
        p.color = 0xFFF4F1EA.toInt()
        cv.drawRect(lab, p)
        p.color = accent
        cv.drawRect(lab.left, lab.top, lab.right, lab.top + 12f, p)
        label(cv, p, RectF(lab.left + 8f, lab.top + 16f, lab.right - 8f, lab.bottom - 4f), title, 0xFF1D1B19.toInt(), 34f)
        // Hub hole with the disk showing through
        val cx = body.centerX(); val cy = body.top + 168f
        p.color = 0xFF5A4A36.toInt(); cv.drawCircle(cx, cy, 34f, p)
        p.color = 0xFF0A0A0C.toInt(); cv.drawCircle(cx, cy, 20f, p)
        p.color = 0xFF5A4A36.toInt(); cv.drawCircle(cx + 50f, cy + 4f, 5f, p)
        // Head slot
        p.color = 0xFF5A4A36.toInt()
        cv.drawRoundRect(RectF(cx - 11f, cy + 46f, cx + 11f, body.bottom - 10f), 11f, 11f, p)
        p.color = 0xFF0F0F12.toInt()
        cv.drawRect(body.right - 6f, body.top + 40f, body.right + 1f, body.top + 62f, p)
    }

    private fun disk35(cv: Canvas, p: Paint, w: Int, h: Int, title: String, accent: Int) {
        val s = 266f
        val body = RectF((w - s) / 2, (h - s) / 2, (w + s) / 2, (h + s) / 2)
        shadow(cv, p, body, 8f)
        val col = darker(accent, 0.75f)
        p.shader = LinearGradient(0f, body.top, 0f, body.bottom, accent, col, Shader.TileMode.CLAMP)
        val shape = Path().apply {
            addRoundRect(body, floatArrayOf(8f, 8f, 26f, 26f, 8f, 8f, 8f, 8f), Path.Direction.CW)
        }
        cv.drawPath(shape, p)
        p.shader = null
        // Metal shutter
        val sh = RectF(body.left + 62f, body.top, body.right - 50f, body.top + 92f)
        p.shader = LinearGradient(sh.left, 0f, sh.right, 0f, 0xFFD6D9DE.toInt(), 0xFF9EA3AA.toInt(), Shader.TileMode.CLAMP)
        cv.drawRect(sh, p)
        p.shader = null
        p.color = 0xFF55595F.toInt()
        cv.drawRect(RectF(sh.centerX() + 6f, sh.top + 14f, sh.centerX() + 34f, sh.bottom - 18f), p)
        // Label
        val lab = RectF(body.left + 26f, body.top + 116f, body.right - 26f, body.bottom - 6f)
        p.color = 0xFFF4F1EA.toInt()
        cv.drawRoundRect(lab, 4f, 4f, p)
        label(cv, p, RectF(lab.left + 10f, lab.top + 8f, lab.right - 10f, lab.bottom - 10f), title, 0xFF1D1B19.toInt(), 38f)
    }

    private fun cartridge(cv: Canvas, p: Paint, w: Int, h: Int, title: String, accent: Int) {
        val body = RectF(40f, 20f, w - 40f, h - 26f)
        shadow(cv, p, body, 12f)
        p.shader = LinearGradient(0f, body.top, 0f, body.bottom, 0xFF3C3C42.toInt(), 0xFF1F1F24.toInt(), Shader.TileMode.CLAMP)
        cv.drawRoundRect(body, 12f, 12f, p)
        p.shader = null
        // Grip ridges
        p.color = 0xFF2A2A2F.toInt()
        for (i in 0 until 5) cv.drawRect(body.left + 24f, body.top + 16f + i * 12f, body.right - 24f, body.top + 21f + i * 12f, p)
        // Label
        val lab = RectF(body.left + 18f, body.top + 86f, body.right - 18f, body.bottom - 46f)
        p.color = accent
        cv.drawRoundRect(lab, 6f, 6f, p)
        p.color = 0xFFF4F1EA.toInt()
        val inner = RectF(lab.left + 8f, lab.top + 26f, lab.right - 8f, lab.bottom - 8f)
        cv.drawRoundRect(inner, 4f, 4f, p)
        label(cv, p, RectF(inner.left + 8f, inner.top + 6f, inner.right - 8f, inner.bottom - 6f), title, 0xFF1D1B19.toInt(), 36f)
        // Edge connector
        p.color = 0xFF1A1A1E.toInt()
        cv.drawRect(body.left + 50f, body.bottom - 30f, body.right - 50f, body.bottom, p)
        p.color = 0xFFC9A24A.toInt()
        var x = body.left + 56f
        while (x < body.right - 60f) { cv.drawRect(x, body.bottom - 24f, x + 5f, body.bottom, p); x += 11f }
    }

    private fun hardDisk(cv: Canvas, p: Paint, w: Int, h: Int, title: String, accent: Int) {
        val body = RectF(20f, 70f, w - 20f, h - 70f)
        shadow(cv, p, body, 10f)
        p.shader = LinearGradient(0f, body.top, 0f, body.bottom, 0xFFB9BDC3.toInt(), 0xFF83888F.toInt(), Shader.TileMode.CLAMP)
        cv.drawRoundRect(body, 10f, 10f, p)
        p.shader = null
        p.color = 0xFF6B7077.toInt()
        for (pt in listOf(body.left + 14f to body.top + 14f, body.right - 14f to body.top + 14f,
                body.left + 14f to body.bottom - 14f, body.right - 14f to body.bottom - 14f)) cv.drawCircle(pt.first, pt.second, 5f, p)
        val lab = RectF(body.left + 30f, body.top + 26f, body.right - 30f, body.bottom - 26f)
        p.color = 0xFFF4F1EA.toInt()
        cv.drawRoundRect(lab, 4f, 4f, p)
        p.color = accent
        cv.drawRect(lab.left, lab.top, lab.right, lab.top + 14f, p)
        label(cv, p, RectF(lab.left + 10f, lab.top + 20f, lab.right - 10f, lab.bottom - 8f), title, 0xFF1D1B19.toInt(), 36f)
    }
}
