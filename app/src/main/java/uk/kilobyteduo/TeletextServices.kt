// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
package uk.kilobyteduo

import org.json.JSONObject
import java.io.File
import java.net.HttpURLConnection
import java.net.URL
import java.util.zip.GZIPInputStream
import java.util.zip.ZipInputStream

/**
 * The teletext services VBIT2 offers (NMS Ceefax and its regions, Teefax,
 * Oracle and the rest), fetched from their authors' own servers, kept in the
 * app's files and brought up to date while a channel is tuned to one.
 *
 * Two kinds: svn folders (each page a file, perhaps gzipped; the folder's page
 * gives its revision, and each file an ETag, so only what changed comes again)
 * and GitHub repositories (fetched as one zip when there's a new commit).
 */
object TeletextServices {
    class Service(val name: String, val kind: String, val url: String, val path: String)

    val ALL = listOf(
        Service("Ceefax (London)", "svn", "https://internal.nathanmediaservices.co.uk/svn/ceefax/London", "CeefaxLondon"),
        Service("Ceefax (East)", "svn", "https://internal.nathanmediaservices.co.uk/svn/ceefax/East", "CeefaxEast"),
        Service("Ceefax (East Midlands)", "svn", "https://internal.nathanmediaservices.co.uk/svn/ceefax/EastMidlands", "CeefaxEastMids"),
        Service("Ceefax (Northern Ireland)", "svn", "https://internal.nathanmediaservices.co.uk/svn/ceefax/NorthernIreland", "CeefaxNI"),
        Service("Ceefax (Scotland)", "svn", "https://internal.nathanmediaservices.co.uk/svn/ceefax/Scotland", "CeefaxScotland"),
        Service("Ceefax (South)", "svn", "https://internal.nathanmediaservices.co.uk/svn/ceefax/South", "CeefaxSouth"),
        Service("Ceefax (South West)", "svn", "https://internal.nathanmediaservices.co.uk/svn/ceefax/SouthWest", "CeefaxSouthWest"),
        Service("Ceefax (Wales)", "svn", "https://internal.nathanmediaservices.co.uk/svn/ceefax/Wales", "CeefaxWales"),
        Service("Ceefax (West)", "svn", "https://internal.nathanmediaservices.co.uk/svn/ceefax/West", "CeefaxWest"),
        Service("Ceefax (Yorks and Lincs)", "svn", "https://internal.nathanmediaservices.co.uk/svn/ceefax/Yorks&Lincs", "CeefaxYorksAndLincs"),
        Service("Ceefax (Worldwide)", "svn", "https://internal.nathanmediaservices.co.uk/svn/ceefax/Worldwide", "CeefaxWorldwide"),
        Service("Teefax", "github", "teletexx/service-teefax", "Teefax"),
        Service("Oracle", "github", "BrettRogersUK/oracle-teletext-recreation", "Oracle"),
        Service("SPARK", "github", "spark-teletext/spark-teletext", "SPARK"),
        Service("Nemetext", "github", "JamieNemeth/nemetext", "Nemetext"),
        Service("Artfax", "github", "teletexx/service-artfax", "Artfax"),
        Service("Webfax 1", "github", "Webfax-Teletext/Webfax-Teletext", "Webfax1"),
        Service("Webfax 2", "github", "Webfax-Teletext/Webfax2-Teletext", "Webfax2"),
        Service("Bollentekst", "svn", "https://feeds.bmn-online.nl/svn/teletext/bollentekst", "Bollentekst"),
        Service("HBN1", "svn", "https://feeds.bmn-online.nl/svn/teletext/hbn1", "HBN1"),
    )

    fun byPath(path: String) = ALL.firstOrNull { it.path == path }

    fun folder(root: File, s: Service) = File(File(root, "teletext"), s.path)

    private const val AGENT = "Kilobyte teletext (VBIT2-style service client)"

    private fun open(url: String, etag: String? = null, accept: String? = null): HttpURLConnection {
        val c = URL(url).openConnection() as HttpURLConnection
        c.connectTimeout = 15000; c.readTimeout = 30000
        c.setRequestProperty("User-Agent", AGENT)
        if (etag != null) c.setRequestProperty("If-None-Match", etag)
        if (accept != null) c.setRequestProperty("Accept", accept)
        return c
    }

    private fun readAll(c: HttpURLConnection): ByteArray = c.inputStream.use { it.readBytes() }

    /** Brings the service's pages up to date. True when anything changed. Throws on a failure. */
    fun update(root: File, s: Service): Boolean {
        val dir = folder(root, s)
        dir.mkdirs()
        val stateFile = File(dir, ".state.json")
        val state = try { JSONObject(stateFile.readText()) } catch (_: Exception) { JSONObject() }
        val changed = if (s.kind == "svn") updateSvn(dir, s, state) else updateGithub(dir, s, state)
        if (changed) stateFile.writeText(state.toString())
        return changed
    }

    private fun updateSvn(dir: File, s: Service, state: JSONObject): Boolean {
        val base = s.url.replace("&", "%26").trimEnd('/') + "/"
        val c = open(base)
        if (c.responseCode != 200) throw java.io.IOException("${s.name}: HTTP ${c.responseCode}")
        val html = String(readAll(c), Charsets.UTF_8)
        val rev = Regex("Revision (\\d+)").find(html)?.groupValues?.get(1) ?: ""
        if (rev.isNotEmpty() && rev == state.optString("revision")) return false
        val names = Regex("href=\"([^\"/?]+)\"").findAll(html).map { it.groupValues[1] }
            .filter { n -> n.endsWith(".tti") || n.endsWith(".tti.gz") || n.endsWith(".ttix") || n.endsWith(".ttix.gz") || n == "vbit.conf" || n == "vbit.conf.gz" }
            .toList()
        if (names.isEmpty()) throw java.io.IOException("${s.name}: no pages in its folder")
        val etags = state.optJSONObject("etags") ?: JSONObject()
        val keep = HashSet<String>()
        for (n in names) {
            val local = n.removeSuffix(".gz")
            keep += local
            val f = File(dir, local)
            val r = open(base + n, if (f.exists()) etags.optString(n).ifEmpty { null } else null)
            when (r.responseCode) {
                304 -> {}
                200 -> {
                    val raw = readAll(r)
                    val bytes = if (n.endsWith(".gz")) GZIPInputStream(raw.inputStream()).use { it.readBytes() } else raw
                    File(dir, "$local.new").writeBytes(bytes)
                    File(dir, "$local.new").renameTo(f)
                    r.getHeaderField("ETag")?.let { etags.put(n, it) }
                }
                else -> {}
            }
        }
        dir.listFiles()?.forEach { if (!it.name.startsWith(".") && it.name !in keep) it.delete() }
        state.put("etags", etags)
        state.put("revision", rev)
        return true
    }

    private fun updateGithub(dir: File, s: Service, state: JSONObject): Boolean {
        val c = open("https://api.github.com/repos/${s.url}/commits/HEAD", accept = "application/vnd.github.sha")
        if (c.responseCode != 200) throw java.io.IOException("${s.name}: GitHub said ${c.responseCode}")
        val sha = String(readAll(c), Charsets.UTF_8).trim()
        if (sha.isNotEmpty() && sha == state.optString("commit") && (dir.list()?.size ?: 0) > 1) return false
        val z = open("https://codeload.github.com/${s.url}/zip/$sha")
        if (z.responseCode != 200) throw java.io.IOException("${s.name}: download failed (${z.responseCode})")
        val fresh = File(dir.parentFile, ".${s.path}.new")
        fresh.deleteRecursively(); fresh.mkdirs()
        var n = 0
        ZipInputStream(z.inputStream.buffered()).use { zip ->
            while (true) {
                val e = zip.nextEntry ?: break
                if (e.isDirectory) continue
                val name = e.name.substringAfter('/')          // (inside the repository's own folder)
                val lower = name.lowercase()
                if (!(lower.endsWith(".tti") || lower.endsWith(".ttix") || lower.substringAfterLast('/') == "vbit.conf")) continue
                if (name.contains("..")) continue
                val out = File(fresh, name)
                out.parentFile?.mkdirs()
                out.outputStream().use { zip.copyTo(it) }
                n++
            }
        }
        if (n == 0) { fresh.deleteRecursively(); throw java.io.IOException("${s.name}: no pages in it") }
        dir.deleteRecursively()
        fresh.renameTo(dir)
        state.put("commit", sha)
        return true
    }
}
