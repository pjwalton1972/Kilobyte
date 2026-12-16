// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
package uk.kilobyteduo

import android.app.Activity
import android.app.AlertDialog
import android.content.Context
import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.graphics.Color
import android.graphics.Typeface
import android.graphics.drawable.GradientDrawable
import android.os.Handler
import android.os.Looper
import android.os.storage.StorageManager
import android.util.LruCache
import android.util.TypedValue
import android.view.Gravity
import android.view.KeyEvent
import android.view.View
import android.view.ViewGroup
import android.widget.AbsListView
import android.widget.BaseAdapter
import android.widget.EditText
import android.widget.ListView
import android.widget.Button
import android.widget.FrameLayout
import android.widget.GridView
import android.widget.ImageView
import android.widget.LinearLayout
import android.widget.TextView
import android.widget.Toast
import java.io.File
import java.util.concurrent.Executors

/**
 * Our own file browser, working straight on the device's storage (no Android
 * file picker anywhere). Two uses:
 *
 *  - Games: the running computer's games folder (each computer has its own); lists the
 *    sub-folders and the files that computer can load, as a list or a grid
 *    of pictures, sorted by name or by when they were last played.
 *  - Files (e.g. ROMs): lists every file; pick one, or take a whole folder.
 *
 * A game's picture is an image file next to it with the same name (or in an
 * "images", "covers", "boxart" or "screenshots" folder beside it), otherwise
 * the screenshot Kilobyte took the last time it was played.
 *
 * Controls:
 *   D-pad      move            A        open / load
 *   L1 / R1    page up / down  B        up a folder (or close)
 *   Y          list / grid     X        use this folder
 *   Select     sort by name / recently played
 */
class FileBrowser(
    private val activity: Activity,
    private val prefs: Prefs,
    startFamily: MachineProfile,
    /** Shows the dialog (pausing the emulator) and returns it. */
    private val present: (AlertDialog.Builder) -> AlertDialog,
    /** Games mode: a file was chosen to load. */
    private val onLoad: (File, MachineProfile) -> Unit = { _, _ -> },
    /** Files mode: the title, and what to do with the chosen files. */
    private val pickTitle: String? = null,
    private val onPick: (List<File>) -> Unit = {},
    /** Files mode: only these file types (null = everything). */
    private val pickTypes: Set<String>? = null,
    /** Files mode: where to start, and whether to remember the folder as the ROM folder. */
    private val startDir: File? = null,
    private val romPicker: Boolean = true,
) {
    private class Entry(val name: String, val file: File?, val dir: Boolean, val special: Int = 0) {
        var picture: File? = null
        var played = 0L
    }

    companion object {
        private const val UP = 1
        private const val INFO = 3
        private val IMAGE_EXT = setOf("png", "jpg", "jpeg", "webp", "gif", "bmp")
        private val IMAGE_DIRS = listOf("images", "covers", "boxart", "screenshots", "media")
        private val cache = object : LruCache<String, Bitmap>(24 * 1024 * 1024) {
            override fun sizeOf(key: String, value: Bitmap) = value.byteCount
        }
        private val loader = Executors.newSingleThreadExecutor()

        /** Where screenshots of played games are kept. */
        fun shotDir(ctx: Context) = File(ctx.filesDir, "shots").apply { mkdirs() }
        fun shotFile(ctx: Context, game: File) = File(shotDir(ctx), game.name + ".png")

        /** Remember a game's last-played time (for sorting). */
        fun markPlayed(ctx: Context, game: File) =
            ctx.getSharedPreferences("played", Context.MODE_PRIVATE).edit()
                .putLong(game.absolutePath, System.currentTimeMillis()).apply()

        /** Forget a cached picture (after taking a new screenshot). */
        fun invalidate(file: File) { cache.remove(file.absolutePath) }
    }

    private val gamesMode = pickTitle == null
    private val ui = Handler(Looper.getMainLooper())
    private val dp = activity.resources.displayMetrics.density
    private var family = startFamily
    private var dialog: AlertDialog? = null
    private val entries = ArrayList<Entry>()
    private lateinit var grid: GridView
    private lateinit var adapter: BaseAdapter
    private lateinit var title: TextView
    private lateinit var path: TextView
    private lateinit var viewButton: Button
    private lateinit var sortButton: Button
    private lateinit var artButton: Button
    private lateinit var importButton: Button
    private var loadToken = 0
    private var gridMode = prefs.browserGrid
    private var byRecent = prefs.browserRecent
    private var columns = 1
    /** Folder being shown; null = the list of storage volumes. */
    private var dir: File? = null

    /** Storage volumes (internal storage, SD cards, USB) with their names. */
    private fun volumes(): List<Pair<String, File>> {
        // Play edition: only Kilobyte's own folder
        if (BuildConfig.PLAY) return listOf(Product.NAME to Storage.root)
        val out = ArrayList<Pair<String, File>>()
        try {
            val sm = activity.getSystemService(StorageManager::class.java)
            for (v in sm.storageVolumes) {
                val d = v.directory ?: continue
                out += v.getDescription(activity) to d
            }
        } catch (e: Exception) {
        }
        if (out.isEmpty()) out += "Storage" to File("/storage/emulated/0")
        return out
    }

    private fun px(v: Float) = (v * dp).toInt()
    /** Views in the browser take their text colours from the app look. */
    private val tctx: Context by lazy { AppLook.themed(activity) }

    fun show() {
        val ctx = tctx
        val root = LinearLayout(ctx).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(px(12f), px(8f), px(12f), 0)
        }

        // Games mode shows only the running computer's games; change computer from the Computer menu.

        val head = LinearLayout(ctx).apply { orientation = LinearLayout.HORIZONTAL; gravity = Gravity.CENTER_VERTICAL }
        val titles = LinearLayout(ctx).apply { orientation = LinearLayout.VERTICAL }
        title = TextView(ctx).apply {
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 16f)
            setTypeface(typeface, Typeface.BOLD)
            setPadding(0, px(6f), 0, 0)
        }
        path = TextView(ctx).apply {
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 12f)
            alpha = 0.7f
            setSingleLine(true)
            ellipsize = android.text.TextUtils.TruncateAt.START
        }
        titles.addView(title); titles.addView(path)
        head.addView(titles, LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f))
        viewButton = Button(ctx).apply { isAllCaps = false; isFocusable = false; setOnClickListener { toggleView() } }
        sortButton = Button(ctx).apply { isAllCaps = false; isFocusable = false; setOnClickListener { toggleSort() } }
        artButton = Button(ctx).apply { text = "🖼 Box art"; isAllCaps = false; isFocusable = false; setOnClickListener { downloadBoxArt() } }
        importButton = Button(ctx).apply {
            text = "📥 Import"; isAllCaps = false; isFocusable = false
            setOnClickListener {
                val into = dir ?: Storage.root
                (activity as? MainActivity)?.importFiles(into) { n -> if (n > 0) openDir(dir, null) }
            }
        }
        if (gamesMode) { if (BuildConfig.PLAY) head.addView(importButton); head.addView(artButton); head.addView(sortButton); head.addView(viewButton) }
        else if (BuildConfig.PLAY) head.addView(importButton)
        root.addView(head)

        grid = GridView(ctx).apply {
            isFocusable = true
            choiceMode = AbsListView.CHOICE_MODE_SINGLE
            stretchMode = GridView.STRETCH_COLUMN_WIDTH
            verticalSpacing = px(6f)
            horizontalSpacing = px(6f)
            setOnItemClickListener { _, _, pos, _ -> activate(pos) }
            setOnItemLongClickListener { _, _, pos, _ -> itemMenu(pos) }
        }
        adapter = object : BaseAdapter() {
            override fun getCount() = entries.size
            override fun getItem(position: Int) = entries[position]
            override fun getItemId(position: Int) = position.toLong()
            override fun getView(position: Int, convertView: View?, parent: ViewGroup): View =
                if (gridMode && gamesMode) tileView(position, convertView) else rowView(position, convertView)
            override fun getViewTypeCount() = 2
            override fun getItemViewType(position: Int) = if (gridMode && gamesMode) 1 else 0
        }
        grid.adapter = adapter
        val h = (ctx.resources.displayMetrics.heightPixels * 0.58f).toInt()
        root.addView(grid, LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, h))

        root.addView(TextView(ctx).apply {
            text = if (gamesMode) "A open · B back · L/R page · X use folder · Y view · Select sort · Start (or hold) game menu"
                   else if (romPicker) "A choose · B back · L1/R1 page · X use every file in this folder"
                   else "A choose · B back · L1/R1 page"
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 11f)
            alpha = 0.6f
            gravity = Gravity.CENTER
            setPadding(0, px(4f), 0, px(4f))
        })

        val builder = AlertDialog.Builder(activity, AppLook.current.style)
            .setView(root)
            .setNegativeButton("Close", null)
        if (gamesMode || romPicker) builder.setPositiveButton("Use this folder", null)
        val d = present(builder)
        dialog = d
        d.window?.setLayout((ctx.resources.displayMetrics.widthPixels * 0.94f).toInt(), ViewGroup.LayoutParams.WRAP_CONTENT)
        // Handle the button ourselves so the dialog stays open after setting a games folder.
        d.getButton(AlertDialog.BUTTON_POSITIVE)?.setOnClickListener { useFolder() }
        d.setOnKeyListener { _, code, ev -> onKey(code, ev) }
        applyViewMode()
        if (gamesMode) switchFamily(family) else {
            title.text = pickTitle
            val start = startDir?.takeIf { it.isDirectory }
                ?: prefs.romFolder.takeIf { it.isNotEmpty() && romPicker }?.let { File(it) }?.takeIf { it.isDirectory }
                ?: if (BuildConfig.PLAY) File(Storage.root, "ROMs").apply { mkdirs() } else null
            openDir(start, null)
        }
    }

    // ------------------------------------------------------------ item views

    private fun rowView(position: Int, convertView: View?): View {
        val row = (convertView as? LinearLayout) ?: LinearLayout(tctx).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            minimumHeight = px(44f)
            setPadding(px(6f), px(2f), px(6f), px(2f))
            addView(ImageView(tctx).apply { scaleType = ImageView.ScaleType.FIT_CENTER },
                LinearLayout.LayoutParams(px(52f), px(56f)).apply { rightMargin = px(10f) })
            addView(TextView(tctx).apply {
                setTextSize(TypedValue.COMPLEX_UNIT_SP, 16f)
                setSingleLine(true)
                ellipsize = android.text.TextUtils.TruncateAt.END
            }, LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f))
        }
        val e = entries[position]
        val img = row.getChildAt(0) as ImageView
        val text = row.getChildAt(1) as TextView
        text.text = if (e.dir && e.special == 0) "📁  " + e.name else e.name
        text.setTypeface(null, if (e.dir || e.special != 0) Typeface.BOLD else Typeface.NORMAL)
        val showPics = gamesMode && dir != null && entries.any { !it.dir && it.special == 0 }
        img.visibility = if (showPics) View.VISIBLE else View.GONE
        if (showPics) bindPicture(img, e)
        row.background = selectorBackground()
        return row
    }

    private fun tileView(position: Int, convertView: View?): View {
        val tile = (convertView as? LinearLayout) ?: LinearLayout(tctx).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(px(4f), px(4f), px(4f), px(4f))
            val frame = FrameLayout(tctx)
            // Tall enough for box art; screenshots fit inside it uncropped.
            frame.addView(ImageView(tctx).apply { scaleType = ImageView.ScaleType.FIT_CENTER },
                FrameLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT))
            frame.addView(TextView(tctx).apply {
                gravity = Gravity.CENTER
                setTextSize(TypedValue.COMPLEX_UNIT_SP, 26f)
            }, FrameLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT))
            addView(frame, LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, px(180f)))
            addView(TextView(tctx).apply {
                setTextSize(TypedValue.COMPLEX_UNIT_SP, 13f)
                maxLines = 2
                ellipsize = android.text.TextUtils.TruncateAt.END
                gravity = Gravity.CENTER_HORIZONTAL
                setPadding(0, px(3f), 0, 0)
            })
        }
        val e = entries[position]
        val frame = tile.getChildAt(0) as FrameLayout
        val img = frame.getChildAt(0) as ImageView
        val badge = frame.getChildAt(1) as TextView
        val label = tile.getChildAt(1) as TextView
        label.text = e.name
        label.setTypeface(null, if (e.dir || e.special != 0) Typeface.BOLD else Typeface.NORMAL)
        frame.background = GradientDrawable().apply { setColor(if (AppLook.current.light) 0x22000000 else 0x33FFFFFF); cornerRadius = px(4f).toFloat() }
        badge.text = when {
            e.special == UP -> "⬆"
            e.special != 0 -> ""
            e.dir -> if (dir == null) "💾" else ""
            else -> ""
        }
        badge.setTextSize(TypedValue.COMPLEX_UNIT_SP, if (e.dir || e.special == UP) 34f else 18f)
        if (e.dir && e.special == 0 && e.file != null && dir != null) {
            frame.background = null
            bindFolder(img, e.file)
        } else bindPicture(img, e)
        tile.background = selectorBackground()
        return tile
    }

    /** Highlight for the selected item (the dialog theme's own is faint in a grid). */
    private fun selectorBackground() = android.graphics.drawable.StateListDrawable().apply {
        val on = GradientDrawable().apply { setColor(0x5566AAFF); cornerRadius = px(6f).toFloat() }
        addState(intArrayOf(android.R.attr.state_activated), on)
        addState(intArrayOf(android.R.attr.state_selected), on)
        addState(intArrayOf(), android.graphics.drawable.ColorDrawable(Color.TRANSPARENT))
    }

    private fun bindPicture(img: ImageView, e: Entry) {
        val pic = e.picture
        img.tag = pic?.absolutePath
        if (pic == null) {
            val f = e.file
            if (gamesMode && !e.dir && e.special == 0 && f != null) bindMediaArt(img, f) else img.setImageDrawable(null)
            return
        }
        val cached = cache.get(pic.absolutePath)
        if (cached != null) { img.setImageBitmap(cached); return }
        img.setImageDrawable(null)
        val key = pic.absolutePath
        loader.execute {
            val bmp = decodeThumb(pic) ?: return@execute
            cache.put(key, bmp)
            ui.post { if (img.tag == key) img.setImageBitmap(bmp) }
        }
    }

    /** No cover yet: a cassette, disk or cartridge with the game's name on it. */
    private fun bindMediaArt(img: ImageView, f: File) {
        val p = family
        val key = "media:" + p.family + ":" + f.absolutePath
        img.tag = key
        val cached = cache.get(key)
        if (cached != null) { img.setImageBitmap(cached); return }
        img.setImageDrawable(null)
        loader.execute {
            val bmp = try { MediaArt.draw(MediaArt.kindFor(f, p), MediaArt.cleanTitle(f.name), MediaArt.accent(p)) } catch (e: Throwable) { null } ?: return@execute
            cache.put(key, bmp)
            ui.post { if (img.tag == key) img.setImageBitmap(bmp) }
        }
    }

    /** A folder tile: a drawn folder with the covers of up to three of its games peeking out. */
    private fun bindFolder(img: ImageView, f: File) {
        val p = family
        val key = "folder:" + p.family + ":" + f.absolutePath
        img.tag = key
        val cached = cache.get(key)
        if (cached != null) { img.setImageBitmap(cached); return }
        img.setImageDrawable(null)
        loader.execute {
            val bmp = try { drawFolder(f, p.fileTypes + "zip") } catch (e: Throwable) { null } ?: return@execute
            cache.put(key, bmp)
            ui.post { if (img.tag == key) img.setImageBitmap(bmp) }
        }
    }

    private fun drawFolder(f: File, types: Set<String>): Bitmap {
        val files = f.listFiles()?.filter { !it.name.startsWith(".") } ?: emptyList()
        val games = files.filter { it.isFile && it.name.substringAfterLast('.', "").lowercase() in types }.sortedBy { it.name.lowercase() }
        val subdirs = files.count { it.isDirectory && IMAGE_DIRS.none { n -> n.equals(it.name, true) } }
        val pictures = HashMap<String, File>()
        val places = listOf(f) + files.filter { it.isDirectory && IMAGE_DIRS.any { n -> n.equals(it.name, true) } }
        for (place in places.reversed()) place.listFiles()?.forEach { pf ->
            if (pf.isFile && pf.name.substringAfterLast('.', "").lowercase() in IMAGE_EXT)
                pictures[pf.name.substringBeforeLast('.').lowercase()] = pf
        }
        // Covers where there are some, else the games' cassettes and disks.
        val withCovers = games.filter { pictures.containsKey(it.name.substringBeforeLast('.').lowercase()) }
        val covers = (withCovers + games.filter { it !in withCovers }).take(3).mapNotNull { g ->
            pictures[g.name.substringBeforeLast('.').lowercase()]?.let { decodeThumb(it) }
                ?: try { MediaArt.draw(MediaArt.kindFor(g, family), MediaArt.cleanTitle(g.name), MediaArt.accent(family)) } catch (e: Throwable) { null }
        }

        val w = 300; val h = 360
        val bmp = Bitmap.createBitmap(w, h, Bitmap.Config.ARGB_8888)
        val cv = android.graphics.Canvas(bmp)
        val paint = android.graphics.Paint(android.graphics.Paint.ANTI_ALIAS_FLAG or android.graphics.Paint.FILTER_BITMAP_FLAG)
        val top = 70f; val bottom = 340f; val left = 14f; val right = w - 14f
        // Back of the folder, with its tab.
        paint.shader = android.graphics.LinearGradient(0f, top, 0f, bottom, 0xFFB86A12.toInt(), 0xFF7A420A.toInt(), android.graphics.Shader.TileMode.CLAMP)
        val back = android.graphics.Path().apply {
            addRoundRect(android.graphics.RectF(left, top, right, bottom), 18f, 18f, android.graphics.Path.Direction.CW)
            addRoundRect(android.graphics.RectF(left, top - 26f, left + 120f, top + 20f), 14f, 14f, android.graphics.Path.Direction.CW)
        }
        cv.drawPath(back, paint)
        paint.shader = null
        // Covers fanned out inside it.
        val angles = when (covers.size) { 1 -> listOf(0f); 2 -> listOf(-7f, 7f); else -> listOf(-10f, 0f, 10f) }
        for ((i, b) in covers.withIndex()) {
            val ch = 210f
            val cw = (b.width * ch / b.height).coerceAtMost(170f)
            val cx = w / 2f + (i - (covers.size - 1) / 2f) * 58f
            cv.save()
            cv.rotate(angles[i], cx, top + 30f + ch)
            val dst = android.graphics.RectF(cx - cw / 2, top + 22f, cx + cw / 2, top + 22f + ch)
            paint.color = 0x66000000
            cv.drawRect(android.graphics.RectF(dst.left + 4f, dst.top + 4f, dst.right + 4f, dst.bottom + 4f), paint)
            cv.drawBitmap(b, null, dst, paint)
            cv.restore()
        }
        if (covers.isEmpty()) {
            // A sheet of paper peeking out.
            paint.color = 0xFFEDE6D6.toInt()
            cv.drawRoundRect(android.graphics.RectF(left + 24f, top + 18f, right - 24f, top + 180f), 8f, 8f, paint)
        }
        // Front of the folder.
        val frontTop = 190f
        paint.shader = android.graphics.LinearGradient(0f, frontTop, 0f, bottom, 0xFFF6B444.toInt(), 0xFFD9851C.toInt(), android.graphics.Shader.TileMode.CLAMP)
        cv.drawRoundRect(android.graphics.RectF(left, frontTop, right, bottom), 18f, 18f, paint)
        paint.shader = null
        paint.color = 0x55FFFFFF
        cv.drawRect(left + 18f, frontTop + 6f, right - 18f, frontTop + 9f, paint)
        // How much is inside.
        val label = when {
            games.isNotEmpty() -> "${games.size} game" + if (games.size == 1) "" else "s"
            subdirs > 0 -> "$subdirs folder" + if (subdirs == 1) "" else "s"
            else -> "empty"
        }
        paint.color = 0xCC3B2208.toInt()
        paint.textSize = 34f
        paint.typeface = Typeface.DEFAULT_BOLD
        paint.textAlign = android.graphics.Paint.Align.CENTER
        cv.drawText(label, w / 2f, bottom - 40f, paint)
        return bmp
    }

    private fun decodeThumb(f: File): Bitmap? = try {
        val o = BitmapFactory.Options().apply { inJustDecodeBounds = true }
        BitmapFactory.decodeFile(f.absolutePath, o)
        var sample = 1
        while (o.outWidth / (sample * 2) >= 300 && o.outHeight / (sample * 2) >= 360) sample *= 2
        BitmapFactory.decodeFile(f.absolutePath, BitmapFactory.Options().apply { inSampleSize = sample })
    } catch (e: Throwable) { null }

    // ------------------------------------------------------------ view options

    private fun applyViewMode() {
        val grid2 = gridMode && gamesMode
        columns = if (grid2) ((activity.resources.displayMetrics.widthPixels * 0.94f - px(24f)) / px(150f)).toInt().coerceIn(2, 8) else 1
        grid.numColumns = columns
        viewButton.text = if (gridMode) "▦ Grid" else "☰ List"
        sortButton.text = if (byRecent) "⏱ Recent" else "A–Z"
        adapter.notifyDataSetChanged()
    }

    private fun toggleView() {
        val pos = current()
        gridMode = !gridMode
        prefs.browserGrid = gridMode
        applyViewMode()
        grid.post { if (entries.isNotEmpty()) select(pos.coerceIn(0, entries.size - 1)) }
    }

    private fun toggleSort() {
        val name = entries.getOrNull(current())?.name
        byRecent = !byRecent
        prefs.browserRecent = byRecent
        applyViewMode()
        val shown = ArrayList(entries)
        sortEntries(shown)
        showEntries(shown, shown.indexOfFirst { it.name == name }.coerceAtLeast(0))
    }

    private fun sortEntries(list: MutableList<Entry>) {
        val head = list.filter { it.special != 0 }
        val dirs = list.filter { it.special == 0 && it.dir }.sortedBy { it.name.lowercase() }
        val files = list.filter { it.special == 0 && !it.dir }.let { fs ->
            if (byRecent) fs.sortedWith(compareByDescending<Entry> { it.played }.thenBy { it.name.lowercase() })
            else fs.sortedBy { it.name.lowercase() }
        }
        list.clear(); list += head; list += dirs; list += files
    }

    // ------------------------------------------------------------ controls

    private fun onKey(code: Int, ev: KeyEvent): Boolean {
        val handled = when (code) {
            KeyEvent.KEYCODE_BUTTON_B, KeyEvent.KEYCODE_BACK, KeyEvent.KEYCODE_ESCAPE,
            KeyEvent.KEYCODE_BUTTON_L1, KeyEvent.KEYCODE_PAGE_UP,
            KeyEvent.KEYCODE_BUTTON_R1, KeyEvent.KEYCODE_PAGE_DOWN,
            KeyEvent.KEYCODE_BUTTON_X, KeyEvent.KEYCODE_BUTTON_A,
            KeyEvent.KEYCODE_BUTTON_Y, KeyEvent.KEYCODE_BUTTON_SELECT,
            KeyEvent.KEYCODE_BUTTON_START, KeyEvent.KEYCODE_MENU -> true
            else -> false
        }
        if (!handled) return false
        // A on one of the dialog's buttons should press that button.
        if (code == KeyEvent.KEYCODE_BUTTON_A && !grid.hasFocus()) return false
        val repeatable = code == KeyEvent.KEYCODE_BUTTON_L1 || code == KeyEvent.KEYCODE_BUTTON_R1
        if (ev.action != KeyEvent.ACTION_DOWN || (ev.repeatCount > 0 && !repeatable)) return true
        val page = if (columns > 1) columns * 2 else 8
        when (code) {
            KeyEvent.KEYCODE_BUTTON_B, KeyEvent.KEYCODE_BACK, KeyEvent.KEYCODE_ESCAPE ->
                if (dir != null) goUp() else dialog?.dismiss()
            KeyEvent.KEYCODE_BUTTON_L1, KeyEvent.KEYCODE_PAGE_UP -> moveBy(-page)
            KeyEvent.KEYCODE_BUTTON_R1, KeyEvent.KEYCODE_PAGE_DOWN -> moveBy(page)
            KeyEvent.KEYCODE_BUTTON_X -> if (gamesMode || romPicker) useFolder()
            KeyEvent.KEYCODE_BUTTON_Y -> if (gamesMode) toggleView()
            KeyEvent.KEYCODE_BUTTON_SELECT -> if (gamesMode) toggleSort()
            KeyEvent.KEYCODE_BUTTON_A -> { val pos = current(); if (pos >= 0) activate(pos) }
            KeyEvent.KEYCODE_BUTTON_START, KeyEvent.KEYCODE_MENU -> { val pos = current(); if (pos >= 0) itemMenu(pos) }
        }
        return true
    }

    // ------------------------------------------------------------ game menu

    /** Long press (or Start) on a game: things to do with it. */
    private fun itemMenu(pos: Int): Boolean {
        val e = entries.getOrNull(pos) ?: return false
        val f = e.file ?: return false
        if (!gamesMode || e.special != 0) return false
        select(pos)
        if (e.dir) {
            if (dir == null) return false
            present(AlertDialog.Builder(activity, AppLook.current.style)
                .setTitle(e.name)
                .setItems(arrayOf("📥  Gather the games from its sub-folders into it…")) { _, _ -> confirmGather(f) }
                .setNegativeButton("Cancel", null))
            return true
        }
        val items = ArrayList<Pair<String, () -> Unit>>()
        items += "🖼  Choose a picture for the cover…" to { pickCoverFile(f) }
        BoxArt.systemFor(family)?.let { sys -> items += "🔎  Find the cover in the box art pack…" to { searchPack(f, sys) } }
        if (coverFiles(f).isNotEmpty()) items += "✖  Remove the cover" to { removeCover(f) }
        present(AlertDialog.Builder(activity, AppLook.current.style)
            .setTitle(e.name)
            .setItems(items.map { it.first }.toTypedArray()) { _, i -> items[i].second() }
            .setNegativeButton("Cancel", null))
        return true
    }

    private fun confirmGather(folder: File) {
        val p = family
        present(AlertDialog.Builder(activity, AppLook.current.style)
            .setTitle("Gather games into ${folder.name}?")
            .setMessage("Every ${p.familyName} game in the folders inside ${folder.name} (however deep) is moved into " +
                "${folder.name} itself, with its picture if it has one. Games with the same name get a number " +
                "added; exact copies are only kept once. Folders left empty are removed; anything else stays where it is.")
            .setPositiveButton("Gather") { _, _ -> gather(folder, p) }
            .setNegativeButton("Cancel", null))
    }

    /** Move every game below `folder` up into it. */
    private fun gather(folder: File, p: MachineProfile) {
        val types = p.fileTypes + "zip"
        toast("Gathering ${p.familyName} games into ${folder.name}…")
        Thread {
            var moved = 0; var dupes = 0; var failed = 0
            val folders = HashSet<File>()
            fun sameContent(a: File, b: File): Boolean {
                if (a.length() != b.length()) return false
                a.inputStream().buffered().use { x -> b.inputStream().buffered().use { y ->
                    while (true) { val i = x.read(); if (i != y.read()) return false; if (i < 0) return true }
                } }
                @Suppress("UNREACHABLE_CODE") return true
            }
            fun moveInto(f: File): Boolean {
                var dest = File(folder, f.name)
                if (dest.exists()) {
                    if (sameContent(f, dest)) { f.delete(); dupes++; return true }
                    val base = f.name.substringBeforeLast('.'); val ext = f.name.substringAfterLast('.', "")
                    var n = 2
                    while (dest.exists()) { dest = File(folder, "$base ($n)" + if (ext.isNotEmpty()) ".$ext" else ""); n++ }
                }
                if (f.renameTo(dest)) return true
                return try { f.copyTo(dest); f.delete(); true } catch (e: Exception) { dest.delete(); false }
            }
            fun walk(d: File) {
                val files = d.listFiles() ?: return
                for (sub in files.filter { it.isDirectory }) walk(sub)
                if (d == folder) return
                val games = files.filter { it.isFile && it.name.substringAfterLast('.', "").lowercase() in types }
                if (games.isEmpty()) return
                folders += d
                for (g in games) {
                    val base = g.name.substringBeforeLast('.').lowercase()
                    // Its picture: beside it, or in an images folder beside it.
                    val pic = (listOf(d) + IMAGE_DIRS.map { File(d, it) }).asSequence().mapNotNull { pd ->
                        pd.listFiles()?.firstOrNull { it.isFile && it.name.substringBeforeLast('.').lowercase() == base &&
                            it.name.substringAfterLast('.', "").lowercase() in IMAGE_EXT }
                    }.firstOrNull()
                    val before = File(folder, g.name)
                    val existed = before.exists()
                    if (moveInto(g)) {
                        moved++
                        if (pic != null && !existed) {
                            val artDir = File(folder, "boxart").apply { mkdirs() }
                            val dest = File(artDir, g.name.substringBeforeLast('.') + "." + pic.name.substringAfterLast('.'))
                            if (!dest.exists() && !pic.renameTo(dest)) try { pic.copyTo(dest); pic.delete() } catch (_: Exception) {}
                        }
                    } else failed++
                }
            }
            // Files that make a folder look full but mean nothing: hidden files, Windows/Mac leftovers.
            fun junk(f: File) = f.isFile && (f.name.startsWith(".") || f.name.equals("Thumbs.db", true) ||
                f.name.equals("desktop.ini", true))
            fun prune(d: File) {
                d.listFiles()?.filter { it.isDirectory }?.forEach { prune(it) }
                if (d == folder) return
                val left = d.listFiles() ?: return
                if (left.all { junk(it) }) { left.forEach { it.delete() }; d.delete() }
            }
            try { walk(folder); prune(folder) } catch (e: Exception) { failed++ }
            ui.post {
                toast("Moved ${moved - dupes} games from ${folders.size} folders into ${folder.name}" +
                    (if (dupes > 0) " ($dupes exact copies skipped)" else "") +
                    (if (failed > 0) " — $failed couldn't be moved" else ""))
                cache.evictAll()
                if (dir != null) openDir(dir, folder.name)
            }
        }.start()
    }

    /** Pictures that would be shown for a game: beside it, or in an images folder beside it. */
    private fun coverFiles(game: File): List<File> {
        val folder = game.parentFile ?: return emptyList()
        val base = game.name.substringBeforeLast('.').lowercase()
        val places = listOf(folder) + IMAGE_DIRS.map { File(folder, it) }.filter { it.isDirectory } +
            (folder.listFiles()?.filter { it.isDirectory && IMAGE_DIRS.any { n -> n.equals(it.name, true) } } ?: emptyList())
        return places.distinct().flatMap { d ->
            d.listFiles()?.filter { it.isFile && it.name.substringBeforeLast('.').lowercase() == base &&
                it.name.substringAfterLast('.', "").lowercase() in IMAGE_EXT } ?: emptyList()
        }.distinct()
    }

    /** Make `write` the game's cover: boxart/<game>.jpg, replacing any other picture for it. */
    private fun setCover(game: File, write: (File) -> Unit) {
        Thread {
            var err: String? = null
            try {
                val dest = File(File(game.parentFile, "boxart"), game.name.substringBeforeLast('.') + ".jpg")
                dest.parentFile?.mkdirs()
                val tmp = File(dest.parentFile, ".new-cover.jpg")
                write(tmp)
                for (old in coverFiles(game)) { invalidate(old); old.delete() }
                if (!tmp.renameTo(dest)) { tmp.copyTo(dest, overwrite = true); tmp.delete() }
                invalidate(dest)
            } catch (e: Exception) {
                err = e.message ?: e.toString()
            }
            ui.post {
                if (err != null) toast("Couldn't set the cover: $err")
                cache.evictAll()
                if (dir != null && dir == game.parentFile) openDir(dir, game.name)
            }
        }.start()
    }

    private fun pickCoverFile(game: File) {
        val start = listOf(android.os.Environment.DIRECTORY_PICTURES, android.os.Environment.DIRECTORY_DOWNLOADS)
            .map { android.os.Environment.getExternalStoragePublicDirectory(it) }
            .firstOrNull { d -> d.listFiles()?.any { it.isFile && it.name.substringAfterLast('.', "").lowercase() in IMAGE_EXT } == true }
            ?: android.os.Environment.getExternalStoragePublicDirectory(android.os.Environment.DIRECTORY_DOWNLOADS)
        val startAt = if (BuildConfig.PLAY) (game.parentFile ?: Storage.root) else start
        FileBrowser(activity, prefs, family, present, pickTitle = "Picture for ${game.name}",
            pickTypes = IMAGE_EXT, startDir = startAt, romPicker = false,
            onPick = pick@{ files ->
                val pic = files.firstOrNull() ?: return@pick
                setCover(game) { out ->
                    // Re-encode (any image type), no bigger than a cover needs to be.
                    val o = BitmapFactory.Options().apply { inJustDecodeBounds = true }
                    BitmapFactory.decodeFile(pic.absolutePath, o)
                    var sample = 1
                    while (o.outWidth / (sample * 2) >= 600 && o.outHeight / (sample * 2) >= 600) sample *= 2
                    val bmp = BitmapFactory.decodeFile(pic.absolutePath, BitmapFactory.Options().apply { inSampleSize = sample })
                        ?: throw java.io.IOException("that picture can't be read")
                    out.outputStream().use { bmp.compress(Bitmap.CompressFormat.JPEG, 90, it) }
                }
            }).show()
    }

    private fun removeCover(game: File) {
        val files = coverFiles(game)
        if (files.isEmpty()) return
        present(AlertDialog.Builder(activity, AppLook.current.style)
            .setTitle("Remove the cover?")
            .setMessage("This deletes:\n" + files.joinToString("\n") { it.parentFile?.name + "/" + it.name } +
                "\n\nThe last screenshot is shown instead, if there is one.")
            .setPositiveButton("Delete") { _, _ ->
                files.forEach { invalidate(it); it.delete() }
                openDir(dir, game.name)
            }
            .setNegativeButton("Cancel", null))
    }

    /** Search the computer's box art pack by name and pick a cover from it. */
    private fun searchPack(game: File, sys: String) {
        val p = family
        if (!BoxArt.libraryComplete(sys)) toast("Downloading the ${p.familyName} box art pack to the device — this only happens once")
        Thread {
            val names = try { BoxArt.library(sys, false) { _, _ -> }; BoxArt.allNames(sys).sortedBy { it.lowercase() } }
                        catch (e: Exception) { ui.post { toast("Can't get the box art pack: ${e.message}") }; return@Thread }
            val keys = names.map { it.lowercase().replace(Regex("[^a-z0-9]"), "") }
            ui.post { showPackSearch(game, sys, names, keys) }
        }.start()
    }

    private fun showPackSearch(game: File, sys: String, names: List<String>, keys: List<String>) {
        val ctx = tctx
        val box = LinearLayout(ctx).apply { orientation = LinearLayout.VERTICAL; setPadding(px(12f), px(8f), px(12f), 0) }
        val query = EditText(ctx).apply {
            setSingleLine(true)
            hint = "Part of the title"
            setText(BoxArt.words(game.name).joinToString(" "))
            setSelection(text.length)
        }
        box.addView(query)
        val count = TextView(ctx).apply { setTextSize(TypedValue.COMPLEX_UNIT_SP, 12f); alpha = 0.7f }
        box.addView(count)
        val shown = ArrayList<String>()
        val dirLib = BoxArt.libraryDir(sys)
        val list = ListView(ctx)
        val listAdapter = object : BaseAdapter() {
            override fun getCount() = shown.size
            override fun getItem(position: Int) = shown[position]
            override fun getItemId(position: Int) = position.toLong()
            override fun getView(position: Int, convertView: View?, parent: ViewGroup): View {
                val row = (convertView as? LinearLayout) ?: LinearLayout(ctx).apply {
                    orientation = LinearLayout.HORIZONTAL
                    gravity = Gravity.CENTER_VERTICAL
                    setPadding(px(4f), px(3f), px(4f), px(3f))
                    addView(ImageView(ctx).apply { scaleType = ImageView.ScaleType.FIT_CENTER },
                        LinearLayout.LayoutParams(px(60f), px(76f)).apply { rightMargin = px(10f) })
                    addView(TextView(ctx).apply { setTextSize(TypedValue.COMPLEX_UNIT_SP, 15f) },
                        LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f))
                }
                val n = shown[position]
                (row.getChildAt(1) as TextView).text = n.substringBeforeLast('.')
                val img = row.getChildAt(0) as ImageView
                val e = Entry(n, null, false).apply { picture = File(dirLib, n) }
                bindPicture(img, e)
                return row
            }
        }
        list.adapter = listAdapter
        box.addView(list, LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT,
            (ctx.resources.displayMetrics.heightPixels * 0.5f).toInt()))
        fun refresh() {
            val q = query.text.toString().lowercase().split(Regex("[^a-z0-9]+")).filter { it.isNotEmpty() }
            shown.clear()
            if (q.isNotEmpty()) for (i in names.indices) if (q.all { keys[i].contains(it) }) shown += names[i]
            count.text = when {
                q.isEmpty() -> "Type part of the game's name"
                shown.isEmpty() -> "No covers match — try fewer words"
                else -> "${shown.size} cover" + (if (shown.size == 1) "" else "s") + " — tap one to use it"
            }
            if (shown.size > 200) { shown.subList(200, shown.size).clear() }
            listAdapter.notifyDataSetChanged()
        }
        query.addTextChangedListener(object : android.text.TextWatcher {
            override fun afterTextChanged(s: android.text.Editable?) = refresh()
            override fun beforeTextChanged(s: CharSequence?, a: Int, b: Int, c: Int) {}
            override fun onTextChanged(s: CharSequence?, a: Int, b: Int, c: Int) {}
        })
        refresh()
        // Nothing found from the full name: start from its first word.
        if (shown.isEmpty()) BoxArt.words(game.name).firstOrNull()?.let { query.setText(it); query.setSelection(it.length) }
        val d = present(AlertDialog.Builder(ctx, AppLook.current.style)
            .setTitle("Cover for ${game.name}")
            .setView(box)
            .setNegativeButton("Cancel", null))
        d.window?.setLayout((ctx.resources.displayMetrics.widthPixels * 0.9f).toInt(), ViewGroup.LayoutParams.WRAP_CONTENT)
        list.setOnItemClickListener { _, _, pos, _ ->
            val n = shown.getOrNull(pos) ?: return@setOnItemClickListener
            d.dismiss()
            setCover(game) { out -> File(dirLib, n).copyTo(out, overwrite = true) }
        }
    }

    // ------------------------------------------------------------ box art

    private var artRunning = false

    /** Fetch box art for the games in this folder that have no picture of their own yet. */
    private fun downloadBoxArt() {
        if (artRunning) return
        val folder = dir ?: run { toast("Open a games folder first"); return }
        val p = family
        val system = BoxArt.systemFor(p) ?: run { toast("There's no box art collection for the ${p.familyName} yet"); return }
        val shots = File(activity.filesDir, "shots").absolutePath
        val all = entries.filter { it.special == 0 && !it.dir && it.file != null }
        // Games with no picture, only a screenshot, or a picture that can't be shown.
        val games = all.filter { e -> e.picture.let { it == null || it.absolutePath.startsWith(shots) || !readable(it) } }.mapNotNull { it.file }
        if (games.isEmpty()) {
            if (all.isEmpty()) { toast("There are no games in this folder"); return }
            AlertDialog.Builder(activity, AppLook.current.style)
                .setMessage("Every game here already has a picture. Look up box art for all ${all.size} again, replacing the ones in the boxart folder?")
                .setPositiveButton("Look up again") { _, _ -> fetchBoxArt(folder, p, system, all.mapNotNull { it.file }) }
                .setNegativeButton("Cancel", null)
                .show()
            return
        }
        fetchBoxArt(folder, p, system, games)
    }

    private fun readable(f: File): Boolean {
        if (!f.exists() || f.length() == 0L) return false
        val o = BitmapFactory.Options().apply { inJustDecodeBounds = true }
        BitmapFactory.decodeFile(f.absolutePath, o)
        return o.outWidth > 0 && o.outHeight > 0
    }

    private fun fetchBoxArt(folder: File, p: MachineProfile, system: String, games: List<File>) {
        artRunning = true
        artButton.text = "🖼 …"
        Thread {
            var found = 0
            var error: String? = null
            try {
                val progress = { d: Int, t: Int -> ui.post { if (family === p) artButton.text = if (t > 0) "🖼 $d/$t MB" else "🖼 $d MB" }; Unit }
                if (!BoxArt.libraryComplete(system)) ui.post {
                    toast("Downloading the ${p.familyName} box art pack to the device — this only happens once")
                }
                var names = BoxArt.library(system, false, progress)
                var index = BoxArt.Index(names, BoxArt.allNames(system))
                val unmatched = ArrayList<File>()
                fun matchAll(list: List<File>) {
                    for ((i, g) in list.withIndex()) {
                        ui.post { if (family === p) artButton.text = "🖼 ${i + 1}/${list.size}" }
                        val art = BoxArt.bestMatch(g.name, index)
                        if (art == null) { unmatched += g; continue }
                        try { BoxArt.copyTo(system, art, g); found++ } catch (e: Exception) { error = e.message }
                    }
                }
                matchAll(games)
                if (unmatched.isNotEmpty()) {
                    // Nothing on the device for some games: see if the live collection has new covers.
                    val again = ArrayList(unmatched)
                    unmatched.clear()
                    val fresh = BoxArt.library(system, true, progress)
                    if (fresh.size != names.size) { names = fresh; index = BoxArt.Index(names, BoxArt.allNames(system)); matchAll(again) } else unmatched.addAll(again)
                }
                // A list of the games with no cover, to see why they were missed.
                try {
                    val log = File(Storage.root, "boxart-missed-$system.txt")
                    log.parentFile?.mkdirs()
                    if (unmatched.isEmpty()) log.delete()
                    else log.writeText(unmatched.joinToString("\n") { it.name } + "\n")
                } catch (_: Exception) {
                }
            } catch (e: Throwable) {
                error = "can't download the box art pack: $e"
                // The whole story, for working out what went wrong.
                try {
                    val log = File(Storage.root, "boxart-error.txt")
                    log.parentFile?.mkdirs()
                    log.writeText("${java.util.Date()}\n${android.util.Log.getStackTraceString(e)}")
                    error += " (details in ${Product.FOLDER}/boxart-error.txt)"
                } catch (_: Exception) {
                }
            }
            ui.post {
                artRunning = false
                artButton.text = "🖼 Box art"
                toast("Box art found for $found of ${games.size} games" + (error?.let { " — $it" } ?: ""))
                if (dir == folder && family === p) openDir(folder, entries.getOrNull(current())?.name)
            }
        }.start()
    }

    private fun toast(s: String) = Toast.makeText(activity, s, Toast.LENGTH_LONG).show()

    private fun current() = grid.selectedItemPosition.takeIf { it >= 0 } ?: grid.checkedItemPosition

    private fun moveBy(n: Int) {
        if (entries.isEmpty()) return
        select((current().coerceAtLeast(0) + n).coerceIn(0, entries.size - 1))
    }

    private fun select(pos: Int) {
        grid.requestFocus()
        grid.setItemChecked(pos, true)
        grid.setSelection(pos)
    }

    private fun switchFamily(p: MachineProfile) {
        family = p
        var home = prefs.folder(p)
        if (BuildConfig.PLAY && (home.isEmpty() || !File(home).isDirectory)) {
            // Play edition: each computer has its folder in Kilobyte's own
            home = Storage.gamesFolder(p.familyName).absolutePath
            prefs.setFolder(p, home)
        }
        title.text = if (home.isEmpty()) "${p.familyName} games – find your games folder and press X"
                     else "${p.familyName} games"
        // Back where we were last time, else the games folder, else the storage list.
        val lastPath = prefs.browserPath(p)
        val last = File(lastPath).takeIf { lastPath.isNotEmpty() && it.isDirectory }
        val start = last ?: File(home).takeIf { home.isNotEmpty() && it.isDirectory }
        openDir(start, prefs.browserLast(p))
    }

    /** Make the folder being shown this computer's games folder (or, for files, pick them all). */
    private fun useFolder() {
        val d = dir ?: return
        if (gamesMode) {
            prefs.setFolder(family, d.absolutePath)
            prefs.setBrowserPath(family, d.absolutePath)
            title.text = "${family.familyName} games"
            Toast.makeText(activity, "${family.familyName} games folder: ${d.name}", Toast.LENGTH_SHORT).show()
        } else {
            val files = d.listFiles()?.filter { it.isFile }?.sortedBy { it.name.lowercase() } ?: emptyList()
            if (files.isEmpty()) return
            prefs.romFolder = d.absolutePath
            dialog?.dismiss()
            onPick(files)
        }
    }

    private fun goUp() {
        val d = dir ?: return
        val isVolumeRoot = volumes().any { it.second.absolutePath == d.absolutePath }
        val parent = if (isVolumeRoot) null else d.parentFile?.takeIf { it.canRead() }
        openDir(parent, d.name)
    }

    private fun activate(pos: Int) {
        val e = entries.getOrNull(pos) ?: return
        val f = e.file
        when {
            e.special == UP -> goUp()
            e.special != 0 -> {}
            e.dir -> openDir(f, null)
            f != null -> {
                dialog?.dismiss()
                if (gamesMode) {
                    prefs.setBrowserLast(family, e.name)
                    onLoad(f, family)
                } else {
                    if (romPicker) f.parentFile?.let { prefs.romFolder = it.absolutePath }
                    onPick(listOf(f))
                }
            }
        }
    }

    // ------------------------------------------------------------ listing

    private fun openDir(target: File?, selectName: String?) {
        dir = target
        if (gamesMode) prefs.setBrowserPath(family, target?.absolutePath ?: "")
        if (target == null) {
            path.text = "Storage"
            val vols = volumes()
            val sel = vols.indexOfFirst { it.second.name == selectName }.coerceAtLeast(0)
            showEntries(vols.map { Entry(it.first, it.second, true) }, sel)
            return
        }
        path.text = target.absolutePath
        showEntries(listOf(Entry("Loading…", null, false, INFO)), 0)
        val token = ++loadToken
        val p = family
        val types = if (gamesMode) p.fileTypes + "zip" else pickTypes
        val played = activity.getSharedPreferences("played", Context.MODE_PRIVATE)
        Thread {
            val found = ArrayList<Entry>()
            val files = target.listFiles()
            // Pictures beside the games: same name, here or in an images folder.
            val pictures = HashMap<String, File>()
            if (gamesMode && files != null) {
                val places = listOf(target) + IMAGE_DIRS.mapNotNull { n -> files.firstOrNull { it.isDirectory && it.name.equals(n, true) } }
                for (place in places.reversed()) {
                    place.listFiles()?.forEach { f ->
                        if (f.isFile && f.name.substringAfterLast('.', "").lowercase() in IMAGE_EXT)
                            pictures[f.name.substringBeforeLast('.').lowercase()] = f
                    }
                }
            }
            val shots = activity.filesDir.let { File(it, "shots") }
            files?.forEach { f ->
                if (f.name.startsWith(".")) return@forEach
                if (f.isDirectory) {
                    if (!(gamesMode && IMAGE_DIRS.any { it.equals(f.name, true) })) found += Entry(f.name, f, true)
                } else if (types == null || f.name.substringAfterLast('.', "").lowercase() in types) {
                    val e = Entry(f.name, f, false)
                    if (gamesMode) {
                        e.picture = pictures[f.name.substringBeforeLast('.').lowercase()]
                            ?: File(shots, f.name + ".png").takeIf { it.exists() }
                        e.played = played.getLong(f.absolutePath, 0L)
                    }
                    found += e
                }
            }
            ui.post {
                if (token != loadToken || p !== family || dir != target) return@post
                val shown = ArrayList<Entry>()
                shown += Entry("⬆ ..", null, true, UP)
                if (files == null) shown += Entry("⚠ Can't read this folder", null, false, INFO)
                else if (found.isEmpty()) shown += Entry(if (gamesMode) "(no ${p.familyName} games here)" else "(empty)", null, false, INFO)
                shown += found
                sortEntries(shown)
                val first = shown.indexOfFirst { it.special == 0 }
                val sel = selectName?.let { n -> shown.indexOfFirst { it.name == n && it.special == 0 } }
                    ?.takeIf { it >= 0 } ?: if (first >= 0) first else 0
                showEntries(shown, sel)
            }
        }.start()
    }

    private fun showEntries(items: List<Entry>, sel: Int) {
        entries.clear(); entries += items
        adapter.notifyDataSetChanged()
        grid.post { if (entries.isNotEmpty()) select(sel.coerceIn(0, entries.size - 1)) }
    }
}
