// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
package uk.kilobyteduo
import java.io.File
fun main(args: Array<String>) {
    val out = File(args[0]); out.mkdirs()
    val sb = StringBuilder()
    for (p in Machines.all) BlankDisks.kindsFor(p).forEachIndexed { i, k ->
        sb.append("kind ${p.family} $i ${k.label}|${k.ext}|${k.hint}|${k.asset ?: ""}\n")
        if (k.asset == null) File(out, "${p.family}_$i.bin").writeBytes(k.make("BLANK1"))
    }
    val fams = listOf("c64","pet","bbc","atom","apple2","cpc","spectrum","msx","dragon","coco","ti99","atari800")
    for (f in args.drop(1)) { val d = File(f).readBytes()
        for (fam in fams) for (model in listOf(0, 4032)) { val c = DiskCatalog.read(fam, model, d) ?: continue
            sb.append("cat ${File(f).name} $fam $model [${c.title}]\n")
            for (e in c.entries) sb.append("  ${e.name}|${e.kind}|${e.command ?: "-"}\n") } }
    File(out, "report.txt").writeText(sb.toString())
}
