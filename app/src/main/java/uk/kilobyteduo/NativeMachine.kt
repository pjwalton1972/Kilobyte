// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
package uk.kilobyteduo

/** Raw JNI entry points into the C++ emulation cores (see jni_bridge.cpp). */
object NativeMachine {
    init {
        System.loadLibrary("kilobyteduo")
    }

    const val SPECTRUM = 0
    const val CPC = 1
    const val C64 = 2
    const val VIC20 = 3
    const val BBC = 4
    const val APPLE2 = 5
    const val ZX81 = 6
    const val ATARI = 7
    const val ELECTRON = 8
    const val ORIC = 9
    const val DRAGON = 10
    const val COCO = 12
    const val PC = 13
    const val ATARIST = 14
    const val MAC = 15
    const val AMIGA = 16
    const val MSX = 17
    const val ATOM = 18
    const val PLUS4 = 19
    const val C128 = 20
    const val VICTOR9K = 21
    const val MAX80 = 22
    const val APRICOT = 23
    const val PLEXUS = 24
    const val ARCHIMEDES = 25
    const val APPLE2GS = 26
    const val LISA = 27
    const val TI99 = 28
    const val PET = 29
    const val RAINBOW = 30
    const val QL = 31
    const val PC486 = 32
    const val TRS80 = 11

    const val OPT_FAST_LOAD = 0
    const val OPT_AUTO_TAPE = 1
    const val OPT_MODEL = 2
    const val OPT_UI_MODE = 3
    const val OPT_DISK_LOADED = 4
    const val OPT_DISK_MODIFIED = 5
    const val OPT_JOY_PORT = 6
    const val OPT_TRUE_DRIVE = 7
    const val OPT_DRIVE_BUSY = 8
    const val OPT_VIDEO = 9
    const val OPT_LEDS = 10
    const val OPT_HD_MODIFIED = 11
    const val OPT_TAPE_MODIFIED = 12
    const val OPT_CPU_KHZ = 13
    const val OPT_BOOT_CD = 14
    const val OPT_RAM_MB = 15
    const val OPT_ECONET = 16
    const val OPT_ECONET_ROM = 17
    const val OPT_SECOND_DRIVE = 18      // Amiga: an external DF1: drive (seen from the next reset)

    const val JOY_RIGHT = 1
    const val JOY_LEFT = 2
    const val JOY_DOWN = 4
    const val JOY_UP = 8
    const val JOY_FIRE = 16

    @JvmStatic external fun nCreate(id: Int, rom: ByteArray): Long
    @JvmStatic external fun nDestroy(h: Long)
    @JvmStatic external fun nWidth(h: Long): Int
    @JvmStatic external fun nHeight(h: Long): Int
    @JvmStatic external fun nFrameRate(h: Long): Double
    @JvmStatic external fun nReset(h: Long)
    @JvmStatic external fun nRunFrame(h: Long, pixels: IntArray, audio: ShortArray): Int
    @JvmStatic external fun nSetKey(h: Long, key: Int, down: Boolean)
    @JvmStatic external fun nSetJoystick(h: Long, bits: Int)
    @JvmStatic external fun nSetMouse(h: Long, dx: Int, dy: Int, buttons: Int)
    @JvmStatic external fun nHasMouse(h: Long): Boolean
    @JvmStatic external fun nLoad(h: Long, data: ByteArray, ext: String, autoStart: Boolean): String?
    @JvmStatic external fun nTapePlay(h: Long, play: Boolean)
    @JvmStatic external fun nTapePlaying(h: Long): Boolean
    @JvmStatic external fun nTapeLoaded(h: Long): Boolean
    @JvmStatic external fun nTapeRewind(h: Long)
    @JvmStatic external fun nTapeEject(h: Long)
    @JvmStatic external fun nSaveState(h: Long): ByteArray
    @JvmStatic external fun nLoadState(h: Long, data: ByteArray): Boolean
    @JvmStatic external fun nSetOption(h: Long, id: Int, value: Int)
    @JvmStatic external fun nGetOption(h: Long, id: Int): Int
    @JvmStatic external fun nKeyboardDisplay(h: Long): String
    @JvmStatic external fun nPixelAspect(h: Long): Double
    @JvmStatic external fun nDisplayArea(h: Long): IntArray
    @JvmStatic external fun nDiskImage(h: Long): ByteArray
    @JvmStatic external fun nTapeImage(h: Long): ByteArray
    @JvmStatic external fun nTapeImageExt(h: Long): String
    @JvmStatic external fun nSerialExchange(h: Long, toMachine: ByteArray?, enabled: Boolean, carrier: Boolean): ByteArray
    @JvmStatic external fun nHasSerialPort(h: Long): Boolean
    @JvmStatic external fun nDiskEject(h: Long)
    // Drives B / DF1: and on (drive 0 is the one nLoad and nDiskImage use)
    @JvmStatic external fun nFloppyDrives(h: Long): Int
    @JvmStatic external fun nDriveLoad(h: Long, d: Int, data: ByteArray, ext: String): String?
    @JvmStatic external fun nDriveImage(h: Long, d: Int): ByteArray
    @JvmStatic external fun nDriveLoaded(h: Long, d: Int): Boolean
    @JvmStatic external fun nDriveModified(h: Long, d: Int): Boolean
    @JvmStatic external fun nDriveEject(h: Long, d: Int)
    @JvmStatic external fun nMax80BlankDisk(): ByteArray
    @JvmStatic external fun nPcTakeHardDisk(h: Long): ByteArray
    @JvmStatic external fun nPcRemoveHardDisk(h: Long)
    @JvmStatic external fun nAttachHardDiskFile(h: Long, path: String): Int
    /** A CD image (ISO, or a BIN/CUE's CUE sheet) in the drive: null when done, else why not. */
    @JvmStatic external fun nAttachCdFile(h: Long, path: String): String?
    @JvmStatic external fun nEjectCd(h: Long)
    /** A FreeDOS hard disk (or a blank one, freedos null) written straight to a file: 0 = done. */
    @JvmStatic external fun nPcMakeHardDiskFile(path: String, sizeMB: Int, freedos: ByteArray?, config: String?, autoexec: String?): Int
    @JvmStatic external fun nFlushHardDiskFile(h: Long, path: String): Int
    /** A new, formatted ADFS hard disc image written to path; 0 = done. */
    @JvmStatic external fun nEconetServe(path: String?)
    @JvmStatic external fun nEnetServer(roms: ByteArray?, wfs: ByteArray?, hd: String?, station: Int): Int
    @JvmStatic external fun nEnetConsole(on: Boolean)
    @JvmStatic external fun nEnetFlush()
    /** SJ Research's MDFS server box (rom null stops it): 0 = running, 1 = floppy unreadable, 2 = ROM too short, 3 = hard disc unreadable. */
    @JvmStatic external fun nMdfsServer(rom: ByteArray?, disc: String?, printer: String?, hd: String?, settings: String?, utility: Boolean): Int
    /** The MDFS box's serial port: send typed text, get back what it has sent (null if it isn't running). */
    @JvmStatic external fun nMdfsTerminal(typed: String?): String?
    @JvmStatic external fun nMdfsFlush()
    @JvmStatic external fun nEconetAun(port: Int, local: Int, fs: Int, hosts: String?): Boolean
    @JvmStatic external fun nArcMakeHardDisc(path: String, megabytes: Int, name: String): Int
    /** A new, empty ProDOS volume written to path, for the IIGS's SmartPort hard disk; 0 = done. */
    @JvmStatic external fun nGsMakeHardDisk(path: String, megabytes: Int, name: String): Int
    @JvmStatic external fun nLisaMakeHardDisk(path: String, blocks: Int): Int
    @JvmStatic external fun nPetMakeDisk(kind: Int, name: String): ByteArray
    /** A new Amiga hard file (one empty FFS partition) written to path; 0 = done. */
    @JvmStatic external fun nAmigaMakeHardDisk(path: String, megabytes: Int, name: String): Int
    @JvmStatic external fun nPcMakeHardDisk(sizeMB: Int, freedos: ByteArray?, names: Array<String>, datas: Array<ByteArray>, autoexec: String?): ByteArray?
}
