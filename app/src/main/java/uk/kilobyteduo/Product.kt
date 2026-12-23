// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
package uk.kilobyteduo

/** Which app this build is: Kilobyte, or RetroBeeb (Acorn's 8-bit computers alone). From the build (-Pproduct). */
object Product {
    val NAME: String = BuildConfig.APP_NAME
    /** The folder in the user's storage for games, discs and the rest. */
    val FOLDER: String = BuildConfig.APP_FOLDER
    val SITE: String = BuildConfig.APP_SITE
    val RETROBEEB = NAME == "RetroBeeb"
}
