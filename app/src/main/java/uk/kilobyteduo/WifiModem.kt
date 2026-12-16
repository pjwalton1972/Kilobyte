// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
package uk.kilobyteduo

import java.io.InputStream
import java.io.OutputStream
import java.net.InetSocketAddress
import java.net.Socket

/**
 * A Hayes-compatible "WiFi modem" on the emulated computer's serial port,
 * like the serial-to-WiFi boxes retro machines use: ATDT host:port opens a
 * TCP connection (telnet BBSes), +++ returns to command mode, ATH hangs up.
 * The emulator thread swaps bytes with it once a frame ([exchange]); the
 * connection is read on its own thread.
 */
class WifiModem(private val phonebook: () -> List<PhonebookEntry>) {
    data class PhonebookEntry(val name: String, val host: String, val port: Int)

    private val lock = Any()
    private val toMachine = java.io.ByteArrayOutputStream()      // replies and received data
    private val line = StringBuilder()
    private var socket: Socket? = null
    private var out: OutputStream? = null
    @Volatile private var online = false                         // connected and in data mode
    @Volatile private var connected = false
    private var dialling = false
    private var echo = true
    private var verbose = true
    private var quiet = false
    private var telnet = true
    private var lastDial = ""
    // +++ escape: a second's silence, "+++", another second's silence.
    private var plusCount = 0
    private var lastDataTime = 0L
    private var plusTime = 0L

    /** Bytes go from the computer to here, and come back the other way. */
    fun exchange(fromMachine: ByteArray): ByteArray {
        val now = System.currentTimeMillis()
        for (b in fromMachine) input(b.toInt() and 0xFF, now)
        flushOut()
        if (plusCount == 3 && now - plusTime > 1000 && online) {
            plusCount = 0
            online = false
            reply("OK", 0)
        }
        synchronized(lock) {
            if (toMachine.size() == 0) return EMPTY
            val r = toMachine.toByteArray()
            toMachine.reset()
            return r
        }
    }

    val carrier: Boolean get() = connected

    fun hangUp() {
        val s = socket
        socket = null; out = null
        connected = false; online = false
        try { s?.close() } catch (_: Exception) {}
    }

    /** Dial from the app's phonebook, as if the computer had typed ATDT. */
    fun dial(entry: PhonebookEntry) {
        if (connected) hangUp()
        dialTo(entry.host, entry.port)
    }

    // ------------------------------------------------------------------ the computer's bytes

    private fun input(b: Int, now: Long) {
        if (online) {
            // Watch for the escape sequence, sending everything through.
            if (b == '+'.code && (plusCount > 0 || now - lastDataTime > 1000) && plusCount < 3) {
                plusCount++; plusTime = now
            } else {
                plusCount = 0
            }
            lastDataTime = now
            send(b)
            return
        }
        if (dialling) return
        val c = b and 0x7F
        if (echo) push(byteArrayOf(b.toByte()))
        when (c) {
            13 -> {
                val cmd = line.toString().trim()
                line.setLength(0)
                if (cmd.length >= 2 && cmd.substring(0, 2).equals("AT", ignoreCase = true)) command(cmd.substring(2))
                else if (cmd.equals("A/", ignoreCase = true)) command(lastDial)
            }
            8, 20, 127 -> if (line.isNotEmpty()) line.setLength(line.length - 1)
            10 -> {}
            else -> if (c >= 32 && line.length < 120) {
                line.append(c.toChar())
                if (line.toString().equals("A/", ignoreCase = true)) { line.setLength(0); push(CRLF); command(lastDial) }
            }
        }
    }

    private fun command(s: String) {
        var i = 0
        val u = s.uppercase()
        while (i < u.length) {
            val c = u[i++]
            fun num(): Int { var n = 0; var any = false; while (i < u.length && u[i].isDigit()) { n = n * 10 + (u[i] - '0'); i++; any = true }; return if (any) n else 0 }
            when (c) {
                ' ' -> {}
                'D' -> {
                    var rest = s.substring(i).trim()
                    if (rest.isNotEmpty() && (rest[0] == 'T' || rest[0] == 't' || rest[0] == 'P' || rest[0] == 'p')) rest = rest.substring(1).trim()
                    lastDial = "D$rest"
                    if (rest.isNotEmpty() && (rest[0] == 'S' || rest[0] == 's')) {
                        // ATDS n: the app's phonebook (from 1)
                        val n = rest.substring(1).trim().toIntOrNull() ?: 0
                        val e = phonebook().getOrNull(n - 1)
                        if (e == null) { reply("ERROR", 4); return }
                        dialTo(e.host, e.port)
                        return
                    }
                    if (rest.isEmpty()) { reply("ERROR", 4); return }
                    // A plain number names a phonebook entry by position too.
                    rest.toIntOrNull()?.let { n -> phonebook().getOrNull(n - 1)?.let { dialTo(it.host, it.port); return } }
                    val host: String; val port: Int
                    val colon = rest.lastIndexOf(':')
                    if (colon > 0 && rest.substring(colon + 1).toIntOrNull() != null) { host = rest.substring(0, colon); port = rest.substring(colon + 1).toInt() }
                    else { host = rest; port = 23 }
                    dialTo(host.trim(), port)
                    return
                }
                'H' -> { num(); hangUp() }
                'Z' -> { num(); hangUp(); echo = true; verbose = true; quiet = false; telnet = true }
                'E' -> echo = num() != 0
                'V' -> verbose = num() != 0
                'Q' -> quiet = num() != 0
                'O' -> { num(); if (connected) { online = true; reply("CONNECT", 1); return } else { reply("NO CARRIER", 3); return } }
                'I' -> { num(); info(); }
                'A' -> { reply("NO CARRIER", 3); return }      // there is nobody to answer
                'S' -> { num(); if (i < u.length && (u[i] == '=' || u[i] == '?')) { i++; num() } }
                'X', 'L', 'M', 'B', 'C', 'F', 'N', 'W', 'Y', 'P', 'T' -> num()
                '&' -> { if (i < u.length) i++; num() }
                '+', '\\', '%', '#', '*', '$' -> {
                    // Extended commands: $T toggles telnet negotiation; the rest are accepted.
                    if (c == '$' && i < u.length && u[i] == 'T') { i++; telnet = num() != 0 } else { while (i < u.length && u[i] != ' ') i++ }
                }
                else -> { reply("ERROR", 4); return }
            }
        }
        reply("OK", 0)
    }

    private fun info() {
        val sb = StringBuilder("\r\n${Product.NAME} WiFi modem\r\nATDT host:port  ATDS n (phonebook)  ATH  ATO  +++\r\n")
        phonebook().forEachIndexed { n, e -> sb.append("${n + 1}: ${e.name} (${e.host}:${e.port})\r\n") }
        push(sb.toString().toByteArray(Charsets.ISO_8859_1))
    }

    private fun reply(text: String, code: Int) {
        if (quiet) return
        val s = if (verbose) "\r\n$text\r\n" else "$code\r"
        push(s.toByteArray(Charsets.ISO_8859_1))
    }

    private fun push(b: ByteArray) = synchronized(lock) { if (toMachine.size() < 1 shl 20) toMachine.write(b) }

    // ------------------------------------------------------------------ the connection

    private fun dialTo(host: String, port: Int) {
        if (host.isEmpty()) { reply("ERROR", 4); return }
        hangUp()
        dialling = true
        Thread({
            try {
                val s = Socket()
                s.connect(InetSocketAddress(host, port), 15000)
                s.tcpNoDelay = true
                socket = s
                out = s.getOutputStream()
                connected = true
                online = true
                dialling = false
                lastDataTime = System.currentTimeMillis()
                reply("CONNECT", 1)
                reader(s.getInputStream(), s)
            } catch (e: Exception) {
                dialling = false
                if (!connected) reply("NO ANSWER", 8)
            }
        }, "wifi-modem").apply { isDaemon = true }.start()
    }

    private fun reader(inp: InputStream, s: Socket) {
        val buf = ByteArray(4096)
        val data = java.io.ByteArrayOutputStream()
        var iac = 0
        var cmd = 0
        try {
            while (true) {
                val n = inp.read(buf)
                if (n < 0) break
                data.reset()
                for (k in 0 until n) {
                    val b = buf[k].toInt() and 0xFF
                    if (!telnet) { data.write(b); continue }
                    when (iac) {
                        0 -> if (b == 255) iac = 1 else data.write(b)
                        1 -> when (b) {
                            255 -> { data.write(255); iac = 0 }
                            251, 252, 253, 254 -> { cmd = b; iac = 2 }
                            250 -> iac = 3                    // subnegotiation: skip to IAC SE
                            else -> iac = 0
                        }
                        2 -> { negotiate(cmd, b); iac = 0 }
                        3 -> if (b == 255) iac = 4
                        4 -> iac = if (b == 240) 0 else 3
                    }
                }
                if (data.size() > 0) push(data.toByteArray())
            }
        } catch (_: Exception) {}
        if (socket === s) {
            socket = null; out = null
            connected = false
            online = false
            reply("NO CARRIER", 3)
        }
        try { s.close() } catch (_: Exception) {}
    }

    // Telnet: let the server echo and suppress go-ahead; refuse everything else.
    private fun negotiate(cmd: Int, opt: Int) {
        val answer = when (cmd) {
            251 -> if (opt == 1 || opt == 3) 253 else 254       // WILL -> DO / DONT
            253 -> if (opt == 3) 251 else 252                   // DO -> WILL / WONT
            else -> return
        }
        sendRaw(byteArrayOf(255.toByte(), answer.toByte(), opt.toByte()))
    }

    private val outBuf = java.io.ByteArrayOutputStream()

    private fun send(b: Int) {
        outBuf.write(b)
        if (telnet && b == 255) outBuf.write(255)
    }

    private fun flushOut() {
        if (outBuf.size() == 0) return
        val b = outBuf.toByteArray()
        outBuf.reset()
        sendRaw(b)
    }

    private fun sendRaw(b: ByteArray) {
        val o = out ?: return
        // Writes are small; a short block is fine, but never on a dead socket.
        try { o.write(b) } catch (_: Exception) { hangUp(); reply("NO CARRIER", 3) }
    }

    companion object {
        private val EMPTY = ByteArray(0)
        private val CRLF = "\r\n".toByteArray()
    }
}
