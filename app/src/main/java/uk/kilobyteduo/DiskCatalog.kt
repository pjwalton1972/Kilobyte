// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
package uk.kilobyteduo

/**
 * Reads the directory of a disk image and works out what to type to load each
 * program on it, for the machines whose disks hold a filing system the BASIC
 * loads from: Commodore 1541/1571, Acorn DFS (BBC, Electron, Atom), Apple DOS 3.3
 * and ProDOS, AMSDOS and +3DOS, MSX-DOS (FAT), DragonDOS, Color Computer
 * RS-DOS, TI-99 and Atari DOS 2.
 */
object DiskCatalog {
    /** One file: its name as the computer shows it, what kind it is, and what loads and runs it (null: nothing typed). */
    class Entry(val name: String, val kind: String, val command: String?)

    class Catalog(val title: String, val entries: List<Entry>)

    fun read(family: String, model: Int, data: ByteArray): Catalog? = try {
        when (family) {
            "c64", "c128", "vic20", "plus4", "pet" -> cbm(data, family, model)
            "bbc", "electron" -> dfs(data, atom = false)
            "atom" -> dfs(data, atom = true)
            "acornsys" -> dfs(data, atom = false, system = true)
            "apple2" -> apple(data)
            "cpc" -> cpm(data, plus3 = false)
            "spectrum" -> cpm(data, plus3 = true)
            "msx" -> fat(data)
            "dragon" -> dragonDos(data)
            "coco" -> rsDos(data)
            "ti99" -> ti99(data)
            "atari800" -> atariDos(data)
            else -> null
        }
    } catch (_: Exception) {
        null
    }

    private fun u8(d: ByteArray, o: Int) = d[o].toInt() and 0xFF
    private fun le16(d: ByteArray, o: Int) = u8(d, o) or (u8(d, o + 1) shl 8)
    private fun be16(d: ByteArray, o: Int) = (u8(d, o) shl 8) or u8(d, o + 1)
    private fun ascii(d: ByteArray, o: Int, n: Int, mask: Int = 0x7F) =
        String(CharArray(n) { i -> (u8(d, o + i) and mask).toChar() }).trimEnd(' ', '\u0000')
    /** Only names the keyboard can type go into commands. */
    private fun typable(s: String) = s.isNotEmpty() && s.all { it.code in 32..126 }

    // ------------------------------------------------------------ Commodore

    private val SPT = IntArray(41) { t -> if (t <= 17) 21 else if (t <= 24) 19 else if (t <= 30) 18 else 17 }
    private fun d64Off(t: Int, s: Int): Int { var o = 0; for (x in 1 until t) o += SPT[x]; return (o + s) * 256 }

    private fun cbm(d: ByteArray, family: String, model: Int): Catalog? {
        if (d.size < 174848) return null
        val bam = d64Off(18, 0)
        val title = petscii(d, bam + 0x90, 16)
        val out = ArrayList<Entry>()
        val basic4 = family == "pet" && model >= 4000
        var t = 18; var s = 1; var guard = 0
        while (t != 0 && guard++ < 40) {
            val o = d64Off(t, s)
            if (o + 256 > d.size) break
            for (i in 0 until 8) {
                val e = o + i * 32
                val type = u8(d, e + 2)
                if ((type and 0x80) == 0 || (type and 7) == 0) continue
                val name = petscii(d, e + 5, 16)
                val kind = when (type and 7) { 1 -> "SEQ"; 2 -> "PRG"; 3 -> "USR"; 4 -> "REL"; else -> "?" }
                val cmd = if ((type and 7) == 2 && typable(name)) when {
                    basic4 -> "DLOAD\"$name\"\nRUN\n"
                    family == "pet" -> "LOAD\"$name\",8\nRUN\n"
                    else -> "LOAD\"$name\",8,1\nRUN\n"
                } else null
                out += Entry(name, kind, cmd)
            }
            t = u8(d, o); s = u8(d, o + 1)
        }
        if (out.any { it.kind == "PRG" } && family != "pet")
            out.add(0, Entry("(the first program)", "PRG", "LOAD\"*\",8,1\nRUN\n"))
        return Catalog(title, out)
    }

    private fun petscii(d: ByteArray, o: Int, n: Int): String {
        val sb = StringBuilder()
        for (i in 0 until n) {
            val c = u8(d, o + i)
            if (c == 0xA0) break
            sb.append(when (c) { in 0x41..0x5A -> c.toChar(); in 0xC1..0xDA -> (c - 0x80).toChar(); in 0x20..0x3F -> c.toChar(); else -> '?' })
        }
        return sb.toString()
    }

    // ------------------------------------------------------------ Acorn DFS

    private fun dfs(d: ByteArray, atom: Boolean, system: Boolean = false): Catalog? {
        if (d.size < 512) return null
        val n = u8(d, 0x105) / 8
        if (u8(d, 0x105) % 8 != 0 || n > 31) return null
        val title = ascii(d, 0, 8) + ascii(d, 0x100, 4)
        val out = ArrayList<Entry>()
        for (i in 0 until n) {
            val o = 8 + i * 8
            val name = ascii(d, o, 7)
            val dir = (u8(d, o + 7) and 0x7F).toChar()
            val m = 0x108 + i * 8
            val mixed = u8(d, m + 6)
            val load = le16(d, m) or (((mixed shr 2) and 3) shl 16)
            val exec = le16(d, m + 2) or (((mixed shr 6) and 3) shl 16)
            val full = if (dir == '$' || (system && dir == ' ')) name else "$dir.$name"
            // the Acorn System's DOS runs a file by its name; BASIC's programs load at &3000
            val cmd = if (!typable(full)) null else if (system) {
                if (exec == 0xC2B2 && load < 0xC000) "GO C2B2\nLOAD \"$full\"\nRUN\n" else "$full\n"
            } else if (atom) {
                if (exec == 0xC2B2) "LOAD\"$full\"\nRUN\n" else "*RUN\"$full\"\n"
            } else {
                val e16 = exec and 0xFFFF
                if (e16 == 0x8023 || e16 == 0x801F || e16 == 0x8000) "CHAIN\"$full\"\n"
                else if (name.equals("!BOOT", ignoreCase = true)) "*EXEC $full\n"
                else if (e16 == 0xFFFF) "*TYPE $full\n" else "*RUN $full\n"
            }
            val kind = if (!atom && (exec and 0xFFFF) in 0x8000..0x80FF) "BASIC" else if ((atom || (system && load < 0xC000)) && exec == 0xC2B2) "BASIC" else "%X/%X".format(load and 0xFFFF, exec and 0xFFFF)
            out += Entry(full, kind, cmd)
        }
        return Catalog(title.trim(), out)
    }

    // ------------------------------------------------------------ Apple DOS 3.3 / ProDOS

    private val PRODOS_SECTORS = intArrayOf(0, 14, 13, 12, 11, 10, 9, 8, 7, 6, 5, 4, 3, 2, 1, 15)

    private fun apple(d: ByteArray): Catalog? {
        if (d.size >= 143360) {
            val vtoc = 17 * 16 * 256
            if (u8(d, vtoc + 3) == 3 && u8(d, vtoc + 1) == 17) return dos33(d)
        }
        // ProDOS, in ProDOS order (.po) or, for a 140K disk, DOS order (.dsk)
        fun blockPo(b: Int) = d.copyOfRange(b * 512, b * 512 + 512)
        fun blockDo(b: Int): ByteArray {
            val t = b / 8; val k = b % 8
            val s1 = PRODOS_SECTORS[k * 2]; val s2 = PRODOS_SECTORS[k * 2 + 1]
            return d.copyOfRange((t * 16 + s1) * 256, (t * 16 + s1) * 256 + 256) + d.copyOfRange((t * 16 + s2) * 256, (t * 16 + s2) * 256 + 256)
        }
        for (reader in listOf(::blockPo, ::blockDo)) {
            val b2 = reader(2)
            if ((u8(b2, 4) shr 4) == 0xF && u8(b2, 0x23) == 0x27) return prodos(reader)
        }
        return null
    }

    private fun dos33(d: ByteArray): Catalog {
        val vtoc = 17 * 16 * 256
        var t = u8(d, vtoc + 1); var s = u8(d, vtoc + 2); var guard = 0
        val out = ArrayList<Entry>()
        while (t != 0 && guard++ < 40) {
            val o = (t * 16 + s) * 256
            for (i in 0 until 7) {
                val e = o + 0x0B + i * 35
                val ft = u8(d, e)
                if (ft == 0 || ft == 0xFF) continue
                val name = ascii(d, e + 3, 30)
                val type = u8(d, e + 2) and 0x7F
                val (kind, cmd) = when (type) {
                    0 -> "TEXT" to null
                    1 -> "INTEGER" to "RUN $name\n"
                    2 -> "APPLESOFT" to "RUN $name\n"
                    4 -> "BINARY" to "BRUN $name\n"
                    else -> "?" to null
                }
                out += Entry(name, kind, if (typable(name)) cmd else null)
            }
            t = u8(d, o + 1); s = u8(d, o + 2)
        }
        return Catalog("DOS 3.3", out)
    }

    private fun prodos(block: (Int) -> ByteArray): Catalog {
        val out = ArrayList<Entry>()
        var b = 2; var first = true; var title = ""; var guard = 0
        while (b != 0 && guard++ < 64) {
            val blk = block(b)
            for (i in 0 until 13) {
                val e = 4 + i * 0x27
                val st = u8(blk, e)
                if (st == 0) continue
                val name = String(CharArray(st and 15) { j -> u8(blk, e + 1 + j).toChar() })
                if (first && i == 0) { title = "/$name"; continue }
                if ((st shr 4) == 0xD) { out += Entry("$name/", "DIR", null); continue }
                val (kind, cmd) = when (u8(blk, e + 0x10)) {
                    0xFC -> "BASIC" to "RUN $name\n"
                    0x06 -> "BINARY" to "BRUN $name\n"
                    0xFF -> "SYSTEM" to "-$name\n"
                    0x04 -> "TEXT" to null
                    else -> "%02X".format(u8(blk, e + 0x10)) to null
                }
                out += Entry(name, kind, cmd)
            }
            first = false
            b = le16(blk, 2)
        }
        return Catalog(title, out)
    }

    // ------------------------------------------------------------ CPC / +3 (CP/M directory in a .DSK)

    private class Dsk(val d: ByteArray) {
        val sectors = HashMap<Long, ByteArray>()     // (track * 2 + side) << 8 | id
        init {
            val ext = String(d, 0, 8, Charsets.ISO_8859_1) == "EXTENDED"
            val tracks = u8(d, 0x30); val sides = u8(d, 0x31)
            var off = 0x100
            for (i in 0 until tracks * sides) {
                val size = if (ext) u8(d, 0x34 + i) * 256 else le16(d, 0x32)
                if (size == 0) continue
                if (off + 0x100 > d.size || String(d, off, 5, Charsets.ISO_8859_1) != "Track") { off += size; continue }
                val track = u8(d, off + 0x10); val side = u8(d, off + 0x11)
                val n = u8(d, off + 0x15)
                var so = off + 0x100
                for (k in 0 until n) {
                    val info = off + 0x18 + k * 8
                    val id = u8(d, info + 2)
                    val len = if (ext) le16(d, info + 6) else 128 shl u8(d, info + 3)
                    if (so + len <= d.size) sectors[((track * 2 + side).toLong() shl 8) or id.toLong()] = d.copyOfRange(so, so + len)
                    so += len
                }
                off += size
            }
        }
        fun sector(track: Int, id: Int, side: Int = 0) = sectors[((track * 2 + side).toLong() shl 8) or id.toLong()]
    }

    private fun cpm(d: ByteArray, plus3: Boolean): Catalog? {
        if (d.size < 0x100) return null
        val head = String(d, 0, 8, Charsets.ISO_8859_1)
        if (head != "EXTENDED" && head != "MV - CPC") return null
        val dsk = Dsk(d)
        // The directory: data format (sectors C1-C4 on track 0), system/vendor (41-44 on track 2), +3 (1-4 on track 0).
        // (+3 disks keep a reserved track first, so their directory is on track 1.)
        val dir = listOf(Triple(0, 0xC1, "DATA"), Triple(2, 0x41, "SYSTEM"), Triple(1, 0x01, "+3"))
            .firstNotNullOfOrNull { (t, id, _) -> (0 until 4).map { dsk.sector(t, id + it) }.takeIf { l -> l.all { it != null } } } ?: return null
        val raw = dir.fold(ByteArray(0)) { a, b -> a + b!! }
        val names = LinkedHashMap<String, String>()
        for (e in 0 until raw.size / 32) {
            val o = e * 32
            val user = u8(raw, o)
            if (user > 15) continue
            if (u8(raw, o + 12) != 0) continue                 // only the first extent of each file
            val name = ascii(raw, o + 1, 8)
            val ext = ascii(raw, o + 9, 3)
            if (name.isEmpty()) continue
            names[if (ext.isEmpty()) name else "$name.$ext"] = ext
        }
        val out = names.map { (full, ext) ->
            val cmd = when {
                !typable(full) -> null
                plus3 -> "LOAD \"$full\"\n"
                else -> "RUN\"$full\n"
            }
            Entry(full, ext.ifEmpty { "file" }, cmd)
        }
        return Catalog(if (plus3) "+3DOS" else "AMSDOS", out)
    }

    // ------------------------------------------------------------ MSX (FAT12)

    private fun fat(d: ByteArray): Catalog? {
        if (d.size < 0x2000) return null
        val bps = le16(d, 11)
        if (bps != 512) return null
        val reserved = le16(d, 14); val fats = u8(d, 16); val rootEntries = le16(d, 17); val spf = le16(d, 22)
        val root = (reserved + fats * spf) * bps
        val out = ArrayList<Entry>()
        for (i in 0 until rootEntries) {
            val o = root + i * 32
            if (o + 32 > d.size) break
            val f = u8(d, o)
            if (f == 0) break
            if (f == 0xE5 || (u8(d, o + 11) and 0x18) != 0) continue
            val name = ascii(d, o, 8); val ext = ascii(d, o + 8, 3)
            val full = if (ext.isEmpty()) name else "$name.$ext"
            val cmd = when (ext.uppercase()) {
                "BAS", "ASC" -> "RUN\"$full\"\n"
                "BIN" -> "BLOAD\"$full\",R\n"
                else -> null
            }
            out += Entry(full, ext.ifEmpty { "file" }, if (typable(full)) cmd else null)
        }
        return Catalog(ascii(d, 3, 8), out)
    }

    // ------------------------------------------------------------ Dragon / CoCo

    /** A Dragon/CoCo disk without its VDK header, and its sides. */
    private fun dragonData(d: ByteArray): Pair<ByteArray, Int> {
        if (d.size > 12 && d[0] == 'd'.code.toByte() && d[1] == 'k'.code.toByte()) {
            val hdr = le16(d, 2)
            return Pair(d.copyOfRange(hdr, d.size), maxOf(1, u8(d, 9)))
        }
        val sides = if (d.size >= 368640) 2 else 1
        return Pair(d, sides)
    }

    private fun dragonDos(d0: ByteArray): Catalog? {
        val (d, sides) = dragonData(d0)
        val trackSize = 18 * 256 * sides
        val dirTrack = 20 * trackSize
        val out = ArrayList<Entry>()
        loop@ for (sec in 2 until 18) {
            val o = dirTrack + sec * 256
            if (o + 256 > d.size) break
            for (i in 0 until 10) {
                val e = o + i * 25
                val flag = u8(d, e)
                if ((flag and 0x08) != 0) break@loop                 // end of the directory
                if ((flag and 0x80) != 0 || (flag and 0x20) != 0) continue  // deleted, or a continuation
                val name = ascii(d, e + 1, 8); val ext = ascii(d, e + 9, 3)
                if (name.isEmpty()) continue
                val full = if (ext.isEmpty()) name else "$name.$ext"
                val cmd = when (ext) { "BAS" -> "RUN\"$full\"\n"; "BIN" -> "LOAD\"$full\"\nEXEC\n"; else -> null }
                out += Entry(full, ext.ifEmpty { "file" }, if (typable(full)) cmd else null)
            }
        }
        return Catalog("DragonDOS", out)
    }

    private fun rsDos(d0: ByteArray): Catalog? {
        val (d, _) = dragonData(d0)
        val dir = 17 * 18 * 256
        val out = ArrayList<Entry>()
        loop@ for (sec in 2 until 11) {
            val o = dir + sec * 256
            if (o + 256 > d.size) break
            for (i in 0 until 8) {
                val e = o + i * 32
                val first = u8(d, e)
                if (first == 0xFF) break@loop
                if (first == 0) continue
                val name = ascii(d, e, 8); val ext = ascii(d, e + 8, 3)
                val full = if (ext.isEmpty()) name else "$name.$ext"
                val (kind, cmd) = when (u8(d, e + 11)) {
                    0 -> "BASIC" to "RUN\"$full\"\n"
                    2 -> "ML" to "LOADM\"$full\":EXEC\n"
                    else -> "DATA" to null
                }
                out += Entry(full, kind, if (typable(full)) cmd else null)
            }
        }
        return Catalog("Disk BASIC", out)
    }

    // ------------------------------------------------------------ TI-99 (V9T9 sector dump)

    private fun ti99(d: ByteArray): Catalog? {
        if (d.size < 92160 / 2) return null
        val title = ascii(d, 0, 10)
        val out = ArrayList<Entry>()
        for (i in 0 until 127) {
            val fdr = be16(d, 256 + i * 2)
            if (fdr == 0) break
            val o = fdr * 256
            if (o + 256 > d.size) break
            val name = ascii(d, o, 10)
            val flags = u8(d, o + 12)
            val program = (flags and 1) != 0
            out += Entry(name, if (program) "PROGRAM" else "DATA", if (program && typable(name)) "OLD DSK1.$name\nRUN\n" else null)
        }
        return Catalog(title, out)
    }

    // ------------------------------------------------------------ Atari DOS 2

    private fun atariDos(d: ByteArray): Catalog? {
        if (d.size < 16 || le16(d, 0) != 0x0296) return null
        val secSize = le16(d, 4)
        fun sector(n: Int): Int = 16 + if (n <= 3) (n - 1) * 128 else 3 * 128 + (n - 4) * secSize
        val out = ArrayList<Entry>()
        loop@ for (s in 361..368) {
            val o = sector(s)
            for (i in 0 until 8) {
                val e = o + i * 16
                if (e + 16 > d.size) break@loop
                val f = u8(d, e)
                if (f == 0) break@loop
                if ((f and 0x80) != 0 || (f and 0x40) == 0) continue
                val name = ascii(d, e + 5, 8); val ext = ascii(d, e + 13, 3)
                val full = if (ext.isEmpty()) name else "$name.$ext"
                out += Entry(full, ext.ifEmpty { "file" }, if (ext == "BAS" && typable(full)) "RUN \"D:$full\"\n" else null)
            }
        }
        return Catalog("DOS 2", out)
    }
}
