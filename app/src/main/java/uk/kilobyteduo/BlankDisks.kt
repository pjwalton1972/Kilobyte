// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
package uk.kilobyteduo

/**
 * Blank disks for each computer: formatted ones where the computer can't
 * format a disk itself (or it's awkward), unformatted ones where its own
 * software formats them (the hint says how).
 */
object BlankDisks {
    class Kind(val label: String, val ext: String, val hint: String, val asset: String? = null, val make: (String) -> ByteArray)

    fun kindsFor(p: MachineProfile): List<Kind> = when (p) {
        C64Profile, C128Profile, Vic20Profile, Plus4Profile ->
            listOf(Kind("1541 disk (.D64, 170K)", "d64", "SAVE \"NAME\",8 writes to it") { d64(it) })
        SpectrumProfile -> listOf(Kind("+3 disk (.DSK, 180K)", "dsk", "Use it on the +3: SAVE \"NAME\"") { cpcDsk(0x01) })
        CpcProfile -> listOf(Kind("Data format disk (.DSK, 180K)", "dsk", "SAVE \"NAME\" writes to it") { cpcDsk(0xC1) })
        BbcProfile -> listOf(
            Kind("DFS 40 track (.SSD, 100K)", "ssd", "SAVE \"NAME\" writes to it") { dfs(40, it) },
            Kind("DFS 80 track (.SSD, 200K)", "ssd", "SAVE \"NAME\" writes to it") { dfs(80, it) },
        )
        AtomProfile -> listOf(Kind("Atom DOS disk (.DSK, 100K)", "dsk", "*SAVE writes to it") { dfs(40, it) })
        MsxProfile -> listOf(
            Kind("720K disk (.DSK)", "dsk", "SAVE \"NAME\" writes to it") { fat12(1440, 2, 112, 3, 9, 2, 0xF9, msx = true) },
            Kind("360K disk (.DSK)", "dsk", "SAVE \"NAME\" writes to it") { fat12(720, 2, 112, 2, 9, 1, 0xF8, msx = true) },
        )
        PcProfile -> listOf(
            Kind("1.44 MB (.IMG)", "img", "Formatted: ready to use") { fat12(2880, 1, 224, 9, 18, 2, 0xF0) },
            Kind("720K (.IMG)", "img", "Formatted: ready to use") { fat12(1440, 2, 112, 3, 9, 2, 0xF9) },
            Kind("360K (.IMG)", "img", "Formatted: ready to use") { fat12(720, 2, 112, 2, 9, 2, 0xFD) },
        )
        AtariStProfile -> listOf(
            Kind("Double sided (.ST, 720K)", "st", "Formatted: ready to use") { fat12(1440, 2, 112, 3, 9, 2, 0xF9) },
            Kind("Single sided (.ST, 360K)", "st", "Formatted: ready to use") { fat12(720, 2, 112, 2, 9, 1, 0xF8) },
        )
        AtariProfile -> listOf(Kind("DOS 2 disk (.ATR, 90K)", "atr", "Formatted for DOS 2: SAVE \"D:NAME\"") { atr() })
        Ti99Profile -> listOf(Kind("Single sided (.DSK, 90K)", "dsk", "Formatted: SAVE DSK1.NAME") { ti99(it) })
        Apple2Profile -> listOf(Kind("5.25\" disk (.DSK, 140K)", "dsk", "Unformatted: INIT HELLO in DOS 3.3 formats it") { ByteArray(143360) })
        Apple2gsProfile -> listOf(Kind("3.5\" disk (.PO, 800K)", "po", "Unformatted: the Finder offers to initialise it") { ByteArray(819200) })
        MacProfile -> listOf(
            Kind("800K disk", "dsk", "Unformatted: the Mac offers to initialise it") { ByteArray(819200) },
            Kind("400K disk", "dsk", "Unformatted: the Mac offers to initialise it") { ByteArray(409600) },
        )
        AmigaProfile -> listOf(Kind("880K disk (.ADF)", "adf", "Unformatted: Format it from the Workbench") { ByteArray(901120) })
        ArchimedesProfile -> listOf(Kind("800K disk (.ADF)", "adf", "Unformatted: format it with !Format") { ByteArray(819200) })
        Victor9kProfile -> listOf(Kind("Single sided (.IMG, 600K)", "img", "Unformatted: FORMAT B: (or A:) prepares it") { ByteArray(1224 * 512) })
        DragonProfile -> listOf(
            Kind("DragonDOS 40 track (.DSK, 180K)", "dsk", "Unformatted: DSKINIT formats it") { ByteArray(184320) },
            Kind("DragonDOS 40 track double sided (.DSK, 360K)", "dsk", "Unformatted: DSKINIT formats it") { ByteArray(368640) },
        )
        CocoProfile -> listOf(Kind("Disk BASIC 35 track (.DSK, 156K)", "dsk", "Unformatted: DSKINI0 formats it") { ByteArray(161280) })
        ElectronProfile -> listOf(
            Kind("ADFS 320K (.ADF)", "adf", "Formatted for ADFS: *ADFS, then SAVE \"NAME\"") { adfs(80, 1) },
            Kind("ADFS 640K (.ADL)", "adl", "Formatted for ADFS: *ADFS, then SAVE \"NAME\"") { adfs(80, 2) },
            Kind("DFS 80 track (.SSD, 200K)", "ssd", "Formatted for DFS: *DISC, then SAVE \"NAME\"") { dfs(80, it) },
        )
        Trs80Profile -> listOf(
            Kind("Model I single density (.DSK, JV1, 87K)", "dsk", "Unformatted: your DOS's FORMAT prepares it") { ByteArray(35 * 2560) },
            Kind("Model III double density (.DSK, JV3, 180K)", "dsk", "Unformatted: your DOS's FORMAT prepares it") { jv3(40, 18) },
        )
        // Sedoric lives on the disk itself, so a blank disk is an empty Sedoric system disk
        OricProfile -> listOf(Kind("Sedoric 4 disk (.DSK, 80 track double sided)", "dsk", "Boots Sedoric: SAVE \"NAME\" writes to it",
            asset = "disks/sedoric4.dsk") { ByteArray(0) })
        else -> emptyList()
    }

    // ---- Commodore 1541
    private val SPT = IntArray(36) { t -> if (t <= 17) 21 else if (t <= 24) 19 else if (t <= 30) 18 else 17 }
    private fun d64Off(t: Int, s: Int): Int { var o = 0; for (x in 1 until t) o += SPT[x]; return (o + s) * 256 }

    fun d64(name: String): ByteArray {
        val d = ByteArray(174848)
        val b = d64Off(18, 0)
        d[b] = 18; d[b + 1] = 1; d[b + 2] = 0x41
        for (t in 1..35) {
            val n = SPT[t]
            var free = n
            for (s in 0 until n) {
                if (t == 18 && s <= 1) { free--; continue }
                d[b + 4 * t + 1 + s / 8] = (d[b + 4 * t + 1 + s / 8].toInt() or (1 shl (s % 8))).toByte()
            }
            d[b + 4 * t] = free.toByte()
        }
        val n = cbm(name)
        for (i in 0 until 16) d[b + 0x90 + i] = if (i < n.size) n[i] else 0xA0.toByte()
        d[b + 0xA0] = 0xA0.toByte(); d[b + 0xA1] = 0xA0.toByte()
        d[b + 0xA2] = '0'.code.toByte(); d[b + 0xA3] = '1'.code.toByte(); d[b + 0xA4] = 0xA0.toByte()
        d[b + 0xA5] = '2'.code.toByte(); d[b + 0xA6] = 'A'.code.toByte()
        for (i in 0xA7..0xAA) d[b + i] = 0xA0.toByte()
        d[d64Off(18, 1) + 1] = 0xFF.toByte()
        return d
    }

    private fun cbm(name: String) = name.uppercase().take(16).toByteArray(Charsets.ISO_8859_1)

    // ---- Amstrad CPC / Spectrum +3: a CPCEMU .DSK, 40 tracks of nine 512-byte sectors, filled with E5
    fun cpcDsk(firstId: Int): ByteArray {
        val tracks = 40
        val trackSize = 256 + 9 * 512
        val d = ByteArray(256 + tracks * trackSize)
        "MV - CPCEMU Disk-File\r\nDisk-Info\r\n".toByteArray().copyInto(d, 0)
        "KilobyteDuo".toByteArray().copyInto(d, 0x22)
        d[0x30] = tracks.toByte(); d[0x31] = 1
        d[0x32] = (trackSize and 0xFF).toByte(); d[0x33] = (trackSize shr 8).toByte()
        for (t in 0 until tracks) {
            val o = 256 + t * trackSize
            "Track-Info\r\n".toByteArray().copyInto(d, o)
            d[o + 0x10] = t.toByte(); d[o + 0x11] = 0
            d[o + 0x14] = 2; d[o + 0x15] = 9; d[o + 0x16] = 0x4E; d[o + 0x17] = 0xE5.toByte()
            for (s in 0 until 9) {
                // the usual interleave: 1 6 2 7 3 8 4 9 5
                val id = firstId + intArrayOf(0, 5, 1, 6, 2, 7, 3, 8, 4)[s]
                val e = o + 0x18 + s * 8
                d[e] = t.toByte(); d[e + 1] = 0; d[e + 2] = id.toByte(); d[e + 3] = 2
            }
            d.fill(0xE5.toByte(), o + 256, o + trackSize)
        }
        return d
    }

    // ---- Acorn DFS (BBC .SSD, Atom DOS): an empty catalogue
    fun dfs(tracks: Int, name: String): ByteArray {
        val sectors = tracks * 10
        val d = ByteArray(sectors * 256)
        val t = name.uppercase().padEnd(12).take(12).toByteArray(Charsets.ISO_8859_1)
        t.copyInto(d, 0, 0, 8)
        t.copyInto(d, 256, 8, 12)
        d[256 + 6] = ((sectors shr 8) and 3).toByte()
        d[256 + 7] = (sectors and 0xFF).toByte()
        return d
    }

    // ---- Acorn ADFS (Electron Plus 3): free space map in sectors 0-1, an empty root at 2
    private fun adfsSum(b: ByteArray, o: Int): Int {
        var total = 255
        for (i in 254 downTo 0) {
            if (total > 255) total = (total + 1) and 255
            total += b[o + i].toInt() and 255
        }
        return total and 255
    }

    fun adfs(tracks: Int, sides: Int): ByteArray {
        val secs = tracks * sides * 16
        val d = ByteArray(secs * 256)
        adfsMap(secs).copyInto(d)
        return d
    }

    /** The first 7 sectors of an empty old-map ADFS disc of [secs] sectors: the free space map and "$". */
    fun adfsMap(secs: Int): ByteArray {
        val d = ByteArray(7 * 256)
        fun put3(o: Int, v: Int) { d[o] = (v and 255).toByte(); d[o + 1] = ((v shr 8) and 255).toByte(); d[o + 2] = ((v shr 16) and 255).toByte() }
        put3(0, 7)                                   // free space starts at sector 7
        put3(0xFC, secs)
        put3(256, secs - 7)                          // and runs to the end
        d[256 + 0xFB] = 0x42; d[256 + 0xFC] = 0x13; d[256 + 0xFE] = 3
        d[0xFF] = adfsSum(d, 0).toByte()
        d[256 + 0xFF] = adfsSum(d, 256).toByte()
        val r = 512
        d[r] = 1; "Hugo".toByteArray().copyInto(d, r + 1)
        ("$" + "\r".repeat(9)).toByteArray().copyInto(d, r + 0x4CC)
        put3(r + 0x4D6, 2)
        ("$" + "\r".repeat(18)).toByteArray().copyInto(d, r + 0x4D9)
        d[r + 0x4FA] = 1; "Hugo".toByteArray().copyInto(d, r + 0x4FB)
        return d
    }

    // ---- TRS-80 JV3: the sector table, then the sectors (double density, 256 bytes)
    fun jv3(tracks: Int, sectors: Int): ByteArray {
        val hdr = ByteArray(2901 * 3 + 1) { 0xFF.toByte() }
        var n = 0
        for (t in 0 until tracks) for (s in 1..sectors) {
            hdr[n * 3] = t.toByte(); hdr[n * 3 + 1] = s.toByte(); hdr[n * 3 + 2] = 0x80.toByte(); n++
        }
        return hdr + ByteArray(tracks * sectors * 256)
    }

    // ---- FAT12 (PC, MSX, Atari ST)
    fun fat12(totalSectors: Int, perCluster: Int, rootEntries: Int, fatSectors: Int, perTrack: Int, heads: Int, media: Int, msx: Boolean = false): ByteArray {
        val d = ByteArray(totalSectors * 512)
        val boot = byteArrayOf(0xEB.toByte(), 0x3C, 0x90.toByte()) + "KILOBYTE".toByteArray()
        boot.copyInto(d, 0)
        fun w16(o: Int, v: Int) { d[o] = (v and 0xFF).toByte(); d[o + 1] = (v shr 8).toByte() }
        w16(0x0B, 512); d[0x0D] = perCluster.toByte(); w16(0x0E, 1); d[0x10] = 2
        w16(0x11, rootEntries); w16(0x13, totalSectors); d[0x15] = media.toByte(); w16(0x16, fatSectors)
        w16(0x18, perTrack); w16(0x1A, heads)
        // a serial number for TOS, and the PC boot signature
        d[0x08] = 0x4B; d[0x09] = 0x44; d[0x0A] = 0x55
        d[0x1FE] = 0x55; d[0x1FF] = 0xAA.toByte()
        // booting from it: a PC gets INT 18h (no system)
        d[0x3E] = 0xCD.toByte(); d[0x3F] = 0x18; d[0x40] = 0xEB.toByte(); d[0x41] = 0xFE.toByte()
        if (msx) { d[0] = 0; d[1] = 0; d[2] = 0; d[0x3E] = 0; d[0x3F] = 0; d[0x40] = 0; d[0x41] = 0 }   // not bootable: Disk BASIC starts
        for (f in 0 until 2) {
            val o = (1 + f * fatSectors) * 512
            d[o] = media.toByte(); d[o + 1] = 0xFF.toByte(); d[o + 2] = 0xFF.toByte()
        }
        return d
    }

    // ---- Atari 800: an .ATR formatted for DOS 2.0S (720 sectors of 128 bytes)
    fun atr(): ByteArray {
        val d = ByteArray(16 + 720 * 128)
        d[0] = 0x96.toByte(); d[1] = 0x02
        val paragraphs = 720 * 128 / 16
        d[2] = (paragraphs and 0xFF).toByte(); d[3] = (paragraphs shr 8).toByte()
        d[4] = 0x80.toByte(); d[5] = 0
        fun sec(n: Int) = 16 + (n - 1) * 128
        val v = sec(360)
        d[v] = 2
        d[v + 1] = (707 and 0xFF).toByte(); d[v + 2] = (707 shr 8).toByte()
        d[v + 3] = (707 and 0xFF).toByte(); d[v + 4] = (707 shr 8).toByte()
        for (s in 0 until 720) {
            val free = s >= 4 && (s < 360 || s > 368)
            if (free) d[v + 10 + s / 8] = (d[v + 10 + s / 8].toInt() or (0x80 shr (s % 8))).toByte()
        }
        return d
    }

    // ---- TI-99: a V9T9 sector dump, single sided single density (360 sectors)
    fun ti99(name: String): ByteArray {
        val d = ByteArray(360 * 256)
        name.uppercase().padEnd(10).take(10).toByteArray(Charsets.ISO_8859_1).copyInto(d, 0)
        d[10] = 0x01; d[11] = 0x68                      // 360 sectors
        d[12] = 9
        "DSK".toByteArray().copyInto(d, 13)
        d[16] = ' '.code.toByte(); d[17] = 40; d[18] = 1; d[19] = 1
        d[0x38] = 0x03                                   // sectors 0 and 1 in use
        for (i in 0x38 + 45 until 0xEC) d[i] = 0xFF.toByte()
        return d
    }
}
