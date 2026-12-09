// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
package uk.kilobyteduo

import android.os.Environment
import java.io.File
import java.net.HttpURLConnection
import java.net.URL

/**
 * Box art packs: one zip of covers per computer, hosted at
 * desertislandfruits.com/kilobyte_packs/<pack>-boxart.zip (made with
 * tools/boxart_pack.py from collected archives and the libretro collection).
 *
 * The first time a computer's art is looked up its pack is downloaded and
 * unpacked into a library on the device (KilobyteDuo/BoxArt/<pack>). Games are
 * then matched offline; only when a game has no match is the server asked
 * (at most once a day) whether the pack has been updated.
 */
object BoxArt {
    private const val BASE = "https://www.desertislandfruits.com/kilobyte_packs/"
    private const val REFRESH_MS = 24L * 3600 * 1000

    /** The pack for each computer. */
    fun systemFor(p: MachineProfile): String? = when (p) {
        SpectrumProfile -> "spectrum"
        CpcProfile -> "cpc"
        C64Profile -> "c64"
        Vic20Profile -> "vic20"
        BbcProfile -> "bbc"
        Apple2Profile -> "apple2"
        Zx81Profile -> "zx81"
        AtariProfile -> "atari800"
        ElectronProfile -> "electron"
        OricProfile -> "oric"
        DragonProfile -> "dragon32"
        CocoProfile -> "coco"
        PcProfile -> "pc"
        AtariStProfile -> "atarist"
        MacProfile -> "mac"
        AmigaProfile -> "amiga"
        MsxProfile -> "msx"
        else -> null
    }

    fun libraryDir(pack: String) = File(Environment.getExternalStorageDirectory(), "KilobyteDuo/BoxArt/$pack")
    private fun marker(pack: String) = File(libraryDir(pack), ".pack")
    fun libraryComplete(pack: String) = marker(pack).exists()

    // Some web hosts turn away requests that don't look like a browser's.
    private const val AGENT = "Mozilla/5.0 (Linux; Android 13) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/120.0 Mobile Safari/537.36 KilobyteDuo"

    private fun open(url: String, method: String = "GET"): HttpURLConnection {
        var u = url
        repeat(6) {
            val c = URL(u).openConnection() as HttpURLConnection
            c.requestMethod = method
            c.instanceFollowRedirects = false
            c.connectTimeout = 15000
            c.readTimeout = 60000
            c.setRequestProperty("User-Agent", AGENT)
            c.setRequestProperty("Accept", "*/*")
            val code = c.responseCode
            if (code in 300..399) {
                // Redirects, including between http and https, which Android won't follow by itself.
                val loc = c.getHeaderField("Location")
                c.disconnect()
                if (loc == null) throw java.io.IOException("HTTP $code with nowhere to go")
                u = URL(URL(u), loc).toString()
                return@repeat
            }
            if (code != 200) { c.disconnect(); throw java.io.IOException("HTTP $code for $u") }
            return c
        }
        throw java.io.IOException("too many redirects for $url")
    }

    /** A short description of the pack on the server, to spot updates. */
    private fun serverVersion(pack: String): String {
        val c = try { open(BASE + pack + "-boxart.zip", "HEAD") } catch (e: java.io.IOException) { open(BASE + pack + "-boxart.zip") }
        try { return "${c.getHeaderField("Last-Modified")}|${c.contentLengthLong}" } finally { c.disconnect() }
    }

    /** A pack already on the device: in Download or the KilobyteDuo folder. */
    fun localPack(pack: String): File? {
        val root = Environment.getExternalStorageDirectory()
        return listOf(
            File(Environment.getExternalStoragePublicDirectory(Environment.DIRECTORY_DOWNLOADS), "$pack-boxart.zip"),
            File(root, "KilobyteDuo/$pack-boxart.zip"),
            File(root, "KilobyteDuo/BoxArt/$pack-boxart.zip"),
        ).firstOrNull { it.isFile && it.length() > 0 }
    }

    private fun unpack(pack: String, zip: File) {
        val dir = libraryDir(pack)
        dir.mkdirs()
        java.util.zip.ZipFile(zip).use { z ->
            for (e in z.entries()) {
                val name = File(e.name).name
                if (e.isDirectory || !name.endsWith(".jpg", true)) continue
                z.getInputStream(e).use { inp -> File(dir, name).outputStream().use { inp.copyTo(it) } }
            }
        }
    }

    /** Downloads the pack (or takes it from the device) and unpacks it into the library. `progress(MB done, MB total)`. */
    private fun install(pack: String, progress: (Int, Int) -> Unit) {
        val dir = libraryDir(pack)
        dir.mkdirs()
        localPack(pack)?.let { f ->
            unpack(pack, f)
            marker(pack).writeText("local|${f.lastModified()}|${f.length()}")
            return
        }
        val zip = File(dir.parentFile, "$pack-boxart.zip.part")
        val c = open(BASE + pack + "-boxart.zip")
        val version: String
        try {
            version = "${c.getHeaderField("Last-Modified")}|${c.contentLengthLong}"
            val total = c.contentLengthLong
            c.inputStream.use { inp ->
                zip.outputStream().use { out ->
                    val buf = ByteArray(65536)
                    var done = 0L
                    var lastMb = -1
                    while (true) {
                        val n = inp.read(buf)
                        if (n < 0) break
                        out.write(buf, 0, n)
                        done += n
                        val mb = (done shr 20).toInt()
                        if (mb != lastMb) { lastMb = mb; progress(mb, if (total > 0) (total shr 20).toInt() else 0) }
                    }
                }
            }
        } finally {
            c.disconnect()
        }
        val head = ByteArray(4)
        zip.inputStream().use { it.read(head) }
        if (head[0] != 'P'.code.toByte() || head[1] != 'K'.code.toByte()) {
            val start = zip.readBytes().take(300).toByteArray().toString(Charsets.ISO_8859_1).replace(Regex("\\s+"), " ")
            zip.delete()
            throw java.io.IOException("the server answered \"${start.trim().take(120)}\" instead of sending $pack-boxart.zip. " +
                "You can download it in a web browser and leave it in Download instead.")
        }
        unpack(pack, zip)
        zip.delete()
        marker(pack).writeText(version)
    }

    /**
     * The computer's library: downloaded the first time; later the server is
     * only asked for a newer pack when `wantNew` (a game had no match) and the
     * last check was over a day ago. Returns the covers on the device.
     */
    fun library(pack: String, wantNew: Boolean, progress: (Int, Int) -> Unit): List<String> {
        val m = marker(pack)
        val local = localPack(pack)
        if (!m.exists() || (local != null && m.readText() != "local|${local.lastModified()}|${local.length()}")) install(pack, progress)
        else if (wantNew && System.currentTimeMillis() - m.lastModified() > REFRESH_MS) {
            val v = try { serverVersion(pack) } catch (e: Exception) { null }
            if (v != null && v != m.readText()) install(pack, progress) else m.setLastModified(System.currentTimeMillis())
        }
        return localNames(pack)
    }

    /** The main covers in the library ("[alt]" covers are other releases of the same games). */
    fun localNames(pack: String): List<String> =
        libraryDir(pack).listFiles()?.map { it.name }?.filter { it.endsWith(".jpg") && !it.contains("[alt") } ?: emptyList()

    /** Copies a library cover beside a game (into its folder's "boxart" folder). */
    fun copyTo(pack: String, name: String, game: File) {
        val dir = File(game.parentFile, "boxart")
        dir.mkdirs()
        File(libraryDir(pack), name).copyTo(File(dir, game.name.substringBeforeLast('.') + ".jpg"), overwrite = true)
    }

    // ------------------------------------------------------------ matching

    private val ROMAN = mapOf("ii" to "2", "iii" to "3", "iv" to "4", "vi" to "6")
    private val NOISE = setOf("the", "a", "an", "of", "and", "el")
    private val ABBREVIATIONS = mapOf("dr" to "doctor", "mr" to "mister", "st" to "saint", "vs" to "versus")
    // Words in a file name that only say which computer it's for ("Adventure 01 - Ghost Town - BBC").
    private val PLATFORM = setOf("bbc", "micro", "electron", "acorn", "master", "atari", "xl", "xe", "c64", "spectrum",
        "zx", "cpc", "amstrad", "apple", "vic", "20")

    /** Words of a title without tags like "(Europe)" or "[a]", version marks or noise words. */
    private val EXTENSIONS = setOf("zip", "gz", "tzx", "tap", "pzx", "csw", "z80", "sna", "szx", "rzx", "trd", "scl", "mdv", "mdr", "dsk", "cdt", "prg", "t64", "d64", "g64",
        "nib", "crt", "ssd", "dsd", "uef", "do", "po", "woz", "p", "81", "p81", "atr", "xex", "cas", "car", "rom", "bin", "a0", "jpg", "jpeg", "png")
    // Numbers that name a model of computer, not a game's sequel ("Game 128.tzx").
    private val MODEL_NUMBERS = setOf("48", "128", "464", "6128", "64", "16")
    private val TAGS = Regex("\\([^)]*\\)|\\[[^\\]]*\\]|\\{[^}]*\\}")

    private fun stripExtensions(name: String): String {
        // Every file extension, however many ("manicminer.tzx.zip").
        var s = name
        while (s.contains('.') && s.substringAfterLast('.').lowercase() in EXTENSIONS) s = s.substringBeforeLast('.')
        return s
    }

    fun words(name: String): List<String> {
        var s = stripExtensions(name)
        s = s.replace(TAGS, " ")
        s = s.replace(Regex("\\b(48k|128k|64k|16k|8k|v[a-z]?[-.]?\\d+(\\.\\d+)*)\\b", RegexOption.IGNORE_CASE), " ")
        // Joined-up words: "neverendingStoryThe128" -> "neverending Story The 128".
        s = s.replace(Regex("(?<=[a-z])(?=[A-Z])|(?<=[A-Z])(?=[A-Z][a-z])"), " ")
        s = s.replace(Regex("(?<=[A-Za-z])(?=[0-9])|(?<=[0-9])(?=[A-Za-z])"), " ")
        s = s.lowercase()
        s = s.replace('_', ' ').replace("&", " and ").replace("'", "")
        s = s.replace(Regex("\\b(side|disk|disc|tape|part)\\s*([a-d]|\\d+)\\b"), " ")    // "Side A", "Disk 1"
        // Separate games called "Part One" / "Part I" keep their part.
        s = s.replace(Regex("\\bpart\\s+(one|i)\\b"), "partone").replace(Regex("\\bpart\\s+(two|ii)\\b"), "parttwo")
            .replace(Regex("\\bpart\\s+(three|iii)\\b"), "partthree")
        val w = s.split(Regex("[^a-z0-9]+")).filter { it.isNotEmpty() }.map { ROMAN[it] ?: it }
            .filter { it !in NOISE }.map { ABBREVIATIONS[it] ?: it }
            .map { if (it.all(Char::isDigit)) it.trimStart('0').ifEmpty { "0" } else it }
        // Strip a trailing model number, but keep a title that is only a number ("1942").
        return if (w.size > 1 && w.last() in MODEL_NUMBERS) w.dropLast(1) else w
    }

    fun normalise(name: String) = words(name).joinToString("")

    /**
     * The titles a file name might hold: the whole name; the name without a
     * publisher on the end ("zybex_callisto_computers"); and each part between
     * " - " ("Adventure 04 - Voodoo Castle - BBC v1.0").
     */
    private fun candidates(name: String, publishers: Set<String>): List<List<String>> {
        val all = words(name)
        val out = arrayListOf(all)
        for (i in 1 until all.size) if (all.subList(i, all.size).joinToString("") in publishers) out += all.subList(0, i)
        val parts = stripExtensions(name).replace(TAGS, " ").split(Regex("\\s+-\\s+")).filter { it.isNotBlank() }
        if (parts.size > 1) for (p in parts) {
            val w = words(p)
            if (w.isNotEmpty() && !w.all { it in PLATFORM }) out += w
        }
        return out
    }

    private fun levenshtein(a: String, b: String): Int {
        var prev = IntArray(b.length + 1) { it }
        for (i in 1..a.length) {
            val cur = IntArray(b.length + 1)
            cur[0] = i
            for (j in 1..b.length)
                cur[j] = minOf(prev[j] + 1, cur[j - 1] + 1, prev[j - 1] + if (a[i - 1] == b[j - 1]) 0 else 1)
            prev = cur
        }
        return prev[b.length]
    }

    private fun digitsOf(w: Collection<String>) = w.filter { x -> x.all { it.isDigit() } }.toSet()

    /** How alike a game's title is to a cover's, 0..1. */
    private fun similarity(gl: List<String>, nk: String, nw: Set<String>): Double {
        val gk = gl.joinToString("")
        val gw = gl.toSet()
        if (nk.isEmpty() || gk.isEmpty()) return 0.0
        // Sequels must agree: "Skool Daze 2" is not "Skool Daze".
        if (digitsOf(gw) != digitsOf(nw)) return 0.0
        if (nk == gk) return 1.0
        var score = 0.0
        // The cover's title carries on from the game's ("Elite" / "Elite Plus").
        if (gk.length >= 5 && nk.startsWith(gk) && gk.length >= 0.6 * nk.length)
            score = 0.7 + 0.25 * gk.length / nk.length
        // Shared words, in any order.
        if (nw.isNotEmpty() && gw.isNotEmpty()) {
            val inter = gw.intersect(nw).size.toDouble()
            score = maxOf(score, inter / (gw.size + nw.size - inter))
        }
        // Spelling slips ("Spellbound" / "Spelbound").
        if (gk.length >= 6 && kotlin.math.abs(gk.length - nk.length) <= 2) {
            val d = levenshtein(gk, nk)
            if (d <= maxOf(1, gk.length / 8)) score = maxOf(score, 1.0 - d.toDouble() / maxOf(gk.length, nk.length))
        }
        // All the game's words are in a longer cover title ("Cybertron" / "Cybertron Mission",
        // "Erik the Viking" / "The Saga of Erik the Viking").
        if (gk.length >= 6 && nw.containsAll(gw) && nw.size > gw.size &&
            (gk.length >= 0.55 * nk.length || (gl.size >= 2 && gk.length >= 0.45 * nk.length)))
            score = maxOf(score, 0.72 + 0.2 * gk.length / nk.length)
        return score
    }

    /** Index of the covers' titles, so many games can be matched quickly. `all` includes the [alt] covers. */
    class Index(val names: List<String>, all: List<String> = names) {
        val keys = names.map { normalise(it) }
        val wordSets = names.map { words(it).toSet() }
        // Publishers named in the covers' tags: "(Callisto Computers)".
        val publishers: Set<String> = all.flatMap { n -> Regex("\\(([^)]*)\\)").findAll(n).map { normalise(it.groupValues[1]) }.toList() }
            .filter { it.length >= 4 && !it.all(Char::isDigit) && !Regex("\\d+x*").matches(it) }.toSet()
    }

    /** The best-matching cover for a game file, or null if nothing is close enough. */
    fun bestMatch(game: String, index: Index): String? {
        var best: String? = null
        var bestScore = 0.0
        for (gl in candidates(game, index.publishers)) {
            if (gl.isEmpty()) continue
            for (i in index.names.indices) {
                val n = index.names[i]
                var s = similarity(gl, index.keys[i], index.wordSets[i])
                if (s <= 0.0) continue
                if (n.contains("(Europe)") || n.contains("(UK)")) s += 0.001     // prefer PAL releases on ties
                s -= n.length * 0.00001                                         // then the plainest name
                if (s > bestScore) { bestScore = s; best = n }
            }
        }
        return if (bestScore >= 0.72) best else null
    }

    /** Every cover in the library, other releases included. */
    fun allNames(pack: String): List<String> =
        libraryDir(pack).listFiles()?.map { it.name }?.filter { it.endsWith(".jpg") } ?: emptyList()
}
