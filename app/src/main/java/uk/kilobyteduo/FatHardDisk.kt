// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
package uk.kilobyteduo

import java.io.File
import java.io.RandomAccessFile

/**
 * A new, empty hard disk image with a PC-style partition table and one FAT16
 * partition: EmuTOS (and PCs) use it as it is.
 */
object FatHardDisk {
    fun write(f: File, megabytes: Int) {
        val total = megabytes * 2048
        val start = if (total > 65536) 2048 else 63
        val psecs = total - start
        var spc = 4
        while (psecs / spc > 65524) spc *= 2
        val rootEntries = 512
        val rootSecs = rootEntries * 32 / 512
        var spf = 1
        while (true) {
            val clusters = (psecs - 1 - 2 * spf - rootSecs) / spc
            if (spf * 512 >= (clusters + 2) * 2) break
            spf++
        }
        val mbr = ByteArray(512)
        fun le16(b: ByteArray, o: Int, v: Int) { b[o] = v.toByte(); b[o + 1] = (v shr 8).toByte() }
        fun le32(b: ByteArray, o: Int, v: Int) { le16(b, o, v and 0xFFFF); le16(b, o + 2, v ushr 16) }
        mbr[446 + 1] = 1; mbr[446 + 2] = 1; mbr[446 + 4] = (if (psecs > 65535) 0x06 else 0x04).toByte()
        mbr[446 + 5] = 0xFE.toByte(); mbr[446 + 6] = 0xFF.toByte(); mbr[446 + 7] = 0xFF.toByte()
        le32(mbr, 446 + 8, start); le32(mbr, 446 + 12, psecs)
        mbr[510] = 0x55; mbr[511] = 0xAA.toByte()
        val bs = ByteArray(512)
        bs[0] = 0xEB.toByte(); bs[1] = 0x3C; bs[2] = 0x90.toByte()
        "KILOBYTE".toByteArray(Charsets.US_ASCII).copyInto(bs, 3)
        le16(bs, 11, 512); bs[13] = spc.toByte(); le16(bs, 14, 1); bs[16] = 2; le16(bs, 17, rootEntries)
        le16(bs, 19, if (psecs < 65536) psecs else 0); bs[21] = 0xF8.toByte(); le16(bs, 22, spf)
        le16(bs, 24, 32); le16(bs, 26, 64); le32(bs, 28, start); le32(bs, 32, if (psecs >= 65536) psecs else 0)
        bs[36] = 0x80.toByte(); bs[38] = 0x29; le32(bs, 39, 0x4B44554F)
        "NO NAME    FAT16   ".toByteArray(Charsets.US_ASCII).copyInto(bs, 43)
        bs[510] = 0x55; bs[511] = 0xAA.toByte()
        val fat = byteArrayOf(0xF8.toByte(), 0xFF.toByte(), 0xFF.toByte(), 0xFF.toByte())
        RandomAccessFile(f, "rw").use { raf ->
            raf.setLength(total.toLong() * 512)
            raf.seek(0); raf.write(mbr)
            raf.seek(start.toLong() * 512); raf.write(bs)
            for (i in 0 until 2) { raf.seek((start + 1 + i * spf).toLong() * 512); raf.write(fat) }
        }
    }
}
