// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
package uk.kilobyteduo

import java.io.File
import java.io.RandomAccessFile

/**
 * A new Macintosh SCSI hard disk image: Apple's partition map, the SCSI
 * driver (from Apple HD SC Setup) and an empty HFS partition that the Mac
 * offers to initialise the first time it sees it.
 */
object MacHardDisk {
    private const val DRIVER_START = 64
    private const val DRIVER_BLOCKS = 32
    private const val VOLUME_START = DRIVER_START + DRIVER_BLOCKS
    private const val DRIVER_BYTES = 9392
    private const val DRIVER_CHECKSUM = 0xF624

    fun write(f: File, megabytes: Int, driver: ByteArray) {
        val blocks = megabytes * 2048
        val head = ByteArray(VOLUME_START * 512)
        fun put16(o: Int, v: Int) { head[o] = (v shr 8).toByte(); head[o + 1] = v.toByte() }
        fun put32(o: Int, v: Int) { put16(o, v ushr 16); put16(o + 2, v and 0xFFFF) }
        fun putStr(o: Int, s: String) { s.toByteArray(Charsets.US_ASCII).copyInto(head, o) }
        // Block 0: driver descriptor map
        put16(0, 0x4552); put16(2, 512); put32(4, blocks); put16(8, 1); put16(10, 1)
        put16(16, 1); put32(18, DRIVER_START); put16(22, (DRIVER_BYTES + 511) / 512); put16(24, 1)
        // Partition map entries (blocks 1-3)
        fun entry(i: Int, start: Int, count: Int, name: String, type: String, flags: Int) {
            val o = 512 * (1 + i)
            put16(o, 0x504D); put32(o + 4, 3); put32(o + 8, start); put32(o + 12, count)
            putStr(o + 16, name); putStr(o + 48, type); put32(o + 80, 0); put32(o + 84, count); put32(o + 88, flags)
        }
        entry(0, VOLUME_START, blocks - VOLUME_START, "MacOS", "Apple_HFS", 0x37)
        entry(1, 1, 63, "Apple", "Apple_partition_map", 0)
        entry(2, DRIVER_START, DRIVER_BLOCKS, "Macintosh", "Apple_Driver43", 0)
        val d = 512 * 3
        put32(d + 92, 0); put32(d + 96, DRIVER_BYTES); put32(d + 116, DRIVER_CHECKSUM); putStr(d + 120, "68000")
        put32(d + 136, 0x00010600); put32(d + 140, 0); put32(d + 144, 1); put32(d + 148, 0x00070000)
        driver.copyInto(head, DRIVER_START * 512, 0, minOf(driver.size, DRIVER_BLOCKS * 512))
        RandomAccessFile(f, "rw").use { raf ->
            raf.setLength(blocks.toLong() * 512)
            raf.seek(0)
            raf.write(head)
        }
    }
}
