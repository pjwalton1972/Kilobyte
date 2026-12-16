// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
package uk.kilobyteduo

import android.content.Context
import android.os.Environment
import java.io.File

/**
 * Where Kilobyte keeps games, disks and box art.
 *
 * The GitHub editions use the KilobyteDuo folder on shared storage, with
 * All files access (the browser can go anywhere). The Google Play edition
 * (BuildConfig.PLAY) can't have that permission, so it keeps everything in
 * its own media folder, Android/media/uk.kilobyte: file managers and a USB
 * cable reach it, the app needs no permission for it, and Import in the games
 * browser copies files in from anywhere with the system's picker.
 */
object Storage {
    lateinit var root: File
        private set

    fun init(ctx: Context) {
        root = if (BuildConfig.PLAY) (ctx.externalMediaDirs.firstOrNull { it != null } ?: ctx.getExternalFilesDir(null) ?: ctx.filesDir)
               else File(Environment.getExternalStorageDirectory(), Product.FOLDER)
        root.mkdirs()
    }

    /** Whether the app can use its storage now (the GitHub editions need All files access first). */
    fun ready() = BuildConfig.PLAY || Environment.isExternalStorageManager()

    /** A computer's games folder in the Play edition (made when first wanted). */
    fun gamesFolder(familyName: String) = File(root, familyName.replace('/', '-')).apply { mkdirs() }
}
