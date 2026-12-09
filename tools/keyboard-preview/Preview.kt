// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
package uk.kilobyteduo
import java.awt.image.BufferedImage
import java.io.File
import javax.imageio.ImageIO

fun render(l: KeyboardLayout, w: Int, out: File, density: Float = 2.6f) {
    val v = KeyboardView(android.content.Context(density), l) { _, _ -> }
    v.measure(w, 0)
    val h = v.measuredHeight
    v.layoutTo(w, h)
    val img = BufferedImage(w, h, BufferedImage.TYPE_INT_ARGB)
    val g = img.createGraphics()
    v.onDraw(android.graphics.Canvas(g))
    g.dispose()
    ImageIO.write(img, "png", out)
}

fun main(args: Array<String>) {
    val w = args.getOrNull(0)?.toInt() ?: 1240
    val dir = File(args.getOrNull(1) ?: "/tmp/kbprev/out").apply { mkdirs() }
    val seen = HashSet<KeyboardLayout>()
    for (p in Machines.all) {
        for (m in p.models) {
            for ((kind, l) in listOf("compact" to p.layoutFor(m.id), "full" to p.classicLayoutFor(m.id))) {
                if (l == null) continue
                val name = "${p.family}_${m.id}_$kind"
                println("$name\t${m.name}\t[${l.theme.brand}${l.theme.brandAccent}]" + if (l in seen) "\t(same)" else "")
                if (l in seen) continue
                seen += l
                render(l, w, File(dir, "$name.png"))
                println("    aligned=${l.aligned} rows=" + l.rows.joinToString(" ") { r -> "%.2f".format(r.sumOf { it.weight.toDouble() }) })
            }
        }
    }
}
