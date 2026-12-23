// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
package uk.kilobyteduo

import android.graphics.Bitmap
import android.media.AudioAttributes
import android.media.AudioFormat
import android.media.AudioTrack
import android.os.Process
import kotlin.math.max

/**
 * Owns one native machine and the thread that runs it. Frame pacing comes
 * from the audio stream: each frame's samples are written with a blocking
 * write, so the machine runs at exactly its real speed (50 Hz for the Spectrum).
 */
class Emulator(rom: ByteArray, machineId: Int) {
    private val lock = Any()
    private val pauseLock = Any()

    @Volatile var handle: Long = NativeMachine.nCreate(machineId, rom)
        private set
    @Volatile var width = NativeMachine.nWidth(handle)
        private set
    @Volatile var height = NativeMachine.nHeight(handle)
        private set
    /** Width of one framebuffer pixel relative to its height (CPC: 0.5). */
    @Volatile var pixelAspect = NativeMachine.nPixelAspect(handle).toFloat()
    /** The picture inside the border (x, y, width, height), updated every frame. */
    @Volatile var displayArea: IntArray = NativeMachine.nDisplayArea(handle)
        private set

    private var pixels = IntArray(width * height)
    private val audio = ShortArray(2048)

    // Three bitmaps in rotation: the screen draws the latest while the next
    // frame goes into one it isn't using. (Android uploads a bitmap to the GPU
    // after the view has drawn it, so rewriting the bitmap on screen tears it:
    // flicker and "interference" lines.)
    private var bitmaps = Array(3) { Bitmap.createBitmap(width, height, Bitmap.Config.ARGB_8888) }
    @Volatile private var front = 0

    /** Latest frame. Draw it while holding [bitmapLock]. */
    val bitmap: Bitmap get() = bitmaps[front]
    val bitmapLock = Any()

    /** A copy of the current picture with square pixels (for the browser's thumbnails). */
    fun snapshot(): Bitmap = synchronized(bitmapLock) {
        val w = (bitmap.width * pixelAspect).toInt().coerceAtLeast(1)
        Bitmap.createScaledBitmap(bitmap, w, bitmap.height, true)
    }

    /** Replace the running computer with another (e.g. Spectrum -> CPC). */
    fun switchMachine(machineId: Int, rom: ByteArray) = locked {
        NativeMachine.nDestroy(handle)
        handle = NativeMachine.nCreate(machineId, rom)
        width = NativeMachine.nWidth(handle)
        height = NativeMachine.nHeight(handle)
        pixelAspect = NativeMachine.nPixelAspect(handle).toFloat()
        displayArea = NativeMachine.nDisplayArea(handle)
        pixels = IntArray(width * height)
        synchronized(bitmapLock) {
            bitmaps = Array(3) { Bitmap.createBitmap(width, height, Bitmap.Config.ARGB_8888) }
            front = 0
        }
    }

    /**
     * Computers whose picture changes size with their video mode (the 486 and Pentium PCs)
     * say so after a frame: the next frame gets buffers of the new size.
     */
    private fun followSize() {
        val w = NativeMachine.nWidth(handle)
        val h = NativeMachine.nHeight(handle)
        pixelAspect = NativeMachine.nPixelAspect(handle).toFloat()
        if (w == width && h == height) return
        width = w
        height = h
        pixels = IntArray(w * h)
        previous = IntArray(0)
        synchronized(bitmapLock) {
            bitmaps = Array(3) { Bitmap.createBitmap(w, h, Bitmap.Config.ARGB_8888) }
            front = 0
        }
    }

    /** The WiFi modem on the serial port, when it's switched on. */
    @Volatile var modem: WifiModem? = null
    private var modemIn: ByteArray? = null
    val hasSerialPort: Boolean get() = locked { NativeMachine.nHasSerialPort(handle) }
    // The printer: pages printed so far (0: nothing), as a PDF or plain text (UTF-8)
    val hasPrinter: Boolean get() = locked { NativeMachine.nHasPrinter(handle) }
    val printerPages: Int get() = locked { NativeMachine.nPrinterPages(handle) }
    fun printerPdf(): ByteArray = locked { NativeMachine.nPrinterPdf(handle) }
    fun printerText(): String = locked { String(NativeMachine.nPrinterText(handle), Charsets.UTF_8) }
    fun printerClear() = locked { NativeMachine.nPrinterClear(handle) }

    /** Swap the serial port's bytes with the modem (call with [lock] held, after a frame). */
    private fun serialExchange() {
        val m = modem
        val out = NativeMachine.nSerialExchange(handle, modemIn, m != null, m?.carrier == true)
        modemIn = m?.exchange(out)
    }

    @Volatile var onFrame: (() -> Unit)? = null
    /** Run flat out while the tape is playing. */
    @Volatile var fastTape = true
    /** Held fast-forward button. */
    @Volatile var fastForward = false

    @Volatile private var paused = false
    @Volatile private var running = false
    private var thread: Thread? = null

    private inline fun <T> locked(block: () -> T): T = synchronized(lock) { block() }

    fun setKey(code: Int, down: Boolean) = locked { NativeMachine.nSetKey(handle, code, down) }

    /** Text being typed into the machine (runs at full speed until it's done). */
    @Volatile var typist: Typist? = null
        set(v) { locked { field?.cancel { c, d -> NativeMachine.nSetKey(handle, c, d) }; field = v } }

    private fun typeStep() {
        val t = typist ?: return
        t.step { c, d -> NativeMachine.nSetKey(handle, c, d) }
        if (t.done) typist = null
    }
    fun setJoystick(bits: Int) = locked { NativeMachine.nSetJoystick(handle, bits) }
    fun setMouse(dx: Int, dy: Int, buttons: Int) = locked { NativeMachine.nSetMouse(handle, dx, dy, buttons) }
    val hasMouse: Boolean get() = locked { NativeMachine.nHasMouse(handle) }
    fun load(data: ByteArray, ext: String, autoStart: Boolean): String? =
        locked { NativeMachine.nLoad(handle, data, ext, autoStart) }
    fun reset() = locked { NativeMachine.nReset(handle) }
    fun tapePlay(play: Boolean) = locked { NativeMachine.nTapePlay(handle, play) }
    fun tapePlaying(): Boolean = locked { NativeMachine.nTapePlaying(handle) }
    fun tapeLoaded(): Boolean = locked { NativeMachine.nTapeLoaded(handle) }
    fun tapeRewind() = locked { NativeMachine.nTapeRewind(handle) }
    fun diskEject() = locked { NativeMachine.nDiskEject(handle) }
    fun diskImage(): ByteArray = locked { NativeMachine.nDiskImage(handle) }
    fun floppyDrives(): Int = locked { NativeMachine.nFloppyDrives(handle) }
    fun driveLoad(d: Int, data: ByteArray, ext: String): String? = locked { NativeMachine.nDriveLoad(handle, d, data, ext) }
    fun driveImage(d: Int): ByteArray = locked { NativeMachine.nDriveImage(handle, d) }
    fun driveLoaded(d: Int): Boolean = locked { NativeMachine.nDriveLoaded(handle, d) }
    fun driveModified(d: Int): Boolean = locked { NativeMachine.nDriveModified(handle, d) }
    fun driveEject(d: Int) = locked { NativeMachine.nDriveEject(handle, d) }
    fun tapeImage(): ByteArray = locked { NativeMachine.nTapeImage(handle) }
    fun tapeImageExt(): String = locked { NativeMachine.nTapeImageExt(handle) }
    val tapeModified: Boolean get() = getOption(NativeMachine.OPT_TAPE_MODIFIED) == 1
    val diskLoaded: Boolean get() = getOption(NativeMachine.OPT_DISK_LOADED) == 1
    val diskModified: Boolean get() = getOption(NativeMachine.OPT_DISK_MODIFIED) == 1
    /** PC: the hard disk has changed since it was last taken. */
    val hardDiskModified: Boolean get() = getOption(NativeMachine.OPT_HD_MODIFIED) == 1
    fun takeHardDisk(): ByteArray = locked { NativeMachine.nPcTakeHardDisk(handle) }
    fun removeHardDisk() = locked { NativeMachine.nPcRemoveHardDisk(handle) }
    /** Battery-backed settings memory (the PC1512's NVR), or empty. */
    fun nonVolatile(): ByteArray = locked { NativeMachine.nNonVolatile(handle) }
    fun setNonVolatile(data: ByteArray) = locked { NativeMachine.nSetNonVolatile(handle, data) }
    /** Plexus: the machine reads its hard disk file itself; 0 = done. */
    fun attachHardDiskFile(path: String): Int = locked { NativeMachine.nAttachHardDiskFile(handle, path) }
    /** Plexus: write the changed parts of the hard disk back into its file; 0 = done. */
    fun flushHardDiskFile(path: String): Int = locked { NativeMachine.nFlushHardDiskFile(handle, path) }
    /** 486 and Pentium PCs: a CD image in the drive; null when done, else why not. */
    fun attachCdFile(path: String): String? = locked { NativeMachine.nAttachCdFile(handle, path) }
    fun ejectCd() = locked { NativeMachine.nEjectCd(handle) }
    fun tapeEject() = locked { NativeMachine.nTapeEject(handle) }
    fun saveState(): ByteArray = locked { NativeMachine.nSaveState(handle) }
    fun loadState(data: ByteArray): Boolean = locked { NativeMachine.nLoadState(handle, data) }
    fun setOption(id: Int, value: Boolean) = locked { NativeMachine.nSetOption(handle, id, if (value) 1 else 0) }
    fun setOptionValue(id: Int, value: Int) = locked { NativeMachine.nSetOption(handle, id, value) }
    fun getOption(id: Int): Int = locked { NativeMachine.nGetOption(handle, id) }
    fun keyboardDisplay(): String = locked { NativeMachine.nKeyboardDisplay(handle) }

    /** Frames per second of the running computer (50 PAL, 60 NTSC...). */
    val frameRate: Double get() = locked { NativeMachine.nFrameRate(handle) }

    /** Spectrum model currently running: 48 or 128. */
    var model: Int
        get() = getOption(NativeMachine.OPT_MODEL)
        set(v) = setOptionValue(NativeMachine.OPT_MODEL, v)

    fun start() {
        if (running) { resume(); return }
        running = true
        paused = false
        thread = Thread({ loop() }, "emulator").also { it.start() }
    }

    fun pause() { paused = true }

    fun resume() {
        synchronized(pauseLock) {
            paused = false
            (pauseLock as java.lang.Object).notifyAll()
        }
    }

    fun shutdown() {
        running = false
        resume()
        val t = thread
        t?.join(1500)
        if (t == null || !t.isAlive) NativeMachine.nDestroy(handle)
    }

    /**
     * Flicker reduction: show each frame mixed half and half with the one
     * before. Games that erase and redraw their characters without waiting
     * for the screen (common on the VIC-20) then don't make them blink.
     */
    @Volatile var blendFrames = false
    private var shown = IntArray(0)
    private var previous = IntArray(0)

    /** Copy the last frame to the bitmap (call with [lock] held). */
    private fun copyFrame() {
        val next = (front + 1) % 3
        var out = pixels
        if (blendFrames) {
            val n = width * height
            if (previous.size != n) { previous = pixels.copyOf(); shown = IntArray(n) }
            for (i in 0 until n) {
                val a = pixels[i]
                val b = previous[i]
                // Average of the two colours per channel, opaque.
                shown[i] = (((a and 0xFEFEFE) ushr 1) + ((b and 0xFEFEFE) ushr 1)) or (0xFF shl 24)
                previous[i] = a
            }
            out = shown
        }
        bitmaps[next].setPixels(out, 0, width, 0, 0, width, height)
        synchronized(bitmapLock) { front = next }
    }

    private fun publish() {
        onFrame?.invoke()
    }

    private fun loop() {
        Process.setThreadPriority(Process.THREAD_PRIORITY_URGENT_AUDIO)
        val rate = 44100
        val minBuf = AudioTrack.getMinBufferSize(rate, AudioFormat.CHANNEL_OUT_MONO, AudioFormat.ENCODING_PCM_16BIT)
        val track = AudioTrack.Builder()
            .setAudioAttributes(
                AudioAttributes.Builder()
                    .setUsage(AudioAttributes.USAGE_GAME)
                    .setContentType(AudioAttributes.CONTENT_TYPE_MUSIC)
                    .build()
            )
            .setAudioFormat(
                AudioFormat.Builder()
                    .setSampleRate(rate)
                    .setEncoding(AudioFormat.ENCODING_PCM_16BIT)
                    .setChannelMask(AudioFormat.CHANNEL_OUT_MONO)
                    .build()
            )
            .setBufferSizeInBytes(max(minBuf, 882 * 2 * 4))   // about four frames of latency
            .setTransferMode(AudioTrack.MODE_STREAM)
            .setPerformanceMode(AudioTrack.PERFORMANCE_MODE_LOW_LATENCY)
            .build()
        track.play()
        try {
            while (running) {
                if (paused) {
                    track.pause()
                    track.flush()
                    synchronized(pauseLock) {
                        while (paused && running) (pauseLock as java.lang.Object).wait(250)
                    }
                    if (!running) break
                    track.play()
                    continue
                }
                val turbo = fastForward || (fastTape && tapePlaying()) || typist != null
                if (turbo) {
                    // Run as many frames as fit in ~15 ms, show the last one.
                    val deadline = System.nanoTime() + 15_000_000L
                    var frames = 0
                    do {
                        locked { typeStep(); NativeMachine.nRunFrame(handle, pixels, audio); serialExchange() }
                        frames++
                    } while (System.nanoTime() < deadline && frames < 100 && running && !paused)
                    locked { copyFrame(); displayArea = NativeMachine.nDisplayArea(handle); followSize() }
                    publish()
                } else {
                    val n = locked {
                        typeStep()
                        val samples = NativeMachine.nRunFrame(handle, pixels, audio)
                        serialExchange()
                        copyFrame()
                        displayArea = NativeMachine.nDisplayArea(handle)
                        followSize()
                        samples
                    }
                    publish()
                    if (n > 0) track.write(audio, 0, n, AudioTrack.WRITE_BLOCKING)
                }
            }
        } finally {
            track.stop()
            track.release()
        }
    }
}
