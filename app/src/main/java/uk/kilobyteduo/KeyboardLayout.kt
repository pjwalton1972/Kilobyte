// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
package uk.kilobyteduo

/**
 * One key on an on-screen keyboard.
 * @param code machine-specific key code passed to the native core
 * @param keyword small text under the main label (e.g. Spectrum BASIC keyword)
 * @param symbol small coloured text in the corner (symbol-shift character)
 * @param modifier shift-type key: tap to latch, tap again to lock
 * @param shift for combination keys (e.g. DELETE = CAPS SHIFT + 0): the extra key held with [code]
 * @param style KeyDef.NORMAL, SPECIAL or FUNCTION: picks the key colour from the theme
 * @param keywordColor colour for [keyword] (0 = the theme's)
 */
data class KeyDef(
    val label: String,
    val code: Int,
    val keyword: String = "",
    val symbol: String = "",
    val weight: Float = 1f,
    val modifier: Boolean = false,
    val shift: Int = -1,
    val style: Int = NORMAL,
    val keywordColor: Int = 0,
) {
    companion object {
        const val NORMAL = 0
        const val SPECIAL = 1
        const val FUNCTION = 2
        /** Code of an empty gap in a row (not drawn, not touchable). */
        const val GAP = -1000
        /** A gap that holds the machine's indicator lights. */
        const val LEDS = -1001
        fun gap(weight: Float) = KeyDef("", GAP, weight = weight)
        fun leds(weight: Float) = KeyDef("", LEDS, weight = weight)
        /** A gap that holds a display on the keyboard (the Apricot's MicroScreen). */
        const val LCD = -1002
        fun lcd(weight: Float) = KeyDef("", LCD, weight = weight)
    }
    val isGap: Boolean get() = code <= GAP
}

/** How a machine's keyboard looks: case, keycaps, legends and the badge along the top. */
data class KeyTheme(
    val case: Int = 0xFF111114.toInt(),
    val key: Int = 0xFF2B2B30.toInt(),
    val label: Int = 0xFFFFFFFF.toInt(),
    val special: Int = key,
    val specialLabel: Int = label,
    val function: Int = key,
    val functionLabel: Int = label,
    val keyword: Int = 0xFFCFCFD8.toInt(),
    val symbol: Int = 0xFFFF5A4E.toInt(),
    val brand: String = "",
    val brandColor: Int = 0xFFFFFFFF.toInt(),
    val brandAccent: String = "",
    val brandAccentColor: Int = brandColor,
    val stripes: List<Int> = emptyList(),
    /** Short shifted symbols go in the key's top right corner (Sinclair), not above the legend. */
    val cornerSymbols: Boolean = false,
    /** Indicator lights drawn in the layout's LEDS gap (e.g. the BBC's), left to right. */
    val leds: List<String> = emptyList(),
)

class KeyboardLayout(
    val name: String,
    val rows: List<List<KeyDef>>,
    val theme: KeyTheme = KeyTheme(),
    /** Latching both shift keys = one combined press (Spectrum Extended mode). */
    val extendedMode: Boolean = false,
    /** Lay every row on one grid of weights, so keys line up in columns across rows. */
    val aligned: Boolean = false,
    /** Each row's height in key rows (empty: 1, or 2 for a row holding a display). */
    val rowHeights: List<Float> = emptyList(),
) {
    val allKeys: List<KeyDef> get() = rows.flatten().filter { !it.isGap }

    /** The same keys under another model's name (and colours). */
    fun rebranded(theme: KeyTheme, name: String = this.name) =
        KeyboardLayout(name, rows, theme, extendedMode, aligned, rowHeights)
}

/** One keyboard per model, made once (the view compares layouts by identity). */
class ModelLayouts(private val make: (Int) -> KeyboardLayout) {
    private val made = HashMap<Int, KeyboardLayout>()
    operator fun get(model: Int): KeyboardLayout = made.getOrPut(model) { make(model) }
}

/** Theme colours shared by several machines. */
object Themes {
    val SPECTRUM_STRIPES = listOf(0xFFD7261E.toInt(), 0xFFF7D417.toInt(), 0xFF2BA84A.toInt(), 0xFF1FA3D9.toInt())
    val CPC_STRIPES = listOf(0xFFD8322B.toInt(), 0xFF35A847.toInt(), 0xFF2F63C9.toInt())

    val SPECTRUM48 = KeyTheme(
        cornerSymbols = true,
        case = 0xFF161616.toInt(), key = 0xFF5B5C63.toInt(), label = 0xFFFFFFFF.toInt(),
        keyword = 0xFFEDEDED.toInt(), symbol = 0xFFF0473B.toInt(),
        brand = "ZX Spectrum", stripes = SPECTRUM_STRIPES,
    )
    val SPECTRUM128 = KeyTheme(
        cornerSymbols = true,
        case = 0xFF0C0C0C.toInt(), key = 0xFF252527.toInt(), label = 0xFFFFFFFF.toInt(),
        special = 0xFF252527.toInt(), keyword = 0xFFD5D5D5.toInt(), symbol = 0xFFF0473B.toInt(),
        brand = "ZX Spectrum ", brandAccent = "128", brandAccentColor = 0xFFE5281E.toInt(),
        stripes = SPECTRUM_STRIPES,
    )
    val CPC464 = KeyTheme(
        case = 0xFF1C1C20.toInt(), key = 0xFF616268.toInt(), label = 0xFFFFFFFF.toInt(),
        special = 0xFF3C8A4C.toInt(), function = 0xFF2F5FAE.toInt(),
        symbol = 0xFFFFD27A.toInt(),
        brand = "AMSTRAD ", brandColor = 0xFFE8E8E8.toInt(), brandAccent = "CPC 464",
        brandAccentColor = 0xFFB9B9C0.toInt(), stripes = CPC_STRIPES,
    )
    val CPC6128 = KeyTheme(
        case = 0xFF34343A.toInt(), key = 0xFF151517.toInt(), label = 0xFFFFFFFF.toInt(),
        special = 0xFF5D5E65.toInt(), function = 0xFF5D5E65.toInt(),
        symbol = 0xFFBDBDC6.toInt(),
        brand = "AMSTRAD ", brandColor = 0xFFE8E8E8.toInt(), brandAccent = "CPC 6128",
        brandAccentColor = 0xFFB9B9C0.toInt(), stripes = CPC_STRIPES,
    )
    // VIC-20: dark case, light keys with brown legends, orange function keys.
    val VIC20 = KeyTheme(
        case = 0xFF3A332C.toInt(), key = 0xFF54453A.toInt(), label = 0xFFEFE6D6.toInt(),
        special = 0xFF54453A.toInt(), function = 0xFFD98A2B.toInt(), functionLabel = 0xFF2A1F17.toInt(),
        keyword = 0xFFD9CFBD.toInt(), symbol = 0xFFEFE6D6.toInt(),
        brand = "commodore ", brandColor = 0xFFF4F0E8.toInt(), brandAccent = "VIC-20",
        brandAccentColor = 0xFFD98A2B.toInt(),
    )
    // BBC Micro: black keyboard surround, near-black keys with white legends
    // (control keys dark green-grey, with small lettering) and red function keys.
    val BBC = KeyTheme(
        case = 0xFF151515.toInt(), key = 0xFF262628.toInt(), label = 0xFFF2F2F2.toInt(),
        special = 0xFF434B45.toInt(), specialLabel = 0xFFE6E6E6.toInt(),
        function = 0xFFD8422E.toInt(), functionLabel = 0xFFFFF4EC.toInt(),
        keyword = 0xFFD0D0D0.toInt(), symbol = 0xFFE6E6E6.toInt(),
        brand = "BBC ", brandColor = 0xFFE8E2D0.toInt(), brandAccent = "Microcomputer System",
        brandAccentColor = 0xFFB8B2A0.toInt(),
        leds = listOf("cassette\nmotor", "caps\nlock", "shift\nlock"),
    )
    // BBC Master 128: cream case, dark keys, red function keys.
    val BBC_MASTER = KeyTheme(
        case = 0xFFE2DCCC.toInt(), key = 0xFF33302D.toInt(), label = 0xFFF2EEE4.toInt(),
        special = 0xFF55504A.toInt(), specialLabel = 0xFFEDE8DC.toInt(),
        function = 0xFFD8564E.toInt(), functionLabel = 0xFF6E1A16.toInt(),
        keyword = 0xFFD0D0D0.toInt(), symbol = 0xFFEDE8DC.toInt(),
        brand = "BBC ", brandColor = 0xFF33302D.toInt(), brandAccent = "Master 128",
        brandAccentColor = 0xFF7A746A.toInt(),
        leds = listOf("cassette\nmotor", "caps\nlock", "shift\nlock"),
    )
    // The Master Compact, the Cambridge Workstation (the ABC's keyboard) and the Torch CF240.
    val BBC_COMPACT = BBC_MASTER.copy(brandAccent = "Master Compact")
    val ACORN_ACW = BBC_MASTER.copy(brand = "Acorn ", brandAccent = "Cambridge Workstation")
    val TORCH = BBC.copy(brand = "Torch ", brandAccent = "CF240")
    // Apple: beige case, dark brown keys with cream legends, the rainbow stripes.
    val APPLE_STRIPES = listOf(0xFF61BB46.toInt(), 0xFFFDB827.toInt(), 0xFFF5821F.toInt(), 0xFFE03A3E.toInt(), 0xFF963D97.toInt(), 0xFF009DDC.toInt())
    // The ][ plus: dark brown keys with cream legends.
    val APPLE2PLUS = KeyTheme(
        case = 0xFFD3C8AE.toInt(), key = 0xFF3D332B.toInt(), label = 0xFFF2EBDC.toInt(),
        special = 0xFF3D332B.toInt(), specialLabel = 0xFFF2EBDC.toInt(), function = 0xFF8A2A24.toInt(),
        keyword = 0xFFD9CFBD.toInt(), symbol = 0xFFF2EBDC.toInt(),
        brand = "Apple ", brandColor = 0xFF3A3129.toInt(), brandAccent = "][ plus", brandAccentColor = 0xFF6A5C4C.toInt(),
        stripes = APPLE_STRIPES,
    )
    // The //e: beige case and keys, dark brown legends.
    val APPLE2E = KeyTheme(
        case = 0xFFDCD3BE.toInt(), key = 0xFFE9E2D0.toInt(), label = 0xFF3A3129.toInt(),
        special = 0xFFE3DBC7.toInt(), specialLabel = 0xFF3A3129.toInt(), function = 0xFFE3DBC7.toInt(),
        functionLabel = 0xFF3A3129.toInt(), keyword = 0xFF6A5C4C.toInt(), symbol = 0xFF5A4D40.toInt(),
        brand = "Apple ", brandColor = 0xFF3A3129.toInt(), brandAccent = "//e", brandAccentColor = 0xFF6A5C4C.toInt(),
        stripes = APPLE_STRIPES,
    )
    // TRS-80: charcoal case, grey keys, white legends.
    val TRS80_I = KeyTheme(
        case = 0xFF2A2A2C.toInt(), key = 0xFF19191B.toInt(), label = 0xFFF0F0EE.toInt(),
        special = 0xFF19191B.toInt(), specialLabel = 0xFFF0F0EE.toInt(),
        function = 0xFFE4DCC6.toInt(), functionLabel = 0xFF2A2824.toInt(),
        keyword = 0xFFC8CACF.toInt(), symbol = 0xFFE0E0DE.toInt(),
        brand = "Radio Shack ", brandColor = 0xFFF0F0F0.toInt(), brandAccent = "TRS-80",
        brandAccentColor = 0xFFB8B9BC.toInt(),
    )
    val TRS80_III = TRS80_I.copy(brand = "TRS-80 ", brandAccent = "MODEL III", brandAccentColor = 0xFFC9A86A.toInt())
    // Dragon 32: cream case, black keys, red BREAK.
    val DRAGON = KeyTheme(
        case = 0xFFDCD4C0.toInt(), key = 0xFF1E1D1C.toInt(), label = 0xFFF2F0EA.toInt(),
        special = 0xFF1E1D1C.toInt(), specialLabel = 0xFFF2F0EA.toInt(),
        function = 0xFFB52A22.toInt(), functionLabel = 0xFFFFFFFF.toInt(),
        keyword = 0xFFCFCAC0.toInt(), symbol = 0xFFCFCAC0.toInt(),
        brand = "DRAGON ", brandColor = 0xFF1E1D1C.toInt(), brandAccent = "32",
        brandAccentColor = 0xFFB52A22.toInt(),
    )
    val DRAGON64 = DRAGON.copy(brandAccent = "64")
    // Tandy Color Computer 2: light grey case, black keys, red BREAK.
    val COCO2 = KeyTheme(
        case = 0xFFD9D8D3.toInt(), key = 0xFF232325.toInt(), label = 0xFFF4F4F2.toInt(),
        special = 0xFF232325.toInt(), specialLabel = 0xFFF4F4F2.toInt(),
        function = 0xFFC0302A.toInt(), functionLabel = 0xFFFFFFFF.toInt(),
        keyword = 0xFFCFCECA.toInt(), symbol = 0xFFCFCECA.toInt(),
        brand = "TANDY ", brandColor = 0xFF232325.toInt(), brandAccent = "COLOR COMPUTER 2",
        brandAccentColor = 0xFF3A62B0.toInt(),
    )
    // Oric Atmos: black case, dark keys, the red keys round the edge.
    val ORIC_ATMOS = KeyTheme(
        case = 0xFF151517.toInt(), key = 0xFF2E3136.toInt(), label = 0xFFF2F2F2.toInt(),
        special = 0xFF2E3136.toInt(), specialLabel = 0xFFF2F2F2.toInt(),
        function = 0xFFD8393B.toInt(), functionLabel = 0xFFFFFFFF.toInt(),
        keyword = 0xFFBFC3C8.toInt(), symbol = 0xFFBFC3C8.toInt(),
        brand = "ORIC ", brandColor = 0xFFF2F2F2.toInt(), brandAccent = "ATMOS",
        brandAccentColor = 0xFFD8393B.toInt(),
    )
    // IBM PC/XT: putty case, pale grey keys, the darker grey function and edit keys.
    val IBM_XT = KeyTheme(
        case = 0xFFD9D3C5.toInt(), key = 0xFFECE8DE.toInt(), label = 0xFF26231F.toInt(),
        special = 0xFFA9A59C.toInt(), specialLabel = 0xFF1C1A17.toInt(),
        function = 0xFFA9A59C.toInt(), functionLabel = 0xFF1C1A17.toInt(),
        keyword = 0xFF5A564F.toInt(), symbol = 0xFF5A564F.toInt(),
        brand = "IBM ", brandColor = 0xFF1F3C8C.toInt(), brandAccent = "Personal Computer XT",
        brandAccentColor = 0xFF3A3733.toInt(),
    )
    // A 486 clone's 101-key keyboard: pale grey keys, darker grey modifiers.
    val PC_AT101 = KeyTheme(
        case = 0xFFD6D3CB.toInt(), key = 0xFFF0EEE8.toInt(), label = 0xFF232220.toInt(),
        special = 0xFFB5B2AA.toInt(), specialLabel = 0xFF1C1B19.toInt(),
        function = 0xFFB5B2AA.toInt(), functionLabel = 0xFF1C1B19.toInt(),
        keyword = 0xFF5A5852.toInt(), symbol = 0xFF5A5852.toInt(),
        brand = "486 ", brandColor = 0xFF2C3E73.toInt(), brandAccent = "Enhanced Keyboard",
        brandAccentColor = 0xFF3A3834.toInt(),
        leds = listOf("Num", "Caps", "Scroll"),
    )
    // The Pentium PC's keyboard, of the Windows 95 years: beige all over.
    val PC_AT104 = KeyTheme(
        case = 0xFFDDD8C8.toInt(), key = 0xFFF3F0E6.toInt(), label = 0xFF232220.toInt(),
        special = 0xFFCBC5B4.toInt(), specialLabel = 0xFF1C1B19.toInt(),
        function = 0xFFCBC5B4.toInt(), functionLabel = 0xFF1C1B19.toInt(),
        keyword = 0xFF5A5852.toInt(), symbol = 0xFF5A5852.toInt(),
        brand = "Pentium ", brandColor = 0xFF1F4FA0.toInt(), brandAccent = "104-key Keyboard",
        brandAccentColor = 0xFF3A3834.toInt(),
        leds = listOf("Num", "Caps", "Scroll"),
    )
    // MSX (Philips VG-8020 style): black case, grey keys, darker grey function keys.
    val MSX = KeyTheme(
        case = 0xFF1A1A1E.toInt(), key = 0xFFBDBDC2.toInt(), label = 0xFF16161A.toInt(),
        special = 0xFF6E6E76.toInt(), specialLabel = 0xFFF0F0F2.toInt(),
        function = 0xFF8C8C94.toInt(), functionLabel = 0xFF101014.toInt(),
        keyword = 0xFF46464C.toInt(), symbol = 0xFF46464C.toInt(),
        brand = "MSX ", brandColor = 0xFFF0F0F2.toInt(), brandAccent = "Personal Computer",
        brandAccentColor = 0xFF9A9AA2.toInt(),
    )
    // Amiga 500: off-white case and keys, grey function and special keys.
    val AMIGA500 = KeyTheme(
        case = 0xFFE4E0D4.toInt(), key = 0xFFF3F0E8.toInt(), label = 0xFF26262A.toInt(),
        special = 0xFFB9B6AE.toInt(), specialLabel = 0xFF1E1E22.toInt(),
        function = 0xFFB9B6AE.toInt(), functionLabel = 0xFF1E1E22.toInt(),
        keyword = 0xFF56565C.toInt(), symbol = 0xFF56565C.toInt(),
        brand = "AMIGA ", brandColor = 0xFF2E64C8.toInt(), brandAccent = "500",
        brandAccentColor = 0xFF56565C.toInt(),
    )
    // Macintosh Plus (M0110A): beige case and keys, dark legends.
    val MAC_PLUS = KeyTheme(
        case = 0xFFD9D2C0.toInt(), key = 0xFFEFEADD.toInt(), label = 0xFF2A2824.toInt(),
        special = 0xFFDDD6C5.toInt(), specialLabel = 0xFF2A2824.toInt(),
        function = 0xFFDDD6C5.toInt(), functionLabel = 0xFF2A2824.toInt(),
        keyword = 0xFF5C5850.toInt(), symbol = 0xFF5C5850.toInt(),
        brand = "Macintosh ", brandColor = 0xFF2A2824.toInt(), brandAccent = "Plus",
        brandAccentColor = 0xFF6A655B.toInt(),
    )
    // The iMac's keyboard: smoky black keys in a clear case, with the computer's colour showing through at the edges.
    fun imac(model: Int): KeyTheme {
        val (case, name) = when (model) {
            2 -> 0xFF7E62B8 to "Grape"; 3 -> 0xFFF08A3C to "Tangerine"; 4 -> 0xFF8DC63F to "Lime"
            5 -> 0xFFD8406A to "Strawberry"; 6 -> 0xFF8A9096 to "Graphite"; else -> 0xFF2E9CCB to "Blueberry"
        }
        return KeyTheme(
            case = case.toInt(), key = 0xFF26282C.toInt(), label = 0xFFF4F6F8.toInt(),
            special = 0xFF2F3237.toInt(), specialLabel = 0xFFF4F6F8.toInt(),
            function = 0xFF3A3E44.toInt(), functionLabel = 0xFFF4F6F8.toInt(),
            keyword = 0xFFD5DADF.toInt(), symbol = 0xFFD5DADF.toInt(),
            brand = "iMac ", brandColor = 0xFFFFFFFF.toInt(), brandAccent = name, brandAccentColor = 0xFFF2F6FA.toInt(),
        )
    }
    // Atari 1040 STF: light grey case, grey keys, darker grey function and edit keys.
    // TI-99/4A: black keyboard in a silver case; FCTN legends on the key fronts.
    val TI99_4A = KeyTheme(
        case = 0xFF2A2A2C.toInt(), key = 0xFF1A1A1B.toInt(), label = 0xFFF0F0F0.toInt(),
        special = 0xFF333335.toInt(), specialLabel = 0xFFE6E6E6.toInt(),
        keyword = 0xFFD0D0D0.toInt(), symbol = 0xFFB9B9BE.toInt(),
        brand = "TEXAS INSTRUMENTS ", brandColor = 0xFFDADADA.toInt(), brandAccent = "TI-99/4A",
        brandAccentColor = 0xFFB0B0B4.toInt(),
    )
    // PET / CBM: black keys with white legends, grey edit keys, in a dark surround.
    fun pet(accent: String) = KeyTheme(
        case = 0xFF2C2B29.toInt(), key = 0xFF141416.toInt(), label = 0xFFF2F2F2.toInt(),
        special = 0xFF4A4A4E.toInt(), specialLabel = 0xFFF2F2F2.toInt(),
        function = 0xFF4A4A4E.toInt(), functionLabel = 0xFFF2F2F2.toInt(),
        keyword = 0xFFCFCFD4.toInt(), symbol = 0xFFCFCFD4.toInt(),
        brand = "commodore ", brandColor = 0xFFE9E5DA.toInt(), brandAccent = accent,
        brandAccentColor = 0xFFB8B4AA.toInt(),
    )
    // Sinclair QL: black keys with white legends on a black case, the "QL" in red.
    val QL = KeyTheme(
        case = 0xFF161616.toInt(), key = 0xFF232323.toInt(), label = 0xFFF0F0F0.toInt(),
        special = 0xFF232323.toInt(), specialLabel = 0xFFF0F0F0.toInt(),
        function = 0xFF232323.toInt(), functionLabel = 0xFFF0F0F0.toInt(),
        keyword = 0xFFBDBDBD.toInt(), symbol = 0xFFBDBDBD.toInt(),
        brand = "sinclair ", brandColor = 0xFF7C7C7C.toInt(), brandAccent = "QL",
        brandAccentColor = 0xFFB0B0B0.toInt(),
    )
    // DEC LK201 (Rainbow): pale grey keys with dark legends, darker grey function and editing keys.
    val RAINBOW = KeyTheme(
        case = 0xFFCFCBC0.toInt(), key = 0xFFECE8DE.toInt(), label = 0xFF26241F.toInt(),
        special = 0xFFA9A59C.toInt(), specialLabel = 0xFF1C1B18.toInt(),
        function = 0xFF8D8A83.toInt(), functionLabel = 0xFFF4F2EC.toInt(),
        keyword = 0xFF55524C.toInt(), symbol = 0xFF55524C.toInt(),
        brand = "digital ", brandColor = 0xFF1F3F8F.toInt(), brandAccent = "Rainbow 100",
        brandAccentColor = 0xFF55524C.toInt(),
    )
    // TI-99/4: the calculator-style keyboard.
    val TI99_4 = KeyTheme(
        case = 0xFF3A3530.toInt(), key = 0xFF8C8478.toInt(), label = 0xFF1C1A18.toInt(),
        special = 0xFF6B645A.toInt(), specialLabel = 0xFFF2EEE6.toInt(),
        keyword = 0xFF2A2622.toInt(), symbol = 0xFFF2EEE6.toInt(),
        brand = "TEXAS INSTRUMENTS ", brandColor = 0xFFE8E2D6.toInt(), brandAccent = "TI-99/4",
        brandAccentColor = 0xFFC8C0B2.toInt(),
    )
    val ATARI_ST = KeyTheme(
        case = 0xFFCFCDC6.toInt(), key = 0xFFB9B7B1.toInt(), label = 0xFF1E1E20.toInt(),
        special = 0xFF8E8C87.toInt(), specialLabel = 0xFF151517.toInt(),
        function = 0xFF8E8C87.toInt(), functionLabel = 0xFF151517.toInt(),
        keyword = 0xFF4A4A4E.toInt(), symbol = 0xFF4A4A4E.toInt(),
        brand = "ATARI ", brandColor = 0xFF1E1E20.toInt(), brandAccent = "1040 STF",
        brandAccentColor = 0xFF5A5A5F.toInt(),
    )
    // Tandy 1000 SX: grey case, light keys, dark grey function keys.
    val TANDY1000 = KeyTheme(
        case = 0xFFC9C7C2.toInt(), key = 0xFFEDEBE6.toInt(), label = 0xFF202022.toInt(),
        special = 0xFF55565A.toInt(), specialLabel = 0xFFF4F4F2.toInt(),
        function = 0xFF55565A.toInt(), functionLabel = 0xFFF4F4F2.toInt(),
        keyword = 0xFF4E4F53.toInt(), symbol = 0xFF4E4F53.toInt(),
        brand = "TANDY ", brandColor = 0xFFB3262B.toInt(), brandAccent = "1000 SX",
        brandAccentColor = 0xFF2A2A2D.toInt(),
    )
    // Oric-1: pale grey case, light hard-plastic keys with dark legends.
    val ORIC_1 = KeyTheme(
        case = 0xFF151515.toInt(), key = 0xFFD9D9D5.toInt(), label = 0xFF1C1C1E.toInt(),
        special = 0xFFD9D9D5.toInt(), specialLabel = 0xFF1C1C1E.toInt(),
        function = 0xFFD9D9D5.toInt(), functionLabel = 0xFF1C1C1E.toInt(),
        keyword = 0xFF55565A.toInt(), symbol = 0xFF55565A.toInt(),
        brand = "ORIC-1", brandColor = 0xFFF2F2F2.toInt(), brandAccent = "",
    )
    // ACT Apricot PC: cream case and keys, slate command keys, a blue-grey badge.
    val APRICOT = KeyTheme(
        case = 0xFFDEDCC6.toInt(), key = 0xFFEDEBDD.toInt(), label = 0xFF34352F.toInt(),
        special = 0xFFE4E2D2.toInt(), specialLabel = 0xFF34352F.toInt(),
        function = 0xFF59606B.toInt(), functionLabel = 0xFFE6E8EC.toInt(),
        keyword = 0xFF55564F.toInt(), symbol = 0xFF55564F.toInt(),
        brand = "apricot", brandColor = 0xFF5D72A6.toInt(), brandAccent = "",
        brandAccentColor = 0xFF5D72A6.toInt(),
    )
    // LOBO MAX-80: putty case, charcoal keys, dark grey function keys.
    val MAX80 = KeyTheme(
        case = 0xFFD9D3C4.toInt(), key = 0xFF2E2D2B.toInt(), label = 0xFFF2EFE6.toInt(),
        special = 0xFF5E5B55.toInt(), specialLabel = 0xFFF2EFE6.toInt(),
        function = 0xFF8A3A2A.toInt(), functionLabel = 0xFFF6F2EA.toInt(),
        keyword = 0xFF5A554E.toInt(), symbol = 0xFF5A554E.toInt(),
        brand = "LOBO ", brandColor = 0xFF2A2724.toInt(), brandAccent = "MAX-80",
        brandAccentColor = 0xFF8A3A2A.toInt(),
    )
    // Apple IIGS: platinum case, warm grey keys, darker grey modifiers.
    val APPLE2GS = KeyTheme(
        case = 0xFFD6D3CB.toInt(), key = 0xFFECEAE3.toInt(), label = 0xFF2B2A27.toInt(),
        special = 0xFFB9B5AC.toInt(), specialLabel = 0xFF22211F.toInt(),
        function = 0xFFB9B5AC.toInt(), functionLabel = 0xFF22211F.toInt(),
        keyword = 0xFF5C5850.toInt(), symbol = 0xFF5C5850.toInt(),
        brand = "Apple ", brandColor = 0xFF2B2A27.toInt(), brandAccent = "IIGS",
        brandAccentColor = 0xFF5E8F3A.toInt(),
    )
    // Acorn A3000: cream case and keys, warm grey specials, red function keys.
    val ARCHIMEDES = KeyTheme(
        case = 0xFFE4DFD0.toInt(), key = 0xFFF1EDE2.toInt(), label = 0xFF2B2926.toInt(),
        special = 0xFFA9A397.toInt(), specialLabel = 0xFF1E1C1A.toInt(),
        function = 0xFFC2412F.toInt(), functionLabel = 0xFFFFF6EE.toInt(),
        keyword = 0xFF5A554E.toInt(), symbol = 0xFF5A554E.toInt(),
        brand = "Acorn ", brandColor = 0xFF2B2926.toInt(), brandAccent = "A3000",
        brandAccentColor = 0xFFC2412F.toInt(),
    )
    // Plexus P/20 console terminal: putty case, cream keys, warm grey control keys.
    val PLEXUS = KeyTheme(
        case = 0xFFCFC7B3.toInt(), key = 0xFFEDE7D8.toInt(), label = 0xFF2A2622.toInt(),
        special = 0xFF8A8072.toInt(), specialLabel = 0xFFF7F3EA.toInt(),
        function = 0xFF5C544B.toInt(), functionLabel = 0xFFF7F3EA.toInt(),
        keyword = 0xFF5A554E.toInt(), symbol = 0xFF5A554E.toInt(),
        brand = "PLEXUS ", brandColor = 0xFF2A2622.toInt(), brandAccent = "P/20",
        brandAccentColor = 0xFF9C3B26.toInt(),
    )
    // Amstrad PC1512 and PC1640: light grey case, off-white keys, grey control keys.
    val AMSTRAD_PC1512 = KeyTheme(
        case = 0xFFD6D3CC.toInt(), key = 0xFFECE9E1.toInt(), label = 0xFF262626.toInt(),
        special = 0xFFAAA69D.toInt(), specialLabel = 0xFF262626.toInt(),
        function = 0xFF7D7A73.toInt(), functionLabel = 0xFFFFFFFF.toInt(),
        keyword = 0xFF5A5852.toInt(), symbol = 0xFF5A5852.toInt(),
        brand = "AMSTRAD ", brandColor = 0xFF262626.toInt(), brandAccent = "PC1512",
        brandAccentColor = 0xFFC8282D.toInt(),
    )
    val AMSTRAD_PC1640 = AMSTRAD_PC1512.copy(brandAccent = "PC1640")
    // Amstrad PCW8256: cream keyboard, off-white keys, grey and dark grey special keys.
    val AMSTRAD_PCW = KeyTheme(
        case = 0xFFDAD6CC.toInt(), key = 0xFFEEEBE3.toInt(), label = 0xFF2A2A2A.toInt(),
        special = 0xFF8E8B84.toInt(), specialLabel = 0xFFFFFFFF.toInt(),
        function = 0xFF4A4A4C.toInt(), functionLabel = 0xFFFFFFFF.toInt(),
        keyword = 0xFF5A5852.toInt(), symbol = 0xFF5A5852.toInt(),
        brand = "AMSTRAD ", brandColor = 0xFF2A2A2A.toInt(), brandAccent = "PCW8256",
        brandAccentColor = 0xFFC8282D.toInt(),
    )
    // Camputers Lynx: black case, dark grey keys, red control keys.
    val CAMPUTERS_LYNX = KeyTheme(
        case = 0xFF161616.toInt(), key = 0xFF3A3A3C.toInt(), label = 0xFFF2F2F2.toInt(),
        special = 0xFF7E2424.toInt(), specialLabel = 0xFFFFFFFF.toInt(),
        function = 0xFF55555A.toInt(), functionLabel = 0xFFFFFFFF.toInt(),
        keyword = 0xFFBDBDBD.toInt(), symbol = 0xFFE36A5E.toInt(),
        brand = "CAMPUTERS ", brandColor = 0xFFEDEDED.toInt(), brandAccent = "Lynx 48K",
        brandAccentColor = 0xFFE04848.toInt(),
    )
    // The Altair's terminal: a 1970s video terminal's grey case, off-white keys, dark control keys.
    val ALTAIR_TERMINAL = KeyTheme(
        case = 0xFFB8B4AA.toInt(), key = 0xFFECE8DD.toInt(), label = 0xFF24221E.toInt(),
        special = 0xFF5B5852.toInt(), specialLabel = 0xFFF4F1EA.toInt(),
        function = 0xFF2F5E95.toInt(), functionLabel = 0xFFFFFFFF.toInt(),
        keyword = 0xFF5A554E.toInt(), symbol = 0xFF5A554E.toInt(),
        brand = "ALTAIR ", brandColor = 0xFF24221E.toInt(), brandAccent = "8800",
        brandAccentColor = 0xFF2F5E95.toInt(),
    )
    val IMSAI_TERMINAL = ALTAIR_TERMINAL.copy(function = 0xFFB8322C.toInt(), brand = "IMSAI ", brandAccent = "8080",
        brandAccentColor = 0xFFB8322C.toInt())
    // The front panels: the Altair's dark face and silver switches, the IMSAI's blue face and red and blue paddles.
    val ALTAIR_PANEL = KeyTheme(
        case = 0xFF1E2229.toInt(), key = 0xFFC8CCD2.toInt(), label = 0xFF1E2229.toInt(),
        special = 0xFF2C5D96.toInt(), specialLabel = 0xFFFFFFFF.toInt(),
        function = 0xFF6E747C.toInt(), functionLabel = 0xFFFFFFFF.toInt(),
        keyword = 0xFFB0B8C8.toInt(), symbol = 0xFFB0B8C8.toInt(),
        brand = "ALTAIR ", brandColor = 0xFFF2F2F2.toInt(), brandAccent = "8800 front panel",
        brandAccentColor = 0xFF6FA6E0.toInt(),
    )
    val IMSAI_PANEL = KeyTheme(
        case = 0xFF1C2E6A.toInt(), key = 0xFF2E5FC8.toInt(), label = 0xFFFFFFFF.toInt(),
        special = 0xFFC8302C.toInt(), specialLabel = 0xFFFFFFFF.toInt(),
        function = 0xFF8A93B5.toInt(), functionLabel = 0xFF101830.toInt(),
        keyword = 0xFFB0B8C8.toInt(), symbol = 0xFFB0B8C8.toInt(),
        brand = "IMSAI ", brandColor = 0xFFF2F2F2.toInt(), brandAccent = "8080 front panel",
        brandAccentColor = 0xFFFF7060.toInt(),
    )
    // Processor Technology Sol-20: the blue case, off-white keys, grey control keys and orange MODE SELECT.
    val SOL20 = KeyTheme(
        case = 0xFF2F4E7E.toInt(), key = 0xFFEDEAE2.toInt(), label = 0xFF22252B.toInt(),
        special = 0xFF8C93A0.toInt(), specialLabel = 0xFFFFFFFF.toInt(),
        function = 0xFFD9772B.toInt(), functionLabel = 0xFFFFFFFF.toInt(),
        keyword = 0xFF5A5852.toInt(), symbol = 0xFF5A5852.toInt(),
        brand = "Sol", brandColor = 0xFFF2F2F2.toInt(), brandAccent = "-20",
        brandAccentColor = 0xFFF2B36A.toInt(),
    )
    // Exidy Sorcerer: cream case, brown keys with white legends.
    val SORCERER = KeyTheme(
        case = 0xFFD9CDB4.toInt(), key = 0xFF4A3B32.toInt(), label = 0xFFF6F1E6.toInt(),
        special = 0xFF2B2320.toInt(), specialLabel = 0xFFF6F1E6.toInt(),
        function = 0xFFB4532A.toInt(), functionLabel = 0xFFFFFFFF.toInt(),
        keyword = 0xFFD9C7A8.toInt(), symbol = 0xFFD9C7A8.toInt(),
        brand = "exidy", brandColor = 0xFF3A2E28.toInt(), brandAccent = " SORCERER",
        brandAccentColor = 0xFFB4532A.toInt(),
    )
    // Commodore 900: beige case, pale keys and grey ones around them.
    val C900 = KeyTheme(
        case = 0xFFCFC8B6.toInt(), key = 0xFFF0EDE2.toInt(), label = 0xFF2A2A2C.toInt(),
        special = 0xFFB3AEA0.toInt(), specialLabel = 0xFF222224.toInt(),
        function = 0xFF8E8A80.toInt(), functionLabel = 0xFFFFFFFF.toInt(),
        keyword = 0xFF55534E.toInt(), symbol = 0xFF55534E.toInt(),
        brand = "Commodore", brandColor = 0xFF2A2A2C.toInt(), brandAccent = " 900",
        brandAccentColor = 0xFF55534E.toInt(),
    )
    // Olivetti M20: pale case and keys, with COMMAND in yellow.
    val M20 = KeyTheme(
        case = 0xFFD9D4C6.toInt(), key = 0xFFF1EEE4.toInt(), label = 0xFF26282B.toInt(),
        special = 0xFFA9ACAB.toInt(), specialLabel = 0xFF1D1F22.toInt(),
        function = 0xFFE3B93A.toInt(), functionLabel = 0xFF26282B.toInt(),
        keyword = 0xFF5C5E60.toInt(), symbol = 0xFF5C5E60.toInt(),
        brand = "olivetti", brandColor = 0xFF26282B.toInt(), brandAccent = " M20",
        brandAccentColor = 0xFF5C5E60.toInt(),
    )
    // Torch Triple X: dark grey case, pale keys and Torch's red.
    val TRIPLEX = KeyTheme(
        case = 0xFF3A3B3F.toInt(), key = 0xFFE4E1D8.toInt(), label = 0xFF1E1E20.toInt(),
        special = 0xFF9A9A98.toInt(), specialLabel = 0xFF1A1A1C.toInt(),
        function = 0xFFB3261E.toInt(), functionLabel = 0xFFFFFFFF.toInt(),
        keyword = 0xFF55544F.toInt(), symbol = 0xFF55544F.toInt(),
        brand = "TORCH", brandColor = 0xFFF2F0EA.toInt(), brandAccent = " Triple X",
        brandAccentColor = 0xFFE0443A.toInt(),
    )
    // Grundy NewBrain: charcoal case, black keys with cream legends.
    val GRUNDY_NEWBRAIN = KeyTheme(
        case = 0xFF1E1E20.toInt(), key = 0xFF101012.toInt(), label = 0xFFEAE5D8.toInt(),
        special = 0xFF4F4840.toInt(), specialLabel = 0xFFF3EEE2.toInt(),
        function = 0xFF34322F.toInt(), functionLabel = 0xFFF3EEE2.toInt(),
        keyword = 0xFFB8B2A4.toInt(), symbol = 0xFFE8A13A.toInt(),
        brand = "Grundy ", brandColor = 0xFFC2BBAB.toInt(), brandAccent = "NewBrain",
        brandAccentColor = 0xFFE8A13A.toInt(),
    )
    // Osborne 1: putty-coloured case, beige keys with dark legends.
    val OSBORNE1 = KeyTheme(
        case = 0xFFB9B3A3.toInt(), key = 0xFFE6DFCC.toInt(), label = 0xFF2B2A28.toInt(),
        special = 0xFF8A8475.toInt(), specialLabel = 0xFFF6F2E6.toInt(),
        function = 0xFF3F5E8C.toInt(), functionLabel = 0xFFFFFFFF.toInt(),
        keyword = 0xFF5A554E.toInt(), symbol = 0xFF55524B.toInt(),
        brand = "OSBORNE ", brandColor = 0xFF2B2A28.toInt(), brandAccent = "1",
        brandAccentColor = 0xFF3F5E8C.toInt(),
    )
    // Osborne Executive: tan case, beige keys.
    val OSBEXEC = KeyTheme(
        case = 0xFFC7B796.toInt(), key = 0xFFEDE4CF.toInt(), label = 0xFF2B2A28.toInt(),
        special = 0xFF8E7E60.toInt(), specialLabel = 0xFFF8F3E6.toInt(),
        function = 0xFF3F5E8C.toInt(), functionLabel = 0xFFFFFFFF.toInt(),
        keyword = 0xFF5A554E.toInt(), symbol = 0xFF55524B.toInt(),
        brand = "OSBORNE ", brandColor = 0xFF2B2A28.toInt(), brandAccent = "EXECUTIVE",
        brandAccentColor = 0xFF3F5E8C.toInt(),
    )
    // Kaypro II: blue-grey metal case, dark keys with light legends.
    val KAYPRO = KeyTheme(
        case = 0xFF5F6F7E.toInt(), key = 0xFF2C2F33.toInt(), label = 0xFFEDEBE4.toInt(),
        special = 0xFF4A5058.toInt(), specialLabel = 0xFFEDEBE4.toInt(),
        function = 0xFF7A8C9C.toInt(), functionLabel = 0xFFFFFFFF.toInt(),
        keyword = 0xFF5A554E.toInt(), symbol = 0xFFC9C6BC.toInt(),
        brand = "KAYPRO ", brandColor = 0xFFEDEBE4.toInt(), brandAccent = "II",
        brandAccentColor = 0xFF9FD7A8.toInt(),
    )
    // Research Machines 380Z: grey case, black keys, white legends.
    val RM380Z = KeyTheme(
        case = 0xFF8E9092.toInt(), key = 0xFF26272A.toInt(), label = 0xFFF2F2EE.toInt(),
        special = 0xFF4A4C50.toInt(), specialLabel = 0xFFF2F2EE.toInt(),
        function = 0xFFB0332B.toInt(), functionLabel = 0xFFFFFFFF.toInt(),
        keyword = 0xFF5A554E.toInt(), symbol = 0xFFCFCFC8.toInt(),
        brand = "RM ", brandColor = 0xFF1E1F22.toInt(), brandAccent = "380Z",
        brandAccentColor = 0xFFB0332B.toInt(),
    )
    // Research Machines LINK 480Z: beige case, dark brown keys.
    val RM480Z = KeyTheme(
        case = 0xFFD6CDB8.toInt(), key = 0xFF3A322B.toInt(), label = 0xFFF4EFE4.toInt(),
        special = 0xFF6B5E50.toInt(), specialLabel = 0xFFF4EFE4.toInt(),
        function = 0xFFB0332B.toInt(), functionLabel = 0xFFFFFFFF.toInt(),
        keyword = 0xFF5A554E.toInt(), symbol = 0xFFD8D0C0.toInt(),
        brand = "RM ", brandColor = 0xFF3A322B.toInt(), brandAccent = "LINK 480Z",
        brandAccentColor = 0xFFB0332B.toInt(),
    )
    // RM Nimbus PC-186: light grey case and keys, darker grey edges.
    val NIMBUS = KeyTheme(
        case = 0xFFBFC0BC.toInt(), key = 0xFFE9E9E4.toInt(), label = 0xFF26272A.toInt(),
        special = 0xFF8D8F8C.toInt(), specialLabel = 0xFFF6F6F2.toInt(),
        function = 0xFF5E6064.toInt(), functionLabel = 0xFFF6F6F2.toInt(),
        keyword = 0xFF5A554E.toInt(), symbol = 0xFF5A5C60.toInt(),
        brand = "RM ", brandColor = 0xFF26272A.toInt(), brandAccent = "Nimbus",
        brandAccentColor = 0xFF2F5FA8.toInt(),
    )
    // Victor 9000: beige case, cream letter keys, brown-grey special keys.
    val VICTOR = KeyTheme(
        case = 0xFFD8D0BC.toInt(), key = 0xFFF1ECDF.toInt(), label = 0xFF2A2724.toInt(),
        special = 0xFF8C8170.toInt(), specialLabel = 0xFFF6F2EA.toInt(),
        function = 0xFF6C6355.toInt(), functionLabel = 0xFFF6F2EA.toInt(),
        keyword = 0xFF5A554E.toInt(), symbol = 0xFF5A554E.toInt(),
        brand = "victor ", brandColor = 0xFF2A2724.toInt(), brandAccent = "9000",
        brandAccentColor = 0xFF8C1C1C.toInt(),
    )
    // Acorn Atom: cream case, black keys, red BREAK.
    val ATOM = KeyTheme(
        case = 0xFFE3DCC8.toInt(), key = 0xFF1E1D1B.toInt(), label = 0xFFF4F1EA.toInt(),
        special = 0xFF1E1D1B.toInt(), specialLabel = 0xFFF4F1EA.toInt(),
        function = 0xFFB3261E.toInt(), functionLabel = 0xFFFFFFFF.toInt(),
        keyword = 0xFFE7C35A.toInt(), symbol = 0xFFF4F1EA.toInt(),
        brand = "Acorn ", brandColor = 0xFF1E1D1B.toInt(), brandAccent = "Atom",
        brandAccentColor = 0xFFB3261E.toInt(),
    )
    // Acorn System 3 and 5: the keyboard the Atom's case came from.
    val ACORN_SYSTEM = KeyTheme(
        case = 0xFFE3DCC8.toInt(), key = 0xFF1E1D1B.toInt(), label = 0xFFF4F1EA.toInt(),
        special = 0xFF1E1D1B.toInt(), specialLabel = 0xFFF4F1EA.toInt(),
        function = 0xFFB3261E.toInt(), functionLabel = 0xFFFFFFFF.toInt(),
        keyword = 0xFFE7C35A.toInt(), symbol = 0xFFF4F1EA.toInt(),
        brand = "Acorn ", brandColor = 0xFF1E1D1B.toInt(), brandAccent = "System",
        brandAccentColor = 0xFFB3261E.toInt(),
    )
    // Acorn Electron: cream case, dark grey keys, red BREAK.
    val ELECTRON = KeyTheme(
        case = 0xFFD9D1BF.toInt(), key = 0xFF3B3936.toInt(), label = 0xFFF4F1EA.toInt(),
        special = 0xFF3B3936.toInt(), specialLabel = 0xFFF4F1EA.toInt(),
        function = 0xFFB3261E.toInt(), functionLabel = 0xFFFFFFFF.toInt(),
        keyword = 0xFFE7C35A.toInt(), symbol = 0xFFF4F1EA.toInt(),
        brand = "Acorn ", brandColor = 0xFF3B3936.toInt(), brandAccent = "Electron",
        brandAccentColor = 0xFF3B3936.toInt(),
    )
    // Atari 800XL: silver case, dark keys, cream console keys down the right.
    val ATARI800XL = KeyTheme(
        case = 0xFFBDB8AF.toInt(), key = 0xFF2C2926.toInt(), label = 0xFFF3EFE6.toInt(),
        special = 0xFF2C2926.toInt(), specialLabel = 0xFFF3EFE6.toInt(),
        function = 0xFFE3D6B0.toInt(), functionLabel = 0xFF3B2F22.toInt(),
        keyword = 0xFFD9D2C3.toInt(), symbol = 0xFFF3EFE6.toInt(),
        brand = "ATARI ", brandColor = 0xFF2C2926.toInt(), brandAccent = "800XL",
        brandAccentColor = 0xFFB0411E.toInt(),
    )
    // ZX81: black membrane, white legends, shifted functions in red.
    val ZX81 = KeyTheme(
        cornerSymbols = true,
        case = 0xFF0B0B0B.toInt(), key = 0xFF1B1B1D.toInt(), label = 0xFFF4F4F4.toInt(),
        keyword = 0xFFE6E6E6.toInt(), symbol = 0xFFE8463A.toInt(),
        brand = "sinclair ", brandColor = 0xFFF4F4F4.toInt(), brandAccent = "ZX81",
        brandAccentColor = 0xFFE8463A.toInt(),
    )
    // Plus/4: dark grey case and keys, white legends, light grey function keys.
    val PLUS4 = KeyTheme(
        case = 0xFF1E1E20.toInt(), key = 0xFFE6E4DE.toInt(), label = 0xFF1C1C1E.toInt(),
        special = 0xFFE6E4DE.toInt(), specialLabel = 0xFF1C1C1E.toInt(),
        function = 0xFF8F8F8D.toInt(), functionLabel = 0xFF1C1C1E.toInt(),
        keyword = 0xFF55565A.toInt(), symbol = 0xFF2A2A2C.toInt(),
        brand = "commodore ", brandColor = 0xFFE4E4E4.toInt(), brandAccent = "plus/4",
        brandAccentColor = 0xFFE4E4E4.toInt(),
        stripes = listOf(0xFF2F6BD8.toInt(), 0xFF27A6D9.toInt(), 0xFF35B34A.toInt(), 0xFFA6CE39.toInt(),
            0xFFF5D327.toInt(), 0xFFF39A1E.toInt(), 0xFFE5502A.toInt(), 0xFFD7263D.toInt()),
    )
    // C16: black case, dark keys with white legends, grey function keys.
    val C16 = PLUS4.copy(key = 0xFF2A2A2C.toInt(), label = 0xFFF2F2F2.toInt(), special = 0xFF2A2A2C.toInt(),
        specialLabel = 0xFFF2F2F2.toInt(), symbol = 0xFFCFCFD2.toInt(), case = 0xFF151517.toInt(), brandAccent = "16", stripes = emptyList())
    // C16: black case and keys, white legends, grey function keys.
    val C128 = KeyTheme(
        case = 0xFFD8D2C2.toInt(), key = 0xFF4A4540.toInt(), label = 0xFFF2EEE6.toInt(),
        special = 0xFF4A4540.toInt(), function = 0xFFB9B3A6.toInt(), functionLabel = 0xFF2E2A26.toInt(),
        keyword = 0xFFD9CFBD.toInt(), symbol = 0xFFF2EEE6.toInt(),
        brand = "commodore ", brandColor = 0xFF2E2A26.toInt(), brandAccent = "128",
        brandAccentColor = 0xFF2B4D9C.toInt(),
    )
    val C64 = KeyTheme(
        case = 0xFF8A7A62.toInt(), key = 0xFF3A2D22.toInt(), label = 0xFFEDE6D8.toInt(),
        special = 0xFF3A2D22.toInt(), function = 0xFFCDBDA2.toInt(), functionLabel = 0xFF3A2D22.toInt(),
        keyword = 0xFFD9CFBD.toInt(), symbol = 0xFFEDE6D8.toInt(),
        brand = "commodore ", brandColor = 0xFFF4F0E8.toInt(), brandAccent = "64",
        brandAccentColor = 0xFF2B4D9C.toInt(),
    )
}

/**
 * ZX81 keyboard: the same 8 x 5 matrix as the Spectrum (code = half-row * 5 + bit),
 * with "." where the Spectrum has SYMBOL SHIFT. Keyword legends above each key,
 * the shifted symbol or function in red.
 */
object Zx81Layout {
    const val SHIFT = 0
    const val NEWLINE = 30
    const val SPACE = 35
    const val DOT = 36

    val layout = KeyboardLayout(
        "ZX81",
        listOf(
            listOf(
                KeyDef("1", 15, "", "EDIT"), KeyDef("2", 16, "", "AND"), KeyDef("3", 17, "", "THEN"),
                KeyDef("4", 18, "", "TO"), KeyDef("5", 19, "", "◀"), KeyDef("6", 24, "", "▼"),
                KeyDef("7", 23, "", "▲"), KeyDef("8", 22, "", "▶"), KeyDef("9", 21, "", "GRAPHICS"),
                KeyDef("0", 20, "", "RUBOUT"),
            ),
            listOf(
                KeyDef("Q", 10, "PLOT", "\"\""), KeyDef("W", 11, "UNPLOT", "OR"), KeyDef("E", 12, "REM", "STEP"),
                KeyDef("R", 13, "RUN", "<="), KeyDef("T", 14, "RAND", "<>"), KeyDef("Y", 29, "RETURN", ">="),
                KeyDef("U", 28, "IF", "$"), KeyDef("I", 27, "INPUT", "("), KeyDef("O", 26, "POKE", ")"),
                KeyDef("P", 25, "PRINT", "\""),
            ),
            listOf(
                KeyDef("A", 5, "NEW", "STOP"), KeyDef("S", 6, "SAVE", "LPRINT"), KeyDef("D", 7, "DIM", "SLOW"),
                KeyDef("F", 8, "FOR", "FAST"), KeyDef("G", 9, "GOTO", "LLIST"), KeyDef("H", 34, "GOSUB", "**"),
                KeyDef("J", 33, "LOAD", "-"), KeyDef("K", 32, "LIST", "+"), KeyDef("L", 31, "LET", "="),
                KeyDef("NEW\nLINE", NEWLINE, "", "FUNCTION"),
            ),
            listOf(
                KeyDef("SHIFT", SHIFT, weight = 1.1f, modifier = true),
                KeyDef("Z", 1, "COPY", ":"), KeyDef("X", 2, "CLEAR", ";"), KeyDef("C", 3, "CONT", "?"),
                KeyDef("V", 4, "CLS", "/"), KeyDef("B", 39, "SCROLL", "*"), KeyDef("N", 38, "NEXT", "<"),
                KeyDef("M", 37, "PAUSE", ">"), KeyDef(".", DOT, "", ","),
                KeyDef("SPACE", SPACE, "BREAK", "£", weight = 1.1f),
            ),
        ),
        theme = Themes.ZX81,
    )
}

/**
 * TRS-80 Model I / III keyboard. Key code = row * 8 + bit of the keyboard
 * matrix at &3800 (rows on address lines A0-A7).
 */
object Trs80Layout {
    const val ENTER = 48
    const val CLEAR = 49
    const val BREAK = 50
    const val UP = 51
    const val DOWN = 52
    const val LEFT = 53
    const val RIGHT = 54
    const val SPACE = 55
    const val SHIFT = 56
    const val RSHIFT = 57

    // As on the Model I: the arrows down the left, a beige ENTER with CLEAR beside it, the
    // number row half a key in, and the space bar under Z to M.
    private fun rows(rightShift: Int) = listOf(
        listOf(
            KeyDef.gap(0.5f),
            KeyDef("1", 33, symbol = "!"), KeyDef("2", 34, symbol = "\""), KeyDef("3", 35, symbol = "#"),
            KeyDef("4", 36, symbol = "$"), KeyDef("5", 37, symbol = "%"), KeyDef("6", 38, symbol = "&"),
            KeyDef("7", 39, symbol = "'"), KeyDef("8", 40, symbol = "("), KeyDef("9", 41, symbol = ")"),
            KeyDef("Ø", 32), KeyDef(":", 42, symbol = "*"), KeyDef("-", 45, symbol = "="),
            KeyDef("BREAK", BREAK, style = KeyDef.SPECIAL),
            KeyDef.gap(0.5f),
        ),
        listOf(
            KeyDef("↑", UP, style = KeyDef.SPECIAL),
            KeyDef("Q", 17), KeyDef("W", 23), KeyDef("E", 5), KeyDef("R", 18), KeyDef("T", 20),
            KeyDef("Y", 25), KeyDef("U", 21), KeyDef("I", 9), KeyDef("O", 15), KeyDef("P", 16),
            KeyDef("@", 0), KeyDef("←", LEFT, style = KeyDef.SPECIAL), KeyDef("→", RIGHT, style = KeyDef.SPECIAL),
        ),
        listOf(
            KeyDef("↓", DOWN, style = KeyDef.SPECIAL),
            KeyDef("A", 1), KeyDef("S", 19), KeyDef("D", 4), KeyDef("F", 6), KeyDef("G", 7),
            KeyDef("H", 8), KeyDef("J", 10), KeyDef("K", 11), KeyDef("L", 12),
            KeyDef(";", 43, symbol = "+"),
            KeyDef("ENTER", ENTER, weight = 2f, style = KeyDef.FUNCTION),
            KeyDef("CLEAR", CLEAR, style = KeyDef.SPECIAL),
        ),
        listOf(
            KeyDef("SHIFT", SHIFT, weight = 1.5f, modifier = true, style = KeyDef.SPECIAL),
            KeyDef("Z", 26), KeyDef("X", 24), KeyDef("C", 3), KeyDef("V", 22), KeyDef("B", 2),
            KeyDef("N", 14), KeyDef("M", 13),
            KeyDef(",", 44, symbol = "<"), KeyDef(".", 46, symbol = ">"), KeyDef("/", 47, symbol = "?"),
            KeyDef("SHIFT", rightShift, weight = 1.5f, modifier = true, style = KeyDef.SPECIAL),
            KeyDef.gap(1f),
        ),
        listOf(
            KeyDef.gap(2.5f),
            KeyDef("", SPACE, weight = 8f),
            KeyDef.gap(3.5f),
        ),
    )

    val model1 = KeyboardLayout("TRS-80 Model I", rows(SHIFT), theme = Themes.TRS80_I)
    val model3 = KeyboardLayout("TRS-80 Model III", rows(RSHIFT), theme = Themes.TRS80_III)
}

/**
 * Dragon 32 / 64 keyboard. Key code = row * 8 + column of the keyboard matrix
 * (columns strobed on PIA0 port B, rows read on port A).
 */
object DragonLayout {
    const val UP = 43
    const val DOWN = 44
    const val LEFT = 45
    const val RIGHT = 46
    const val SPACE = 47
    const val ENTER = 48
    const val CLEAR = 49
    const val BREAK = 50
    const val SHIFT = 55

    val layout = KeyboardLayout(
        "Dragon",
        listOf(
            listOf(
                KeyDef("1", 1, symbol = "!"), KeyDef("2", 2, symbol = "\""), KeyDef("3", 3, symbol = "#"),
                KeyDef("4", 4, symbol = "$"), KeyDef("5", 5, symbol = "%"), KeyDef("6", 6, symbol = "&"),
                KeyDef("7", 7, symbol = "'"), KeyDef("8", 8, symbol = "("), KeyDef("9", 9, symbol = ")"),
                KeyDef("0", 0), KeyDef(":", 10, symbol = "*"), KeyDef("-", 13, symbol = "="),
                KeyDef("BREAK", BREAK, weight = 1.3f, style = KeyDef.FUNCTION),
            ),
            listOf(
                KeyDef("↑", UP, style = KeyDef.SPECIAL),
                KeyDef("Q", 33), KeyDef("W", 39), KeyDef("E", 21), KeyDef("R", 34), KeyDef("T", 36),
                KeyDef("Y", 41), KeyDef("U", 37), KeyDef("I", 25), KeyDef("O", 31), KeyDef("P", 32),
                KeyDef("@", 16), KeyDef("←", LEFT, style = KeyDef.SPECIAL), KeyDef("→", RIGHT, style = KeyDef.SPECIAL),
            ),
            listOf(
                KeyDef("↓", DOWN, style = KeyDef.SPECIAL),
                KeyDef("A", 17), KeyDef("S", 35), KeyDef("D", 20), KeyDef("F", 22), KeyDef("G", 23),
                KeyDef("H", 24), KeyDef("J", 26), KeyDef("K", 27), KeyDef("L", 28),
                KeyDef(";", 11, symbol = "+"),
                KeyDef("ENTER", ENTER, weight = 1.8f, style = KeyDef.SPECIAL),
            ),
            listOf(
                KeyDef("SHIFT", SHIFT, weight = 1.6f, modifier = true, style = KeyDef.SPECIAL),
                KeyDef("Z", 42), KeyDef("X", 40), KeyDef("C", 19), KeyDef("V", 38), KeyDef("B", 18),
                KeyDef("N", 30), KeyDef("M", 29),
                KeyDef(",", 12, symbol = "<"), KeyDef(".", 14, symbol = ">"), KeyDef("/", 15, symbol = "?"),
                KeyDef("SHIFT", SHIFT, weight = 1.6f, modifier = true, style = KeyDef.SPECIAL),
            ),
            listOf(
                KeyDef("CLEAR", CLEAR, weight = 1.6f, style = KeyDef.SPECIAL),
                KeyDef("SPACE", SPACE, weight = 8f),
                KeyDef.gap(1.6f),
            ),
        ),
        theme = Themes.DRAGON,
    )
    val layout64 = KeyboardLayout("Dragon 64", layout.rows, theme = Themes.DRAGON64)
}

/**
 * Tandy Color Computer 2 keyboard: the Dragon's key positions, but its own matrix
 * (row 0 is @ A-G, row 4 the digits). Key code = row * 8 + column.
 */
object CocoLayout {
    const val UP = 27
    const val DOWN = 28
    const val LEFT = 29
    const val RIGHT = 30
    const val SPACE = 31
    const val ENTER = 48
    const val CLEAR = 49
    const val BREAK = 50
    const val SHIFT = 55
    private fun letter(c: Char) = KeyDef(c.toString(), c - '@')

    val layout = KeyboardLayout(
        "Color Computer",
        listOf(
            listOf(
                KeyDef("1", 33, symbol = "!"), KeyDef("2", 34, symbol = "\""), KeyDef("3", 35, symbol = "#"),
                KeyDef("4", 36, symbol = "$"), KeyDef("5", 37, symbol = "%"), KeyDef("6", 38, symbol = "&"),
                KeyDef("7", 39, symbol = "'"), KeyDef("8", 40, symbol = "("), KeyDef("9", 41, symbol = ")"),
                KeyDef("0", 32), KeyDef(":", 42, symbol = "*"), KeyDef("-", 45, symbol = "="),
                KeyDef("BREAK", BREAK, weight = 1.3f, style = KeyDef.FUNCTION),
            ),
            listOf(KeyDef("↑", UP, style = KeyDef.SPECIAL)) + "QWERTYUIOP".map { letter(it) } + listOf(
                KeyDef("@", 0), KeyDef("←", LEFT, style = KeyDef.SPECIAL), KeyDef("→", RIGHT, style = KeyDef.SPECIAL),
            ),
            listOf(KeyDef("↓", DOWN, style = KeyDef.SPECIAL)) + "ASDFGHJKL".map { letter(it) } + listOf(
                KeyDef(";", 43, symbol = "+"),
                KeyDef("ENTER", ENTER, weight = 1.8f, style = KeyDef.SPECIAL),
            ),
            listOf(KeyDef("SHIFT", SHIFT, weight = 1.6f, modifier = true, style = KeyDef.SPECIAL)) +
                "ZXCVBNM".map { letter(it) } + listOf(
                KeyDef(",", 44, symbol = "<"), KeyDef(".", 46, symbol = ">"), KeyDef("/", 47, symbol = "?"),
                KeyDef("SHIFT", SHIFT, weight = 1.6f, modifier = true, style = KeyDef.SPECIAL),
            ),
            listOf(
                KeyDef("CLEAR", CLEAR, weight = 1.6f, style = KeyDef.SPECIAL),
                KeyDef("SPACE", SPACE, weight = 8f),
                KeyDef.gap(1.6f),
            ),
        ),
        theme = Themes.COCO2,
    )
}

/**
 * Oric Atmos keyboard. Key code = row * 8 + column of the keyboard matrix
 * (rows on VIA port B 0-2, columns on the AY's I/O port).
 */
object OricLayout {
    const val SPACE = 32
    const val RETURN = 61
    const val LSHIFT = 36
    const val RSHIFT = 60
    const val CTRL = 20
    const val FUNCT = 44
    const val ESC = 13
    const val DEL = 45
    const val UP = 35
    const val LEFT = 37
    const val DOWN = 38
    const val RIGHT = 39

    private fun red(label: String, code: Int, w: Float = 1f, mod: Boolean = false) =
        KeyDef(label, code, weight = w, modifier = mod, style = KeyDef.FUNCTION)

    val layout = KeyboardLayout(
        "Oric Atmos",
        listOf(
            listOf(
                KeyDef.gap(0.5f),
                KeyDef("1", 5, symbol = "!"), KeyDef("2", 22, symbol = "@"), KeyDef("3", 7, symbol = "#"),
                KeyDef("4", 19, symbol = "$"), KeyDef("5", 2, symbol = "%"), KeyDef("6", 17, symbol = "^"),
                KeyDef("7", 0, symbol = "&"), KeyDef("8", 56, symbol = "*"), KeyDef("9", 25, symbol = "("),
                KeyDef("0", 58, symbol = ")"), KeyDef("-", 27, symbol = "£"), KeyDef("=", 63, symbol = "+"),
                KeyDef("\\", 30, symbol = "|"),
                KeyDef.gap(0.5f),
            ),
            listOf(
                red("ESC", ESC),
                KeyDef("Q", 14), KeyDef("W", 55), KeyDef("E", 51), KeyDef("R", 10), KeyDef("T", 9),
                KeyDef("Y", 48), KeyDef("U", 40), KeyDef("I", 41), KeyDef("O", 42), KeyDef("P", 43),
                KeyDef("[", 47, symbol = "{"), KeyDef("]", 46, symbol = "}"),
                red("DEL", DEL),
            ),
            listOf(
                red("CTRL", CTRL, 1.3f, true),
                KeyDef("A", 53), KeyDef("S", 54), KeyDef("D", 15), KeyDef("F", 11), KeyDef("G", 50),
                KeyDef("H", 49), KeyDef("J", 8), KeyDef("K", 24), KeyDef("L", 57),
                KeyDef(";", 26, symbol = ":"), KeyDef("'", 31, symbol = "\""),
                red("RETURN", RETURN, 1.7f),
            ),
            listOf(
                red("SHIFT", LSHIFT, 1.8f, true),
                KeyDef("Z", 21), KeyDef("X", 6), KeyDef("C", 23), KeyDef("V", 3), KeyDef("B", 18),
                KeyDef("N", 1), KeyDef("M", 16),
                KeyDef(",", 33, symbol = "<"), KeyDef(".", 34, symbol = ">"), KeyDef("/", 59, symbol = "?"),
                red("SHIFT", RSHIFT, 1.8f, true),
            ),
            listOf(
                red("←", LEFT), red("↓", DOWN),
                KeyDef("", SPACE, weight = 7.6f),
                red("↑", UP), red("→", RIGHT), red("FUNCT", FUNCT, 1.2f, true),
            ),
        ),
        theme = Themes.ORIC_ATMOS,
    )

    private fun grey(label: String, code: Int, w: Float = 1f, mod: Boolean = false) =
        KeyDef(label, code, weight = w, modifier = mod, style = KeyDef.SPECIAL)

    /**
     * The Oric-1: same matrix, its own arrangement: all the keys one size, ESC and
     * DEL at the ends of the Q row, the arrows either side of a short space bar.
     */
    val oric1 = KeyboardLayout(
        "Oric-1",
        listOf(
            listOf(
                KeyDef.gap(0.8f),
                KeyDef("1", 5, symbol = "!"), KeyDef("2", 22, symbol = "@"), KeyDef("3", 7, symbol = "#"),
                KeyDef("4", 19, symbol = "$"), KeyDef("5", 2, symbol = "%"), KeyDef("6", 17, symbol = "^"),
                KeyDef("7", 0, symbol = "&"), KeyDef("8", 56, symbol = "*"), KeyDef("9", 25, symbol = "("),
                KeyDef("0", 58, symbol = ")"), KeyDef("-", 27, symbol = "£"), KeyDef("=", 63, symbol = "+"),
                KeyDef("\\", 30, symbol = "|"),
                KeyDef.gap(0.4f),
            ),
            listOf(
                grey("ESC", ESC),
                KeyDef("Q", 14), KeyDef("W", 55), KeyDef("E", 51), KeyDef("R", 10), KeyDef("T", 9),
                KeyDef("Y", 48), KeyDef("U", 40), KeyDef("I", 41), KeyDef("O", 42), KeyDef("P", 43),
                KeyDef("[", 47, symbol = "{"), KeyDef("]", 46, symbol = "}"),
                grey("DEL", DEL),
                KeyDef.gap(0.2f),
            ),
            listOf(
                KeyDef.gap(0.2f),
                grey("CTRL", CTRL, 1f, true),
                KeyDef("A", 53), KeyDef("S", 54), KeyDef("D", 15), KeyDef("F", 11), KeyDef("G", 50),
                KeyDef("H", 49), KeyDef("J", 8), KeyDef("K", 24), KeyDef("L", 57),
                KeyDef(";", 26, symbol = ":"), KeyDef("'", 31, symbol = "\""),
                grey("RETURN", RETURN, 2f),
            ),
            listOf(
                KeyDef.gap(0.6f),
                grey("SHIFT", LSHIFT, 1f, true),
                KeyDef("Z", 21), KeyDef("X", 6), KeyDef("C", 23), KeyDef("V", 3), KeyDef("B", 18),
                KeyDef("N", 1), KeyDef("M", 16),
                KeyDef(",", 33, symbol = "<"), KeyDef(".", 34, symbol = ">"), KeyDef("/", 59, symbol = "?"),
                grey("SHIFT", RSHIFT, 1f, true),
                KeyDef.gap(1.6f),
            ),
            listOf(
                KeyDef.gap(2.7f),
                grey("←", LEFT), grey("↓", DOWN),
                KeyDef("", SPACE, weight = 5f),
                grey("↑", UP), grey("→", RIGHT),
                KeyDef.gap(2.5f),
            ),
        ),
        theme = Themes.ORIC_1,
    )
}

/**
 * Acorn Electron keyboard. Key code = column * 4 + row of the ULA's keyboard
 * matrix (columns 0-13 on address lines A0-A13, rows on data bits 0-3); BREAK
 * is 0x80. FUNC with a number key gives the function keys f0-f9.
 */
object ElectronLayout {
    const val SPACE = 3
    const val RETURN = 6
    const val ESCAPE = 52
    const val FUNC = 53
    const val CTRL = 54
    const val SHIFT = 55
    const val BREAK = 0x80

    val layout = KeyboardLayout(
        "Acorn Electron",
        listOf(
            listOf(
                KeyDef("ESCAPE", ESCAPE, weight = 1.3f, style = KeyDef.SPECIAL),
                KeyDef("1", 48, "f1", "!"), KeyDef("2", 44, "f2", "\""), KeyDef("3", 40, "f3", "#"),
                KeyDef("4", 36, "f4", "$"), KeyDef("5", 32, "f5", "%"), KeyDef("6", 28, "f6", "&"),
                KeyDef("7", 24, "f7", "'"), KeyDef("8", 20, "f8", "("), KeyDef("9", 16, "f9", ")"),
                KeyDef("0", 12, "f0", "@"), KeyDef("-", 8, symbol = "="),
                KeyDef("←", 4, style = KeyDef.SPECIAL), KeyDef("→", 0, style = KeyDef.SPECIAL),
                KeyDef("BREAK", BREAK, style = KeyDef.FUNCTION),
            ),
            listOf(
                KeyDef("FUNC\nCAPS", FUNC, weight = 1.5f, style = KeyDef.SPECIAL),
                KeyDef("Q", 49), KeyDef("W", 45), KeyDef("E", 41), KeyDef("R", 37), KeyDef("T", 33),
                KeyDef("Y", 29), KeyDef("U", 25), KeyDef("I", 21), KeyDef("O", 17), KeyDef("P", 13),
                KeyDef("↑", 9, style = KeyDef.SPECIAL), KeyDef("↓", 5, style = KeyDef.SPECIAL),
                KeyDef("COPY", 1, weight = 1.2f, style = KeyDef.SPECIAL),
            ),
            listOf(
                KeyDef("CTRL", CTRL, weight = 1.7f, modifier = true, style = KeyDef.SPECIAL),
                KeyDef("A", 50), KeyDef("S", 46), KeyDef("D", 42), KeyDef("F", 38), KeyDef("G", 34),
                KeyDef("H", 30), KeyDef("J", 26), KeyDef("K", 22), KeyDef("L", 18),
                KeyDef(";", 14, symbol = "+"), KeyDef(":", 10, symbol = "*"),
                KeyDef("RETURN", RETURN, weight = 1.8f, style = KeyDef.SPECIAL),
            ),
            listOf(
                KeyDef("SHIFT", SHIFT, weight = 2.1f, modifier = true, style = KeyDef.SPECIAL),
                KeyDef("Z", 51), KeyDef("X", 47), KeyDef("C", 43), KeyDef("V", 39), KeyDef("B", 35),
                KeyDef("N", 31), KeyDef("M", 27),
                KeyDef(",", 23, symbol = "<"), KeyDef(".", 19, symbol = ">"), KeyDef("/", 15, symbol = "?"),
                KeyDef("SHIFT", SHIFT, weight = 1.6f, modifier = true, style = KeyDef.SPECIAL),
                KeyDef("DELETE", 7, weight = 1.3f, style = KeyDef.SPECIAL),
            ),
            listOf(
                KeyDef.gap(2.5f),
                KeyDef("SPACE", SPACE, weight = 9f),
                KeyDef.gap(2.5f),
            ),
        ),
        theme = Themes.ELECTRON,
    )
}

/**
 * Atari 800XL keyboard. Key code = POKEY keyboard code (0-63); SHIFT, CONTROL,
 * BREAK, the console keys and RESET have codes from 64 (see atari.h). The
 * cursor keys are CONTROL with - = + *, so there are arrow keys for them too.
 */
object AtariLayout {
    const val SHIFT = 64
    const val CTRL = 65
    const val BREAK = 66
    const val START = 67
    const val SELECT = 68
    const val OPTION = 69
    const val RESET = 70
    const val RETURN = 0x0C
    const val SPACE = 0x21
    const val HELP = 0x11

    private fun fn(label: String, code: Int) = KeyDef(label, code, weight = 1.3f, style = KeyDef.FUNCTION)

    val layout = KeyboardLayout(
        "Atari 800XL",
        listOf(
            listOf(
                KeyDef("ESC", 0x1C, style = KeyDef.SPECIAL),
                KeyDef("1", 0x1F, symbol = "!"), KeyDef("2", 0x1E, symbol = "\""), KeyDef("3", 0x1A, symbol = "#"),
                KeyDef("4", 0x18, symbol = "$"), KeyDef("5", 0x1D, symbol = "%"), KeyDef("6", 0x1B, symbol = "&"),
                KeyDef("7", 0x33, symbol = "'"), KeyDef("8", 0x35, symbol = "@"), KeyDef("9", 0x30, symbol = "("),
                KeyDef("0", 0x32, symbol = ")"), KeyDef("<", 0x36, "CLEAR"), KeyDef(">", 0x37, "INSERT"),
                KeyDef("BACK\nS", 0x34, "DELETE", style = KeyDef.SPECIAL),
                KeyDef("BREAK", BREAK, style = KeyDef.SPECIAL),
                KeyDef.gap(0.3f), fn("RESET", RESET),
            ),
            listOf(
                KeyDef("TAB", 0x2C, weight = 1.4f, style = KeyDef.SPECIAL),
                KeyDef("Q", 0x2F), KeyDef("W", 0x2E), KeyDef("E", 0x2A), KeyDef("R", 0x28), KeyDef("T", 0x2D),
                KeyDef("Y", 0x2B), KeyDef("U", 0x0B), KeyDef("I", 0x0D), KeyDef("O", 0x08), KeyDef("P", 0x0A),
                KeyDef("-", 0x0E, "▲", "_"), KeyDef("=", 0x0F, "▼", "|"),
                KeyDef("RETURN", RETURN, weight = 1.6f, style = KeyDef.SPECIAL),
                KeyDef.gap(0.3f), fn("OPTION", OPTION),
            ),
            listOf(
                KeyDef("CONTROL", CTRL, weight = 1.7f, modifier = true, style = KeyDef.SPECIAL),
                KeyDef("A", 0x3F), KeyDef("S", 0x3E), KeyDef("D", 0x3A), KeyDef("F", 0x38), KeyDef("G", 0x3D),
                KeyDef("H", 0x39), KeyDef("J", 0x01), KeyDef("K", 0x05), KeyDef("L", 0x00),
                KeyDef(";", 0x02, symbol = ":"), KeyDef("+", 0x06, "◀", "\\"), KeyDef("*", 0x07, "▶", "^"),
                KeyDef("CAPS", 0x3C, weight = 1.3f, style = KeyDef.SPECIAL),
                KeyDef.gap(0.3f), fn("SELECT", SELECT),
            ),
            listOf(
                KeyDef("SHIFT", SHIFT, weight = 2.1f, modifier = true, style = KeyDef.SPECIAL),
                KeyDef("Z", 0x17), KeyDef("X", 0x16), KeyDef("C", 0x12), KeyDef("V", 0x10), KeyDef("B", 0x15),
                KeyDef("N", 0x23), KeyDef("M", 0x25),
                KeyDef(",", 0x20, symbol = "["), KeyDef(".", 0x22, symbol = "]"), KeyDef("/", 0x26, symbol = "?"),
                KeyDef("SHIFT", SHIFT, weight = 1.6f, modifier = true, style = KeyDef.SPECIAL),
                KeyDef("INV", 0x27, style = KeyDef.SPECIAL),
                KeyDef.gap(0.3f), fn("START", START),
            ),
            listOf(
                KeyDef("◀", 0x06, shift = CTRL, style = KeyDef.SPECIAL), KeyDef("▲", 0x0E, shift = CTRL, style = KeyDef.SPECIAL),
                KeyDef.gap(0.5f),
                KeyDef("SPACE", SPACE, weight = 8f),
                KeyDef.gap(0.5f),
                KeyDef("▼", 0x0F, shift = CTRL, style = KeyDef.SPECIAL), KeyDef("▶", 0x07, shift = CTRL, style = KeyDef.SPECIAL),
                KeyDef.gap(0.3f), fn("HELP", HELP),
            ),
        ),
        theme = Themes.ATARI800XL,
    )
}

/** Joystick interfaces a machine can emulate. */
enum class JoystickType(val label: String, val short: String) {
    KEMPSTON("Kempston", "Kemp"),
    SINCLAIR1("Sinclair 1 (6-0)", "Sinc1"),
    SINCLAIR2("Sinclair 2 (1-5)", "Sinc2"),
    CURSOR("Cursor / Protek (5-8, 0)", "Curs"),
    QAOP("QAOP + Space", "QAOP"),
    BBC_ANALOGUE("Analogue joystick", "Analog"),
    BBC_ZX_RETURN("Keys Z X : / + Return", "ZX:/"),
    BBC_ZX_SPACE("Keys Z X : / + Space", "ZX:/ Sp"),
    BBC_CURSOR("Cursor keys + Space", "Curs"),
    PET_KEYPAD("Keypad 8 4 6 2 + Space", "Keypad"),
    PET_USERPORT("User port joystick", "User"),
    LK201_ARROWS("Arrow keys + Space", "Arrows"),
    QL_CTL2("CTL2: cursor keys + Space", "CTL2"),
    QL_CTL1("CTL1: F1-F5", "CTL1"),
    AMSTRAD_PC("Amstrad joystick (keyboard socket)", "Joy"),
}

/**
 * ZX Spectrum 48K keyboard. Key code = half-row * 5 + bit, matching the
 * native Spectrum keyboard matrix (48K and 128K).
 */
object SpectrumLayout {
    const val CAPS = 0
    const val SYM = 36
    const val ENTER = 30
    const val SPACE = 35

    /** The original 48K rubber keyboard. */
    val layout = KeyboardLayout(
        "ZX Spectrum 48K",
        listOf(
            listOf(
                KeyDef("1", 15, "EDIT", "!"), KeyDef("2", 16, "CAPS LK", "@"), KeyDef("3", 17, "TRU VID", "#"),
                KeyDef("4", 18, "INV VID", "$"), KeyDef("5", 19, "◀", "%"), KeyDef("6", 24, "▼", "&"),
                KeyDef("7", 23, "▲", "'"), KeyDef("8", 22, "▶", "("), KeyDef("9", 21, "GRAPH", ")"),
                KeyDef("0", 20, "DELETE", "_"), KeyDef.gap(0.75f),
            ),
            listOf(
                KeyDef.gap(0.5f), KeyDef("Q", 10, "PLOT", "<="), KeyDef("W", 11, "DRAW", "<>"), KeyDef("E", 12, "REM", ">="),
                KeyDef("R", 13, "RUN", "<"), KeyDef("T", 14, "RAND", ">"), KeyDef("Y", 29, "RETURN", "AND"),
                KeyDef("U", 28, "IF", "OR"), KeyDef("I", 27, "INPUT", "AT"), KeyDef("O", 26, "POKE", ";"),
                KeyDef("P", 25, "PRINT", "\""), KeyDef.gap(0.25f),
            ),
            listOf(
                KeyDef.gap(0.75f), KeyDef("A", 5, "NEW", "STOP"), KeyDef("S", 6, "SAVE", "NOT"), KeyDef("D", 7, "DIM", "STEP"),
                KeyDef("F", 8, "FOR", "TO"), KeyDef("G", 9, "GO TO", "THEN"), KeyDef("H", 34, "GO SUB", "↑"),
                KeyDef("J", 33, "LOAD", "-"), KeyDef("K", 32, "LIST", "+"), KeyDef("L", 31, "LET", "="),
                KeyDef("ENTER", ENTER),
            ),
            listOf(
                KeyDef("CAPS\nSHIFT", CAPS, weight = 1.25f, modifier = true),
                KeyDef("Z", 1, "COPY", ":"), KeyDef("X", 2, "CLEAR", "£"), KeyDef("C", 3, "CONT", "?"),
                KeyDef("V", 4, "CLS", "/"), KeyDef("B", 39, "BORDER", "*"), KeyDef("N", 38, "NEXT", ","),
                KeyDef("M", 37, "PAUSE", "."),
                KeyDef("SYMB\nSHIFT", SYM, weight = 1f, modifier = true),
                KeyDef("SPACE", SPACE, "BREAK", weight = 1.5f),
            ),
        ),
        theme = Themes.SPECTRUM48,
        extendedMode = true,
    )

    // Number keys of the 128K / Spectrum+: symbols plus the colour each one selects.
    private val COLOUR_KEYS = listOf(
        KeyDef("1", 15, "BLUE", "!", keywordColor = 0xFF4F7BFF.toInt()),
        KeyDef("2", 16, "RED", "@", keywordColor = 0xFFFF4A3D.toInt()),
        KeyDef("3", 17, "MAGENTA", "#", keywordColor = 0xFFE557E5.toInt()),
        KeyDef("4", 18, "GREEN", "$", keywordColor = 0xFF3BD45A.toInt()),
        KeyDef("5", 19, "CYAN", "%", keywordColor = 0xFF3FD6E6.toInt()),
        KeyDef("6", 24, "YELLOW", "&", keywordColor = 0xFFF2E447.toInt()),
        KeyDef("7", 23, "WHITE", "'", keywordColor = 0xFFFFFFFF.toInt()),
        KeyDef("8", 22, "", "("),
        KeyDef("9", 21, "", ")"),
        KeyDef("0", 20, "BLACK", "_", keywordColor = 0xFF9A9A9A.toInt()),
    )

    private fun key(label: String) = layout.allKeys.first { it.label == label }
    private fun keys(labels: String) = labels.map { key(it.toString()) }

    /**
     * The 128K / Spectrum+ keyboard: same matrix, plus dedicated keys that
     * send the shift combinations the 48K needed (DELETE = CAPS SHIFT + 0, ...).
     */
    val layout128 = KeyboardLayout(
        "ZX Spectrum 128K",
        listOf(
            listOf(KeyDef("TRUE\nVIDEO", 17, shift = CAPS, weight = 1.5f, style = KeyDef.SPECIAL),
                KeyDef("INV.\nVIDEO", 18, shift = CAPS, weight = 1.5f, style = KeyDef.SPECIAL)) +
                COLOUR_KEYS + KeyDef("BREAK", SPACE, shift = CAPS, weight = 1f, style = KeyDef.SPECIAL),
            listOf(KeyDef("DELETE", 20, style = KeyDef.SPECIAL, shift = CAPS, weight = 2f), KeyDef("GRAPH", 21, style = KeyDef.SPECIAL, shift = CAPS, weight = 2f)) +
                keys("QWERTYUIOP"),
            listOf(KeyDef("EXTEND\nMODE", SYM, style = KeyDef.SPECIAL, shift = CAPS, weight = 2f), KeyDef("EDIT", 15, style = KeyDef.SPECIAL, shift = CAPS, weight = 1.5f)) +
                keys("ASDFGHJKL") + key("ENTER").copy(weight = 1.5f),
            listOf(KeyDef("CAPS\nSHIFT", CAPS, weight = 2f, modifier = true), KeyDef("CAPS\nLOCK", 16, style = KeyDef.SPECIAL, shift = CAPS, weight = 1.5f)) +
                keys("ZXCVBNM") + KeyDef(".", 37, shift = SYM) + KeyDef("CAPS\nSHIFT", CAPS, weight = 2.5f, modifier = true),
            listOf(
                KeyDef("SYMB\nSHIFT", SYM, weight = 1.5f, modifier = true),
                KeyDef(";", 26, shift = SYM), KeyDef("\"", 25, shift = SYM),
                KeyDef("◀", 19, shift = CAPS), KeyDef("▶", 22, shift = CAPS),
                KeyDef("SPACE", SPACE, weight = 4f),
                KeyDef("▲", 23, shift = CAPS), KeyDef("▼", 24, shift = CAPS),
                KeyDef(",", 38, shift = SYM),
                KeyDef("SYMB\nSHIFT", SYM, weight = 1.5f, modifier = true),
            ),
        ),
        theme = Themes.SPECTRUM128,
        extendedMode = true,
    )

    /**
     * The Amstrad +2 / +2A / +3 keyboard, as on the real ones: the 128's extra keys
     * at the ends of the rows, symbols printed over the letters and digits (no
     * BASIC keywords), a tall ENTER, and the cursor keys beside the space bar.
     */
    private fun plus2(theme: KeyTheme, name: String): KeyboardLayout {
        fun d(label: String, sym: String) = key(label).copy(symbol = sym, keyword = "")
        fun l(label: String, sym: String = "") = key(label).copy(symbol = sym, keyword = "")
        fun sp(label: String, code: Int, w: Float, shift: Int = CAPS) =
            KeyDef(label, code, shift = shift, weight = w, style = KeyDef.SPECIAL)
        return KeyboardLayout(name, listOf(
            listOf(sp("TRUE\nVIDEO", 17, 1f), sp("INV\nVIDEO", 18, 1f),
                d("1", "!"), d("2", "@"), d("3", "#"), d("4", "$"), d("5", "%"), d("6", "&"), d("7", "'"),
                d("8", "("), d("9", ")"), d("0", "_").copy(label = "Ø"), sp("BREAK", SPACE, 1.5f)),
            listOf(sp("DELETE", 20, 1.5f), sp("GRAPH", 21, 1f),
                l("Q"), l("W"), l("E"), l("R", "<"), l("T", ">"), l("Y"), l("U"), l("I"), l("O"), l("P"),
                KeyDef("", ENTER, weight = 1f, style = KeyDef.SPECIAL)),
            listOf(sp("EXTEND\nMODE", SYM, 1.75f), sp("EDIT", 15, 1f),
                l("A"), l("S"), l("D"), l("F"), l("G"), l("H", "↑"), l("J", "-"), l("K", "+"), l("L", "="),
                KeyDef("ENTER", ENTER, weight = 1.75f, style = KeyDef.SPECIAL)),
            listOf(KeyDef("CAPS SHIFT", CAPS, weight = 2.25f, modifier = true, style = KeyDef.SPECIAL), sp("CAPS\nLOCK", 16, 1f),
                l("Z", ":"), l("X", "£"), l("C", "?"), l("V", "/"), l("B", "*"), l("N"), l("M"),
                KeyDef(".", 37, shift = SYM), KeyDef("CAPS SHIFT", CAPS, weight = 2.25f, modifier = true, style = KeyDef.SPECIAL)),
            listOf(KeyDef("SYMB\nSHIFT", SYM, weight = 1.25f, modifier = true, style = KeyDef.SPECIAL),
                KeyDef(";", 26, shift = SYM), KeyDef("\"", 25, shift = SYM),
                KeyDef("◀", 19, shift = CAPS), KeyDef("▶", 22, shift = CAPS),
                KeyDef("", SPACE, weight = 4f),
                KeyDef("▲", 23, shift = CAPS), KeyDef("▼", 24, shift = CAPS),
                KeyDef(",", 38, shift = SYM),
                KeyDef("SYMB\nSHIFT", SYM, weight = 1.25f, modifier = true, style = KeyDef.SPECIAL)),
        ), theme = theme, extendedMode = true)
    }

    private val byModel = ModelLayouts { m ->
        val t = Themes.SPECTRUM128
        // Amstrad's +2 (grey) and +2A/+3 (black): white italic legends, the Sinclair badge.
        val grey = t.copy(case = 0xFF46474B.toInt(), key = 0xFF35363A.toInt(), special = 0xFF35363A.toInt(),
            keyword = 0xFFE6E6E6.toInt(), symbol = 0xFFE6E6E6.toInt(), cornerSymbols = false, stripes = emptyList(),
            brand = "sinclair  ", brandColor = 0xFFE0503A.toInt(), brandAccentColor = 0xFFF2F2F2.toInt())
        val black = grey.copy(case = 0xFF1F1F21.toInt(), key = 0xFF2B2B2E.toInt(), special = 0xFF2B2B2E.toInt())
        when (m) {
            2 -> plus2(grey.copy(brandAccent = "ZX Spectrum +2"), "ZX Spectrum +2")
            4 -> plus2(black.copy(brandAccent = "ZX Spectrum +2A"), "ZX Spectrum +2A")
            3 -> plus2(black.copy(brandAccent = "ZX Spectrum +3"), "ZX Spectrum +3")
            5 -> layout128.rebranded(t.copy(brand = "PENTAGON ", brandAccent = "128", stripes = emptyList()), "Pentagon 128")
            else -> layout128
        }
    }
    fun layoutFor(model: Int) = if (model == 48 || model == 16) layout else byModel[model]

    /** In the 128K menu/editor the controls become cursor keys, with fire as ENTER. */
    fun menuKeys(bits: Int): List<Int> {
        val keys = ArrayList<Int>(4)
        if (bits and NativeMachine.JOY_UP != 0) keys += listOf(CAPS, 23)      // CAPS + 7
        if (bits and NativeMachine.JOY_DOWN != 0) keys += listOf(CAPS, 24)    // CAPS + 6
        if (bits and NativeMachine.JOY_LEFT != 0) keys += listOf(CAPS, 19)    // CAPS + 5
        if (bits and NativeMachine.JOY_RIGHT != 0) keys += listOf(CAPS, 22)   // CAPS + 8
        if (bits and NativeMachine.JOY_FIRE != 0) keys += ENTER
        return keys.distinct()
    }

    /** Keys pressed for a joystick state (non-Kempston interfaces). */
    fun joystickKeys(type: JoystickType, bits: Int): List<Int> {
        val (up, down, left, right, fire) = when (type) {
            JoystickType.SINCLAIR1 -> listOf(21, 22, 24, 23, 20)    // 9 8 6 7 0
            JoystickType.SINCLAIR2 -> listOf(18, 17, 15, 16, 19)    // 4 3 1 2 5
            JoystickType.CURSOR -> listOf(23, 24, 19, 22, 20)       // 7 6 5 8 0
            JoystickType.QAOP -> listOf(10, 5, 26, 25, SPACE)       // Q A O P space
            else -> return emptyList()
        }
        val keys = ArrayList<Int>(5)
        if (bits and NativeMachine.JOY_UP != 0) keys += up
        if (bits and NativeMachine.JOY_DOWN != 0) keys += down
        if (bits and NativeMachine.JOY_LEFT != 0) keys += left
        if (bits and NativeMachine.JOY_RIGHT != 0) keys += right
        if (bits and NativeMachine.JOY_FIRE != 0) keys += fire
        return keys
    }

    /** Physical (Bluetooth/USB) keyboard support: Android key code -> Spectrum keys. */
    fun physicalKey(keyCode: Int): IntArray? {
        val ev = android.view.KeyEvent(android.view.KeyEvent.ACTION_DOWN, keyCode)
        return when (keyCode) {
            android.view.KeyEvent.KEYCODE_ENTER, android.view.KeyEvent.KEYCODE_NUMPAD_ENTER -> intArrayOf(ENTER)
            android.view.KeyEvent.KEYCODE_SPACE -> intArrayOf(SPACE)
            android.view.KeyEvent.KEYCODE_SHIFT_LEFT, android.view.KeyEvent.KEYCODE_SHIFT_RIGHT -> intArrayOf(CAPS)
            android.view.KeyEvent.KEYCODE_CTRL_LEFT, android.view.KeyEvent.KEYCODE_CTRL_RIGHT,
            android.view.KeyEvent.KEYCODE_ALT_LEFT, android.view.KeyEvent.KEYCODE_ALT_RIGHT -> intArrayOf(SYM)
            android.view.KeyEvent.KEYCODE_DEL -> intArrayOf(CAPS, 20)
            else -> {
                val ch = ev.displayLabel.uppercaseChar()
                val k = layout.allKeys.firstOrNull { it.label.length == 1 && it.label[0] == ch }
                k?.let { intArrayOf(it.code) }
            }
        }
    }
}

/**
 * IBM PC/XT and Tandy 1000 keyboards. Key code = XT scan code; 0x1xx are the
 * separate cursor and editing keys (0x100 + the keypad key they stand for) and
 * F11/F12, which the Tandy keyboard has and the native core translates.
 */
object PcLayout {
    const val ESC = 0x01
    const val ENTER = 0x1C
    const val CTRL = 0x1D
    const val LSHIFT = 0x2A
    const val RSHIFT = 0x36
    const val ALT = 0x38
    const val WIN = 0x15B
    const val SPACE = 0x39
    const val CAPS = 0x3A
    const val UP = 0x148
    const val DOWN = 0x150
    const val LEFT = 0x14B
    const val RIGHT = 0x14D

    private fun f(n: Int) = KeyDef("F$n", if (n <= 10) 0x3A + n else 0x156 + n - 10, style = KeyDef.FUNCTION)
    private fun s(label: String, code: Int, w: Float = 1f, mod: Boolean = false) =
        KeyDef(label, code, weight = w, modifier = mod, style = KeyDef.SPECIAL)
    private fun letters(row: String, first: Int) = row.mapIndexed { i, ch -> KeyDef(ch.toString(), first + i) }

    private fun rows(tandy: Boolean): List<List<KeyDef>> = listOf(
        listOf(s("Esc", ESC, 1.2f)) + (1..(if (tandy) 12 else 10)).map { f(it) } +
            listOf(KeyDef.gap(if (tandy) 1.6f else 3.6f), s("PrtSc", 0x37), s("Num", 0x45), s("Scroll", 0x46)),
        listOf(
            KeyDef("`", 0x29, symbol = "~"), KeyDef("1", 0x02, symbol = "!"), KeyDef("2", 0x03, symbol = "@"),
            KeyDef("3", 0x04, symbol = "#"), KeyDef("4", 0x05, symbol = "$"), KeyDef("5", 0x06, symbol = "%"),
            KeyDef("6", 0x07, symbol = "^"), KeyDef("7", 0x08, symbol = "&"), KeyDef("8", 0x09, symbol = "*"),
            KeyDef("9", 0x0A, symbol = "("), KeyDef("0", 0x0B, symbol = ")"), KeyDef("-", 0x0C, symbol = "_"),
            KeyDef("=", 0x0D, symbol = "+"), s("⌫", 0x0E, 1.5f),
            KeyDef.gap(0.3f), s("Ins", 0x152), s("Home", 0x147), s("PgUp", 0x149),
        ),
        listOf(s("Tab", 0x0F, 1.5f)) + letters("QWERTYUIOP", 0x10) + listOf(
            KeyDef("[", 0x1A, symbol = "{"), KeyDef("]", 0x1B, symbol = "}"), KeyDef("\\", 0x2B, symbol = "|"),
            KeyDef.gap(0.3f), s("Del", 0x153), s("End", 0x14F), s("PgDn", 0x151),
        ),
        listOf(s("Ctrl", CTRL, 1.8f, true)) + letters("ASDFGHJKL", 0x1E) + listOf(
            KeyDef(";", 0x27, symbol = ":"), KeyDef("'", 0x28, symbol = "\""), s("Enter", ENTER, 1.7f),
            KeyDef.gap(1.3f), s("↑", UP), KeyDef.gap(1f),
        ),
        listOf(s("Shift", LSHIFT, 2.3f, true)) + letters("ZXCVBNM", 0x2C) + listOf(
            KeyDef(",", 0x33, symbol = "<"), KeyDef(".", 0x34, symbol = ">"), KeyDef("/", 0x35, symbol = "?"),
            s("Shift", RSHIFT, 2.2f, true),
            KeyDef.gap(0.3f), s("←", LEFT), s("↓", DOWN), s("→", RIGHT),
        ),
        listOf(s("Caps", CAPS, 1.8f), s("Alt", ALT, 1.5f, true), KeyDef("", SPACE, weight = 9f),
            s("Alt", ALT, 1.5f, true), KeyDef.gap(0.3f + 0.7f), s("Ctrl", CTRL, 1.5f, true), KeyDef.gap(1.5f)),
    )

    /** Bigger keys: no cursor/editing block, arrows along the bottom row. */
    private fun compactRows(tandy: Boolean): List<List<KeyDef>> {
        val full = rows(tandy)
        val main = full.subList(1, 5).map { row -> row.takeWhile { !it.isGap } }
        val top = listOf(s("Esc", ESC, 1.2f)) + (1..(if (tandy) 12 else 10)).map { f(it) } +
            listOf(KeyDef.gap(0.3f), s("Del", 0x153)) + (if (tandy) emptyList() else listOf(s("Home", 0x147), s("End", 0x14F)))
        val bottom = listOf(s("Caps", CAPS, 1.5f), s("Alt", ALT, 1.3f, true), KeyDef("", SPACE, weight = 6.7f),
            s("Alt", ALT, 1.0f, true), s("←", LEFT), s("↑", UP), s("↓", DOWN), s("→", RIGHT))
        return listOf(top) + main + listOf(bottom)
    }

    /**
     * The real 83-key PC/XT keyboard: function keys in two columns on the left,
     * and the numeric keypad doubling as the cursor keys (Num Lock off).
     */
    private fun xtRows(): List<List<KeyDef>> {
        fun fk(a: Int) = listOf(f(a), f(a + 1), KeyDef.gap(0.3f))
        fun kp(label: String, code: Int, alt: String = "", w: Float = 1f) = KeyDef(label, code, keyword = alt, weight = w)
        val g = KeyDef.gap(0.3f)
        return listOf(
            fk(1) + listOf(s("Esc", ESC),
                KeyDef("1", 0x02, symbol = "!"), KeyDef("2", 0x03, symbol = "@"), KeyDef("3", 0x04, symbol = "#"),
                KeyDef("4", 0x05, symbol = "$"), KeyDef("5", 0x06, symbol = "%"), KeyDef("6", 0x07, symbol = "^"),
                KeyDef("7", 0x08, symbol = "&"), KeyDef("8", 0x09, symbol = "*"), KeyDef("9", 0x0A, symbol = "("),
                KeyDef("0", 0x0B, symbol = ")"), KeyDef("-", 0x0C, symbol = "_"), KeyDef("=", 0x0D, symbol = "+"),
                s("⌫", 0x0E, 1.5f), g, s("Num Lock", 0x45, 2f), s("Scroll", 0x46, 2f)),
            fk(3) + listOf(s("Tab", 0x0F, 1.5f)) + letters("QWERTYUIOP", 0x10) + listOf(
                KeyDef("[", 0x1A, symbol = "{"), KeyDef("]", 0x1B, symbol = "}"), KeyDef.gap(1f), g,
                kp("7", 0x47, "Home"), kp("8", 0x48, "↑"), kp("9", 0x49, "PgUp"), s("−", 0x4A)),
            fk(5) + listOf(s("Ctrl", CTRL, 1.5f, true)) + letters("ASDFGHJKL", 0x1E) + listOf(
                KeyDef(";", 0x27, symbol = ":"), KeyDef("'", 0x28, symbol = "\""), KeyDef("`", 0x29, symbol = "~"),
                s("↵", ENTER), g,
                kp("4", 0x4B, "←"), kp("5", 0x4C), kp("6", 0x4D, "→"), s("+", 0x4E)),
            fk(7) + listOf(s("Shift", LSHIFT, 1.2f, true), KeyDef("\\", 0x2B, symbol = "|")) + letters("ZXCVBNM", 0x2C) + listOf(
                KeyDef(",", 0x33, symbol = "<"), KeyDef(".", 0x34, symbol = ">"), KeyDef("/", 0x35, symbol = "?"),
                s("Shift", RSHIFT, 1.3f, true), s("PrtSc", 0x37), g,
                kp("1", 0x4F, "End"), kp("2", 0x50, "↓"), kp("3", 0x51, "PgDn"), KeyDef.gap(1f)),
            fk(9) + listOf(s("Alt", ALT, 1.5f, true), KeyDef("", SPACE, weight = 11f), s("Caps Lock", CAPS, 2f), g,
                kp("0", 0x52, "Ins", 2f), kp(".", 0x53, "Del"), KeyDef.gap(1f)),
        )
    }

    /** The 101-key AT keyboard of a 486: editing block, arrows and numeric keypad. */
    private fun at101Rows(): List<List<KeyDef>> {
        fun fk(n: Int) = KeyDef("F$n", if (n <= 10) 0x3A + n else 0x4C + n, style = KeyDef.FUNCTION)
        fun kp(label: String, code: Int, alt: String = "", w: Float = 1f) = KeyDef(label, code, keyword = alt, weight = w)
        val g = KeyDef.gap(0.3f)
        return listOf(
            listOf(s("Esc", ESC), KeyDef.gap(0.6f)) + (1..4).map { fk(it) } + listOf(KeyDef.gap(0.4f)) + (5..8).map { fk(it) } +
                listOf(KeyDef.gap(0.4f)) + (9..12).map { fk(it) } +
                listOf(g, s("PrtSc", 0x201), s("Scroll", 0x46), s("Pause", 0x200), g, KeyDef.leds(4.6f)),
            listOf(
                KeyDef("`", 0x29, symbol = "~"), KeyDef("1", 0x02, symbol = "!"), KeyDef("2", 0x03, symbol = "@"),
                KeyDef("3", 0x04, symbol = "#"), KeyDef("4", 0x05, symbol = "$"), KeyDef("5", 0x06, symbol = "%"),
                KeyDef("6", 0x07, symbol = "^"), KeyDef("7", 0x08, symbol = "&"), KeyDef("8", 0x09, symbol = "*"),
                KeyDef("9", 0x0A, symbol = "("), KeyDef("0", 0x0B, symbol = ")"), KeyDef("-", 0x0C, symbol = "_"),
                KeyDef("=", 0x0D, symbol = "+"), s("⌫", 0x0E, 2f),
                g, s("Ins", 0x152), s("Home", 0x147), s("PgUp", 0x149),
                g, s("Num", 0x45), s("/", 0x135), s("*", 0x37), s("−", 0x4A),
            ),
            listOf(s("Tab", 0x0F, 1.5f)) + letters("QWERTYUIOP", 0x10) + listOf(
                KeyDef("[", 0x1A, symbol = "{"), KeyDef("]", 0x1B, symbol = "}"), KeyDef("\\", 0x2B, symbol = "|", weight = 1.5f),
                g, s("Del", 0x153), s("End", 0x14F), s("PgDn", 0x151),
                g, kp("7", 0x47, "Home"), kp("8", 0x48, "↑"), kp("9", 0x49, "PgUp"), s("+", 0x4E),
            ),
            listOf(s("Caps", CAPS, 1.75f)) + letters("ASDFGHJKL", 0x1E) + listOf(
                KeyDef(";", 0x27, symbol = ":"), KeyDef("'", 0x28, symbol = "\""), s("Enter", ENTER, 2.25f),
                g, KeyDef.gap(3f),
                g, kp("4", 0x4B, "←"), kp("5", 0x4C), kp("6", 0x4D, "→"), KeyDef.gap(1f),
            ),
            listOf(s("Shift", LSHIFT, 2.25f, true)) + letters("ZXCVBNM", 0x2C) + listOf(
                KeyDef(",", 0x33, symbol = "<"), KeyDef(".", 0x34, symbol = ">"), KeyDef("/", 0x35, symbol = "?"),
                s("Shift", RSHIFT, 2.75f, true),
                g, KeyDef.gap(1f), s("↑", UP), KeyDef.gap(1f),
                g, kp("1", 0x4F, "End"), kp("2", 0x50, "↓"), kp("3", 0x51, "PgDn"), s("Enter", 0x11C),
            ),
            listOf(s("Ctrl", CTRL, 1.5f, true), KeyDef.gap(1f), s("Alt", ALT, 1.5f, true), KeyDef("", SPACE, weight = 7f),
                s("Alt", 0x138, 1.5f, true), KeyDef.gap(1f), s("Ctrl", 0x11D, 1.5f, true),
                g, s("←", LEFT), s("↓", DOWN), s("→", RIGHT),
                g, kp("0", 0x52, "Ins", 2f), kp(".", 0x53, "Del"), KeyDef.gap(1f)),
        )
    }

    /** The 101-key keyboard without the keypad and editing block, for bigger keys. */
    private fun at101CompactRows(): List<List<KeyDef>> {
        fun fk(n: Int) = KeyDef("F$n", if (n <= 10) 0x3A + n else 0x4C + n, style = KeyDef.FUNCTION)
        val full = at101Rows()
        val main = full.subList(1, 5).map { row -> row.takeWhile { !it.isGap } }
        val top = listOf(s("Esc", ESC), KeyDef.gap(0.5f)) + (1..12).map { fk(it) } + listOf(KeyDef.gap(0.5f), s("Del", 0x153))
        val bottom = listOf(s("Ctrl", CTRL, 1.4f, true), s("Alt", ALT, 1.3f, true), KeyDef("", SPACE, weight = 7.1f),
            s("Alt", 0x138, 1.2f, true), s("←", LEFT), s("↑", UP), s("↓", DOWN), s("→", RIGHT))
        return listOf(top) + main + listOf(bottom)
    }

    val at101 = KeyboardLayout("486 PC", at101Rows(), theme = Themes.PC_AT101)
    val at101Compact = KeyboardLayout("486 PC", at101CompactRows(), theme = Themes.PC_AT101)

    /** The Pentium's: the same with Windows and menu keys beside the space bar. */
    private fun with104(rows: List<List<KeyDef>>, bottom: List<KeyDef>) = rows.dropLast(1) + listOf(bottom + rows.last().dropWhile { it.code != LEFT }.let { listOf(KeyDef.gap(0.3f)) + it })
    val at104 = KeyboardLayout("Pentium PC", with104(at101Rows(), listOf(s("Ctrl", CTRL, 1.5f, true), s("Win", WIN, 1.25f), s("Alt", ALT, 1.25f, true),
        KeyDef("", SPACE, weight = 5.75f), s("Alt", 0x138, 1.25f, true), s("Win", 0x15C, 1.25f), s("Menu", 0x15D, 1.25f), s("Ctrl", 0x11D, 1.5f, true))), theme = Themes.PC_AT104)
    val at104Compact = KeyboardLayout("Pentium PC", at101CompactRows().dropLast(1) + listOf(listOf(s("Ctrl", CTRL, 1.4f, true), s("Win", WIN, 1.1f), s("Alt", ALT, 1.2f, true),
        KeyDef("", SPACE, weight = 6.1f), s("Alt", 0x138, 1.2f, true), s("←", LEFT), s("↑", UP), s("↓", DOWN), s("→", RIGHT))), theme = Themes.PC_AT104)

    val xt = KeyboardLayout("IBM PC/XT", xtRows(), theme = Themes.IBM_XT)
    val xtCompact = KeyboardLayout("IBM PC/XT", compactRows(false), theme = Themes.IBM_XT)
    val tandyCompact = KeyboardLayout("Tandy 1000", compactRows(true), theme = Themes.TANDY1000)
    val tandy = KeyboardLayout("Tandy 1000", rows(true), theme = Themes.TANDY1000)
}

/** Atari ST (UK): keys send the IKBD scan codes. */
object AtariStLayout {
    const val ESC = 0x01
    const val RETURN = 0x1C
    const val CTRL = 0x1D
    const val LSHIFT = 0x2A
    const val RSHIFT = 0x36
    const val ALT = 0x38
    const val SPACE = 0x39
    const val CAPS = 0x3A
    const val UP = 0x48
    const val DOWN = 0x50
    const val LEFT = 0x4B
    const val RIGHT = 0x4D
    const val HELP = 0x62
    const val UNDO = 0x61

    private fun f(n: Int) = KeyDef("F$n", 0x3A + n, style = KeyDef.FUNCTION)
    private fun s(label: String, code: Int, w: Float = 1f, mod: Boolean = false) =
        KeyDef(label, code, weight = w, modifier = mod, style = KeyDef.SPECIAL)
    private fun letters(row: String, first: Int) = row.mapIndexed { i, ch -> KeyDef(ch.toString(), first + i) }
    private val digits = listOf(
        KeyDef("1", 0x02, symbol = "!"), KeyDef("2", 0x03, symbol = "\""), KeyDef("3", 0x04, symbol = "£"),
        KeyDef("4", 0x05, symbol = "$"), KeyDef("5", 0x06, symbol = "%"), KeyDef("6", 0x07, symbol = "^"),
        KeyDef("7", 0x08, symbol = "&"), KeyDef("8", 0x09, symbol = "*"), KeyDef("9", 0x0A, symbol = "("),
        KeyDef("0", 0x0B, symbol = ")"), KeyDef("-", 0x0C, symbol = "_"), KeyDef("=", 0x0D, symbol = "+"),
    )
    private val g = KeyDef.gap(0.3f)

    /** The whole 1040 STF keyboard: main block, cursor block and keypad. */
    private fun fullRows(): List<List<KeyDef>> = listOf(
        listOf(KeyDef.gap(1.5f)) + (1..10).map { f(it) } + listOf(KeyDef.gap(11.6f)),
        listOf(s("Esc", ESC)) + digits + listOf(KeyDef("`", 0x29, symbol = "¬"), s("⌫", 0x0E, 1.5f), g,
            s("Help", HELP, 1.5f), s("Undo", UNDO, 1.5f), g,
            s("(", 0x63), s(")", 0x64), s("/", 0x65), s("*", 0x66)),
        listOf(s("Tab", 0x0F, 1.5f)) + letters("QWERTYUIOP", 0x10) + listOf(
            KeyDef("[", 0x1A, symbol = "{"), KeyDef("]", 0x1B, symbol = "}"), s("↵", RETURN, 1f), s("Del", 0x53), g,
            s("Ins", 0x52), s("↑", UP), s("Clr", 0x47), g,
            KeyDef("7", 0x67), KeyDef("8", 0x68), KeyDef("9", 0x69), s("−", 0x4A)),
        listOf(s("Control", CTRL, 1.8f, true)) + letters("ASDFGHJKL", 0x1E) + listOf(
            KeyDef(";", 0x27, symbol = ":"), KeyDef("'", 0x28, symbol = "@"), s("Return", RETURN, 1.7f),
            KeyDef("#", 0x2B, symbol = "~"), g,
            s("←", LEFT), s("↓", DOWN), s("→", RIGHT), g,
            KeyDef("4", 0x6A), KeyDef("5", 0x6B), KeyDef("6", 0x6C), s("+", 0x4E)),
        listOf(s("Shift", LSHIFT, 1.3f, true), KeyDef("\\", 0x60, symbol = "|")) + letters("ZXCVBNM", 0x2C) + listOf(
            KeyDef(",", 0x33, symbol = "<"), KeyDef(".", 0x34, symbol = ">"), KeyDef("/", 0x35, symbol = "?"),
            s("Shift", RSHIFT, 3.2f, true), g, KeyDef.gap(3f), g,
            KeyDef("1", 0x6D), KeyDef("2", 0x6E), KeyDef("3", 0x6F), s("Enter", 0x72)),
        listOf(KeyDef.gap(1f), s("Alternate", ALT, 1.8f, true), KeyDef("", SPACE, weight = 9.5f),
            s("Caps", CAPS, 1.8f), KeyDef.gap(1.4f), g, KeyDef.gap(3f), g,
            KeyDef("0", 0x70, weight = 2f), KeyDef(".", 0x71), s("Enter", 0x72)),
    )

    /** Bigger keys: just the main block, with Help, Undo and the arrows along the edges. */
    private fun compactRows(): List<List<KeyDef>> = listOf(
        listOf(s("Esc", ESC)) + (1..10).map { f(it) } + listOf(s("Help", HELP, 1.75f), s("Undo", UNDO, 1.75f)),
        digits + listOf(KeyDef("`", 0x29, symbol = "¬"), s("⌫", 0x0E, 1.5f)),
        listOf(s("Tab", 0x0F, 1.5f)) + letters("QWERTYUIOP", 0x10) + listOf(
            KeyDef("[", 0x1A, symbol = "{"), KeyDef("]", 0x1B, symbol = "}"), s("Del", 0x53)),
        listOf(s("Ctrl", CTRL, 1.3f, true)) + letters("ASDFGHJKL", 0x1E) + listOf(
            KeyDef(";", 0x27, symbol = ":"), KeyDef("'", 0x28, symbol = "@"), KeyDef("#", 0x2B, symbol = "~"),
            s("Return", RETURN, 1.2f)),
        listOf(s("Shift", LSHIFT, 1.3f, true), KeyDef("\\", 0x60, symbol = "|")) + letters("ZXCVBNM", 0x2C) + listOf(
            KeyDef(",", 0x33, symbol = "<"), KeyDef(".", 0x34, symbol = ">"), KeyDef("/", 0x35, symbol = "?"),
            s("Shift", RSHIFT, 2.2f, true)),
        listOf(s("Caps", CAPS, 1.5f), s("Alt", ALT, 1.3f, true), KeyDef("", SPACE, weight = 7.7f),
            s("←", LEFT), s("↑", UP), s("↓", DOWN), s("→", RIGHT)),
    )

    val full = KeyboardLayout("Atari ST", fullRows(), theme = Themes.ATARI_ST)
    val compact = KeyboardLayout("Atari ST", compactRows(), theme = Themes.ATARI_ST)
}

/** Macintosh Plus keyboard (M0110A): keys send Mac key codes; keypad and arrows are 0x40 and up. */
object MacLayout {
    const val RETURN = 0x24
    const val SPACE = 0x31
    const val COMMAND = 0x37
    const val SHIFT = 0x38
    const val CAPS = 0x39
    const val OPTION = 0x3A
    const val UP = 0x4D
    const val DOWN = 0x48
    const val LEFT = 0x46
    const val RIGHT = 0x42

    private fun s(label: String, code: Int, w: Float = 1f, mod: Boolean = false) =
        KeyDef(label, code, weight = w, modifier = mod, style = KeyDef.SPECIAL)
    private fun k(label: String, code: Int, sym: String = "") = KeyDef(label, code, symbol = sym)
    private fun kp(label: String, code: Int, w: Float = 1f) = KeyDef(label, code, weight = w)
    private val g = KeyDef.gap(0.3f)

    private fun rows(): List<List<KeyDef>> = listOf(
        listOf(k("`", 0x32, "~"), k("1", 0x12, "!"), k("2", 0x13, "@"), k("3", 0x14, "#"), k("4", 0x15, "$"),
            k("5", 0x17, "%"), k("6", 0x16, "^"), k("7", 0x1A, "&"), k("8", 0x1C, "*"), k("9", 0x19, "("),
            k("0", 0x1D, ")"), k("-", 0x1B, "_"), k("=", 0x18, "+"), s("⌫", 0x33, 1.5f), g,
            s("Clear", 0x47), kp("=", 0x51), kp("/", 0x4B), kp("*", 0x43)),
        listOf(s("Tab", 0x30, 1.5f), k("Q", 0x0C), k("W", 0x0D), k("E", 0x0E), k("R", 0x0F), k("T", 0x11),
            k("Y", 0x10), k("U", 0x20), k("I", 0x22), k("O", 0x1F), k("P", 0x23), k("[", 0x21, "{"),
            k("]", 0x1E, "}"), k("\\", 0x2A, "|"), g,
            kp("7", 0x59), kp("8", 0x5B), kp("9", 0x5C), kp("−", 0x4E)),
        listOf(s("Caps", CAPS, 1.8f, true), k("A", 0x00), k("S", 0x01), k("D", 0x02), k("F", 0x03), k("G", 0x05),
            k("H", 0x04), k("J", 0x26), k("K", 0x28), k("L", 0x25), k(";", 0x29, ":"), k("'", 0x27, "\""),
            s("Return", RETURN, 1.7f), g,
            kp("4", 0x56), kp("5", 0x57), kp("6", 0x58), kp("+", 0x45)),
        listOf(s("Shift", SHIFT, 2.3f, true), k("Z", 0x06), k("X", 0x07), k("C", 0x08), k("V", 0x09), k("B", 0x0B),
            k("N", 0x2D), k("M", 0x2E), k(",", 0x2B, "<"), k(".", 0x2F, ">"), k("/", 0x2C, "?"),
            s("Shift", SHIFT, 1.2f, true), s("↑", UP), g,
            kp("1", 0x53), kp("2", 0x54), kp("3", 0x55), s("Enter", 0x4C)),
        listOf(s("Option", OPTION, 1.5f, true), s("⌘", COMMAND, 1.5f, true), KeyDef("", SPACE, weight = 8.5f),
            s("←", LEFT), s("→", RIGHT), s("↓", DOWN), g,
            kp("0", 0x52, 2f), kp(".", 0x41), s("Enter", 0x4C)),
    )

    val plus = KeyboardLayout("Macintosh Plus", rows(), theme = Themes.MAC_PLUS)
    /** The 512Ke's badge just says Macintosh. */
    val mac512 = plus.rebranded(Themes.MAC_PLUS.copy(brand = "Macintosh", brandAccent = ""), "Macintosh 512Ke")
}

/** The Apple USB Keyboard that came with the iMac: keys send the codes of Apple's desktop bus. */
object IMacLayout {
    const val ESC = 0x35; const val CONTROL = 0x36; const val POWER = 0x7F
    const val UP = 0x3E; const val DOWN = 0x3D; const val LEFT = 0x3B; const val RIGHT = 0x3C

    private fun s(label: String, code: Int, w: Float = 1f, mod: Boolean = false) = KeyDef(label, code, weight = w, modifier = mod, style = KeyDef.SPECIAL)
    private fun f(label: String, code: Int, w: Float = 1f) = KeyDef(label, code, weight = w, style = KeyDef.FUNCTION)
    private fun k(label: String, code: Int, sym: String = "") = KeyDef(label, code, symbol = sym)
    private fun kp(label: String, code: Int, w: Float = 1f) = KeyDef(label, code, weight = w)
    private val g = KeyDef.gap(0.3f)

    private val top = listOf(f("esc", ESC), f("F1", 0x7A), f("F2", 0x78), f("F3", 0x63), f("F4", 0x76), f("F5", 0x60), f("F6", 0x61),
        f("F7", 0x62), f("F8", 0x64), f("F9", 0x65), f("F10", 0x6D), f("F11", 0x67), f("F12", 0x6F))
    private val digits = listOf(k("`", 0x32, "~"), k("1", 0x12, "!"), k("2", 0x13, "@"), k("3", 0x14, "#"), k("4", 0x15, "$"),
        k("5", 0x17, "%"), k("6", 0x16, "^"), k("7", 0x1A, "&"), k("8", 0x1C, "*"), k("9", 0x19, "("),
        k("0", 0x1D, ")"), k("-", 0x1B, "_"), k("=", 0x18, "+"), s("delete", 0x33, 1.5f))
    private val q = listOf(s("tab", 0x30, 1.5f), k("Q", 0x0C), k("W", 0x0D), k("E", 0x0E), k("R", 0x0F), k("T", 0x11),
        k("Y", 0x10), k("U", 0x20), k("I", 0x22), k("O", 0x1F), k("P", 0x23), k("[", 0x21, "{"), k("]", 0x1E, "}"), k("\\", 0x2A, "|"))
    private val a = listOf(s("caps lock", MacLayout.CAPS, 1.8f, true), k("A", 0x00), k("S", 0x01), k("D", 0x02), k("F", 0x03), k("G", 0x05),
        k("H", 0x04), k("J", 0x26), k("K", 0x28), k("L", 0x25), k(";", 0x29, ":"), k("'", 0x27, "\""), s("return", MacLayout.RETURN, 1.7f))
    private val z = listOf(s("shift", MacLayout.SHIFT, 2.25f, true), k("Z", 0x06), k("X", 0x07), k("C", 0x08), k("V", 0x09), k("B", 0x0B),
        k("N", 0x2D), k("M", 0x2E), k(",", 0x2B, "<"), k(".", 0x2F, ">"), k("/", 0x2C, "?"), s("shift", MacLayout.SHIFT, 2.25f, true))
    private fun bottom(space: Float) = listOf(s("ctrl", CONTROL, 1.2f, true), s("option", MacLayout.OPTION, 1.3f, true), s("⌘", MacLayout.COMMAND, 1.5f, true),
        KeyDef("", MacLayout.SPACE, weight = space), s("⌘", MacLayout.COMMAND, 1.5f, true))

    val full = KeyboardLayout("iMac G3", listOf(
        top + listOf(KeyDef.gap(1.5f), g, s("help", 0x72), s("home", 0x73), s("pg up", 0x74), s("power", POWER)),
        digits + listOf(g, s("clear", 0x47), kp("=", 0x51), kp("/", 0x4B), kp("*", 0x43)),
        q + listOf(g, kp("7", 0x59), kp("8", 0x5B), kp("9", 0x5C), kp("−", 0x4E)),
        a + listOf(g, kp("4", 0x56), kp("5", 0x57), kp("6", 0x58), kp("+", 0x45)),
        z + listOf(g, kp("1", 0x53), kp("2", 0x54), kp("3", 0x55), s("enter", 0x4C)),
        bottom(5f) + listOf(s("←", LEFT), s("→", RIGHT), s("↓", DOWN), s("↑", UP), g, kp("0", 0x52, 2f), kp(".", 0x41), s("pg dn", 0x79)),
    ), theme = Themes.imac(1))
    val compact = KeyboardLayout("iMac G3", listOf(top + s("power", POWER, 1.5f), digits, q, a, z,
        bottom(5f) + listOf(s("←", LEFT), s("→", RIGHT), s("↓", DOWN), s("↑", UP))), theme = Themes.imac(1))
}

/**
 * TI-99/4A and TI-99/4: keys send the console's keyboard matrix position
 * (column * 8 + row); FCTN (99/4A) or SHIFT (99/4) with a letter gives the
 * editing keys printed on the key fronts.
 */
object Ti99Layout {
    const val ALPHA_LOCK = 64
    // 99/4A
    const val EQUALS = 0; const val SPACE = 1; const val ENTER = 2; const val FCTN = 4; const val SHIFT = 5; const val CTRL = 6
    const val K_E = 22; const val K_S = 13; const val K_D = 21; const val K_X = 15; const val K_Q = 46
    const val K_1 = 44; const val K_2 = 12; const val K_3 = 20; const val K_4 = 28; const val K_5 = 36
    const val K_6 = 35; const val K_7 = 27; const val K_8 = 19; const val K_9 = 11; const val K_0 = 43
    // 99/4
    const val ENTER4 = 0; const val SHIFT4 = 4; const val SPACE4 = 5
    const val E4 = 22; const val S4 = 21; const val D4 = 29; const val X4 = 20; const val Q4 = 6

    private fun k(label: String, code: Int, sym: String = "", fn: String = "") =
        KeyDef(label, code, keyword = fn, symbol = sym)
    private fun s(label: String, code: Int, w: Float = 1f, mod: Boolean = false) =
        KeyDef(label, code, weight = w, modifier = mod, style = KeyDef.SPECIAL)

    private fun rows4a(): List<List<KeyDef>> = listOf(
        listOf(k("1", 44, "!", "DEL"), k("2", 12, "@", "INS"), k("3", 20, "#", "ERASE"), k("4", 28, "$", "CLEAR"),
            k("5", 36, "%", "BEGIN"), k("6", 35, "^", "PROC'D"), k("7", 27, "&", "AID"), k("8", 19, "*", "REDO"),
            k("9", 11, "(", "BACK"), k("0", 43, ")"), k("=", 0, "+", "QUIT"), KeyDef.gap(1.5f)),
        listOf(KeyDef.gap(0.5f), k("Q", 46), k("W", 14, fn = "~"), k("E", 22, fn = "↑"), k("R", 30, fn = "["), k("T", 38, fn = "]"),
            k("Y", 34), k("U", 26, fn = "_"), k("I", 18, fn = "?"), k("O", 10, fn = "'"), k("P", 42, fn = "\""),
            k("/", 40, "-"), KeyDef.gap(1f)),
        listOf(s("Alpha\nLock", ALPHA_LOCK, 1.25f), k("A", 45, fn = "|"), k("S", 13, fn = "←"), k("D", 21, fn = "→"),
            k("F", 29, fn = "{"), k("G", 37, fn = "}"), k("H", 33), k("J", 25), k("K", 17), k("L", 9),
            k(";", 41, ":"), s("Enter", ENTER, 1.25f)),
        listOf(s("Shift", SHIFT, 1.75f, true), k("Z", 47, fn = "\\"), k("X", 15, fn = "↓"), k("C", 23, fn = "`"),
            k("V", 31), k("B", 39), k("N", 32), k("M", 24), k(",", 16, "<"), k(".", 8, ">"),
            s("Shift", SHIFT, 1.75f, true)),
        listOf(KeyDef.gap(1.5f), s("Ctrl", CTRL, 1.25f, true), KeyDef("", SPACE, weight = 7f),
            s("Fctn", FCTN, 1.25f, true), KeyDef.gap(1.5f)),
    )

    private fun rows4(): List<List<KeyDef>> = listOf(
        listOf(k("1", 7), k("2", 15), k("3", 23), k("4", 31), k("5", 39),
            k("6", 35), k("7", 27), k("8", 19), k("9", 11), k("0", 3)),
        listOf(k("Q", 6, fn = "QUIT"), k("W", 14, fn = "BEGIN"), k("E", 22, fn = "↑"), k("R", 30, fn = "REDO"),
            k("T", 38, fn = "ERASE"), k("Y", 34, ">"), k("U", 26, "_"), k("I", 18, "-"), k("O", 10, "+"), k("P", 2, "\"")),
        listOf(k("A", 13, fn = "AID"), k("S", 21, fn = "←"), k("D", 29, fn = "→"), k("F", 37, fn = "DEL"),
            k("G", 33, fn = "INS"), k("H", 25, "<"), k("J", 17, "^"), k("K", 9, "/"), k("L", 1, "="),
            s("Enter", ENTER4, 1f)),
        listOf(s("Shift", SHIFT4, 1f, true), k("Z", 12, fn = "BACK"), k("X", 20, fn = "↓"), k("C", 28, fn = "CLEAR"),
            k("V", 36, fn = "PROC'D"), k("B", 32, "?"), k("N", 24, ":"), k("M", 16, ";"), k(".", 8, ","),
            s("Space", SPACE4, 1f)),
    )

    val layout4a = KeyboardLayout("TI-99/4A", rows4a(), theme = Themes.TI99_4A)
    val layout4 = KeyboardLayout("TI-99/4", rows4(), theme = Themes.TI99_4)
}

/**
 * Commodore PET / CBM keyboards. Code = row * 8 + bit of the keyboard matrix
 * (the PIA's ten rows); 80 is SHIFT LOCK. The graphics keyboard (2001-N,
 * 3032, 4032) has its digits on the keypad; the business keyboard (8032 and
 * later) is a typewriter layout.
 */
object PetLayout {
    const val SHIFT_LOCK = 80
    // Codes the core maps to the same key on either keyboard (for the controls).
    const val RETURN = 100; const val SPACE = 101; const val STOP = 102; const val SHIFT = 103
    const val DOWN = 104; const val RIGHT = 105; const val DEL = 106; const val HOME = 107
    const val KP8 = 108; const val KP2 = 109; const val KP4 = 110; const val KP6 = 111; const val KP5 = 112; const val RVS = 113

    // Graphics keyboard
    const val N_SHIFT = 64; const val N_RETURN = 53; const val N_DOWN = 14; const val N_RIGHT = 7; const val N_DEL = 15
    // Business keyboard
    const val B_SHIFT = 48; const val B_RETURN = 28; const val B_DOWN = 44; const val B_RIGHT = 5; const val B_DEL = 39
    const val B_ESC = 16; const val B_TAB = 32

    private fun k(label: String, code: Int, sym: String = "") = KeyDef(label, code, symbol = sym)
    private fun s(label: String, code: Int, w: Float = 1f, mod: Boolean = false) =
        KeyDef(label, code, weight = w, modifier = mod, style = KeyDef.SPECIAL)
    private fun kp(label: String, code: Int, w: Float = 1f) = KeyDef(label, code, weight = w, style = KeyDef.FUNCTION)
    private val g = KeyDef.gap(0.35f)

    private fun graphicsRows(): List<List<KeyDef>> = listOf(
        listOf(k("!", 0), k("\"", 8), k("#", 1), k("$", 9), k("%", 2), k("'", 10), k("&", 3), k("\\", 11),
            k("(", 4), k(")", 12), k("←", 5), g, s("CLR\nHOME", 6), s("CRSR\n▼", N_DOWN), s("CRSR\n▶", N_RIGHT),
            s("INST\nDEL", N_DEL), g, kp("7", 22), kp("8", 30), kp("9", 23), kp("/", 31)),
        listOf(s("RVS", 72, 1.3f), k("Q", 16), k("W", 24), k("E", 17), k("R", 25), k("T", 18), k("Y", 26), k("U", 19),
            k("I", 27), k("O", 20), k("P", 28), k("↑", 21, "π"), KeyDef.gap(3.05f), g, kp("4", 38), kp("5", 46), kp("6", 39), kp("*", 47)),
        listOf(s("RUN\nSTOP", 76, 1.5f), k("A", 32), k("S", 40), k("D", 33), k("F", 41), k("G", 34), k("H", 42),
            k("J", 35), k("K", 43), k("L", 36), k(":", 44), s("RETURN", N_RETURN, 1.8f), KeyDef.gap(2.05f), g,
            kp("1", 54), kp("2", 62), kp("3", 55), kp("+", 63)),
        listOf(s("SHIFT", N_SHIFT, 1.8f, true), k("Z", 48), k("X", 56), k("C", 49), k("V", 57), k("B", 50), k("N", 58),
            k("M", 51), k(",", 59), k(";", 52), k("?", 60), s("SHIFT", 69, 1.8f, true), KeyDef.gap(1.75f), g,
            kp("0", 70), kp(".", 78), kp("-", 71), kp("=", 79)),
        listOf(s("SHIFT\nLOCK", SHIFT_LOCK, 1.5f), k("[", 73), k("]", 66), k("@", 65), KeyDef("", 74, weight = 6f),
            k("<", 75), k(">", 68), KeyDef.gap(7.2f)),
    )

    private fun businessRows(): List<List<KeyDef>> = listOf(
        listOf(s("ESC", B_ESC), k("1", 8, "!"), k("2", 0, "\""), k("3", 73, "#"), k("4", 9, "$"), k("5", 1, "%"),
            k("6", 74, "&"), k("7", 10, "'"), k("8", 2, "("), k("9", 75, ")"), k("0", 60), k(":", 77, "*"),
            k("-", 3, "="), k("↑", 13), k("←", 72), s("CLR\nHOME", 68), g, kp("7", 12), kp("8", 4), kp("9", 15)),
        listOf(s("TAB", B_TAB, 1.5f), k("Q", 40), k("W", 33), k("E", 41), k("R", 34), k("T", 42), k("Y", 35),
            k("U", 43), k("I", 37), k("O", 45), k("P", 38), k("[", 46), k("\\", 36), k("]", 20),
            s("INST\nDEL", B_DEL, 1.5f), g, kp("4", 47), kp("5", 23), kp("6", 31)),
        listOf(s("SHIFT\nLOCK", SHIFT_LOCK, 1.8f), k("A", 24), k("S", 17), k("D", 25), k("F", 18), k("G", 26),
            k("H", 19), k("J", 27), k("K", 21), k("L", 29), k(";", 22, "+"), k("@", 30), s("RETURN", B_RETURN, 3.2f),
            g, kp("1", 71), kp("2", 63), kp("3", 55)),
        listOf(s("SHIFT", B_SHIFT, 2.3f, true), k("Z", 56), k("X", 65), k("C", 49), k("V", 57), k("B", 50), k("N", 58),
            k("M", 67), k(",", 59, "<"), k(".", 51, ">"), k("/", 70, "?"), s("SHIFT", 54, 2.7f, true), s("RPT", 62, 1f),
            g, kp("0", 11, 2f), kp(".", 52)),
        listOf(s("RVS", 64, 1.5f), s("RUN\nSTOP", 76, 1.5f), KeyDef("", 66, weight = 8f), s("CRSR\n▼", B_DOWN, 1.5f),
            s("CRSR\n▶", B_RIGHT, 1.5f), KeyDef.gap(5.35f)),
    )

    // Bigger keys: the main keys only, with the graphics keyboard's keypad digits along the top.
    private fun graphicsBigRows(): List<List<KeyDef>> = listOf(
        listOf(k("!", 0), k("\"", 8), k("#", 1), k("$", 9), k("%", 2), k("'", 10), k("&", 3), k("\\", 11),
            k("(", 4), k(")", 12), k("←", 5), s("CRSR\n▼", N_DOWN, 1.5f), s("CRSR\n▶", N_RIGHT, 1.5f)),
        listOf(k("1", 54), k("2", 62), k("3", 55), k("4", 38), k("5", 46), k("6", 39), k("7", 22), k("8", 30),
            k("9", 23), k("0", 70), s("CLR\nHOME", 6, 1.5f), s("INST\nDEL", N_DEL, 2.5f)),
        listOf(s("RVS", 72, 1.5f), k("Q", 16), k("W", 24), k("E", 17), k("R", 25), k("T", 18), k("Y", 26), k("U", 19),
            k("I", 27), k("O", 20), k("P", 28), k("↑", 21, "π"), k("=", 79), KeyDef.gap(0.5f)),
        listOf(s("RUN\nSTOP", 76, 1.5f), k("A", 32), k("S", 40), k("D", 33), k("F", 41), k("G", 34), k("H", 42),
            k("J", 35), k("K", 43), k("L", 36), k(":", 44), s("RETURN", N_RETURN, 2.5f)),
        listOf(s("SHIFT", N_SHIFT, 2f, true), k("Z", 48), k("X", 56), k("C", 49), k("V", 57), k("B", 50), k("N", 58),
            k("M", 51), k(",", 59), k(";", 52), k("?", 60), s("SHIFT", 69, 2f, true)),
        listOf(s("SHIFT\nLOCK", SHIFT_LOCK, 1.5f), k("@", 65), k("[", 73), k("]", 66), KeyDef("", 74, weight = 2.5f),
            k("<", 75), k(">", 68), k(".", 78), k("+", 63), k("-", 71), k("*", 47), k("/", 31)),
    )

    private fun businessBigRows(): List<List<KeyDef>> = listOf(
        listOf(s("ESC", B_ESC), k("1", 8, "!"), k("2", 0, "\""), k("3", 73, "#"), k("4", 9, "$"), k("5", 1, "%"),
            k("6", 74, "&"), k("7", 10, "'"), k("8", 2, "("), k("9", 75, ")"), k("0", 60), k(":", 77, "*"),
            k("-", 3, "="), s("INST\nDEL", B_DEL, 1.3f)),
        listOf(s("TAB", B_TAB, 1.4f), k("Q", 40), k("W", 33), k("E", 41), k("R", 34), k("T", 42), k("Y", 35),
            k("U", 43), k("I", 37), k("O", 45), k("P", 38), k("[", 46), k("]", 20), k("↑", 13)),
        listOf(s("SHIFT\nLOCK", SHIFT_LOCK, 1.7f), k("A", 24), k("S", 17), k("D", 25), k("F", 18), k("G", 26),
            k("H", 19), k("J", 27), k("K", 21), k("L", 29), k(";", 22, "+"), k("@", 30), s("RETURN", B_RETURN, 1.6f)),
        listOf(s("SHIFT", B_SHIFT, 2.0f, true), k("Z", 56), k("X", 65), k("C", 49), k("V", 57), k("B", 50), k("N", 58),
            k("M", 67), k(",", 59, "<"), k(".", 51, ">"), k("/", 70, "?"), s("SHIFT", 54, 2.0f, true)),
        listOf(s("RVS", 64, 1.2f), s("RUN\nSTOP", 76, 1.2f), s("CLR\nHOME", 68, 1.2f), k("←", 72), k("\\", 36),
            KeyDef("", 66, weight = 4.5f), s("RPT", 62), s("CRSR\n▼", B_DOWN, 1.2f), s("CRSR\n▶", B_RIGHT, 1.2f)),
    )

    private val names = mapOf(2001 to "PET 2001", 3032 to "PET 3032", 4032 to "PET 4032", 8032 to "CBM 8032",
        8096 to "CBM 8096", 8296 to "CBM 8296", 9000 to "SuperPET")
    private val layouts = HashMap<Int, KeyboardLayout>()
    private val bigLayouts = HashMap<Int, KeyboardLayout>()

    fun isBusiness(model: Int) = model >= 8032
    /** The whole keyboard, keypad included. */
    fun layoutFor(model: Int): KeyboardLayout = layouts.getOrPut(model) {
        val name = names[model] ?: "PET"
        KeyboardLayout(name, if (isBusiness(model)) businessRows() else graphicsRows(), theme = Themes.pet(name.substringAfter(' ')), aligned = false)
    }
    /** Bigger keys: the main keys without the keypad. */
    fun bigLayoutFor(model: Int): KeyboardLayout = bigLayouts.getOrPut(model) {
        val name = names[model] ?: "PET"
        KeyboardLayout(name, if (isBusiness(model)) businessBigRows() else graphicsBigRows(), theme = Themes.pet(name.substringAfter(' ')), aligned = false)
    }
}

/**
 * DEC LK201 keyboard (Rainbow 100). Codes are the LK201's own key codes, which
 * the core sends down the serial line as the real keyboard does.
 */
object Lk201Layout {
    const val RETURN = 0xBD; const val SPACE = 0xD4; const val DELETE = 0xBC; const val TAB = 0xBE
    const val SHIFT = 0xAE; const val CTRL = 0xAF; const val LOCK = 0xB0; const val COMPOSE = 0xB1
    const val LEFT = 0xA7; const val RIGHT = 0xA8; const val DOWN = 0xA9; const val UP = 0xAA
    const val ESC = 0x71; const val SETUP = 0x58

    private fun k(label: String, code: Int, sym: String = "") = KeyDef(label, code, symbol = sym)
    private fun s(label: String, code: Int, w: Float = 1f, mod: Boolean = false) =
        KeyDef(label, code, weight = w, modifier = mod, style = KeyDef.SPECIAL)
    private fun f(label: String, code: Int, w: Float = 1f) = KeyDef(label, code, weight = w, style = KeyDef.FUNCTION)
    private val g = KeyDef.gap(0.3f)

    private fun functionRow() = listOf(f("Hold\nScreen", 0x56), f("Print\nScreen", 0x57), f("Set-Up", SETUP), f("F4", 0x59),
        f("Break", 0x5A), g, f("Esc", ESC), f("BS", 0x72), f("LF", 0x73), g, f("Help", 0x7C), f("Do", 0x7D, 1.4f))
    private fun main(): List<List<KeyDef>> = listOf(
        listOf(k("`", 0xBF, "~"), k("1", 0xC0, "!"), k("2", 0xC5, "@"), k("3", 0xCB, "#"), k("4", 0xD0, "$"), k("5", 0xD6, "%"),
            k("6", 0xDB, "^"), k("7", 0xE0, "&"), k("8", 0xE5, "*"), k("9", 0xEA, "("), k("0", 0xEF, ")"), k("-", 0xF9, "_"),
            k("=", 0xF5, "+"), s("⌫", DELETE, 2f)),
        listOf(s("Tab", TAB, 1.5f), k("Q", 0xC1), k("W", 0xC6), k("E", 0xCC), k("R", 0xD1), k("T", 0xD7), k("Y", 0xDC),
            k("U", 0xE1), k("I", 0xE6), k("O", 0xEB), k("P", 0xF0), k("[", 0xFA, "{"), k("]", 0xF6, "}"), s("Return", RETURN, 1.5f)),
        listOf(s("Ctrl", CTRL, 1.5f, true), s("Lock", LOCK, 1.5f), k("A", 0xC2), k("S", 0xC7), k("D", 0xCD), k("F", 0xD2), k("G", 0xD8),
            k("H", 0xDD), k("J", 0xE2), k("K", 0xE7), k("L", 0xEC), k(";", 0xF2, ":"), k("'", 0xFB, "\""), k("\\", 0xF7, "|")),
        listOf(s("Shift", SHIFT, 1.5f, true), k("<", 0xC9, ">"), k("Z", 0xC3), k("X", 0xC8), k("C", 0xCE), k("V", 0xD3), k("B", 0xD9),
            k("N", 0xDE), k("M", 0xE3), k(",", 0xE8, "<"), k(".", 0xED, ">"), k("/", 0xF3, "?"), s("Shift", SHIFT, 2.5f, true)),
    )

    /** Bigger keys: the function keys Rainbow software uses most, the main keys and the arrows. */
    val big = KeyboardLayout("Rainbow 100", listOf(functionRow()) + main() + listOf(
        listOf(s("Compose", COMPOSE, 1.6f), KeyDef("", SPACE, weight = 6.5f), s("◀", LEFT), s("▼", DOWN), s("▲", UP), s("▶", RIGHT))),
        theme = Themes.RAINBOW)

    /** The whole LK201: editing keys and the keypad too. */
    val full = KeyboardLayout("Rainbow 100", listOf(
        listOf(f("Hold\nScreen", 0x56), f("Print\nScreen", 0x57), f("Set-Up", SETUP), f("F4", 0x59), f("Break", 0x5A), g,
            f("Esc", ESC), f("BS", 0x72), f("LF", 0x73), KeyDef.gap(6.7f), g, f("Help", 0x7C), f("Do", 0x7D, 2f), g,
            f("F17", 0x80), f("F18", 0x81), f("F19", 0x82), f("F20", 0x83)),
        main()[0] + listOf(g, s("Find", 0x8A), s("Insert\nHere", 0x8B), s("Re-\nmove", 0x8C), g, f("PF1", 0xA1), f("PF2", 0xA2), f("PF3", 0xA3), f("PF4", 0xA4)),
        main()[1] + listOf(g, s("Select", 0x8D), s("Prev\nScreen", 0x8E), s("Next\nScreen", 0x8F), g, k("7", 0x9D), k("8", 0x9E), k("9", 0x9F), k("-", 0xA0)),
        main()[2] + listOf(g, KeyDef.gap(1f), s("▲", UP), KeyDef.gap(1f), g, k("4", 0x99), k("5", 0x9A), k("6", 0x9B), k(",", 0x9C)),
        main()[3] + listOf(g, s("◀", LEFT), s("▼", DOWN), s("▶", RIGHT), g, k("1", 0x96), k("2", 0x97), k("3", 0x98), f("Enter", 0x95)),
        listOf(s("Compose", COMPOSE, 1.6f), KeyDef("", SPACE, weight = 9f), KeyDef.gap(7.4f), g, g, KeyDef("0", 0x92, weight = 2f), k(".", 0x94), f("Enter", 0x95)),
    ), theme = Themes.RAINBOW)
}

/**
 * Sinclair QL. Key code = keyboard matrix row * 8 + column, as the IPC scans it.
 */
object QlLayout {
    const val F1 = 1; const val F2 = 3; const val F3 = 4; const val F4 = 0; const val F5 = 5
    const val ENTER = 8; const val LEFT = 9; const val UP = 10; const val ESC = 11; const val RIGHT = 12
    const val SPACE = 14; const val DOWN = 15; const val CAPS = 25; const val TAB = 43
    const val SHIFT = 56; const val CTRL = 57; const val ALT = 58

    private fun k(label: String, code: Int, sym: String = "") = KeyDef(label, code, symbol = sym)
    private fun s(label: String, code: Int, w: Float = 1f, mod: Boolean = false) =
        KeyDef(label, code, weight = w, modifier = mod, style = KeyDef.SPECIAL)
    private fun f(label: String, code: Int) = KeyDef(label, code, style = KeyDef.FUNCTION)

    // As on the QL: F1-F5 in a column down the left, ESC and \ at the ends of the
    // number row, a tall ENTER, and the arrows either side of the space bar.
    val layout = KeyboardLayout("Sinclair QL", listOf(
        listOf(f("F1", F1), KeyDef.gap(0.5f), s("ESC", ESC), k("1", 35, "!"), k("2", 49, "@"), k("3", 33, "#"), k("4", 6, "$"),
            k("5", 2, "%"), k("6", 50, "^"), k("7", 7, "&"), k("8", 48, "*"), k("9", 40, "("), k("0", 53, ")"),
            k("-", 45, "_"), k("=", 29, "+"), k("£", 21, "~"), k("\\", 13, "|")),
        listOf(f("F2", F2), KeyDef.gap(0.5f), s("TABULATE", TAB, 1.5f), k("Q", 51), k("W", 41), k("E", 52), k("R", 44),
            k("T", 54), k("Y", 46), k("U", 55), k("I", 42), k("O", 47), k("P", 37), k("[", 24, "{"), k("]", 16, "}"),
            KeyDef.gap(0.5f), s("", ENTER)),
        listOf(f("F3", F3), KeyDef.gap(0.5f), s("CAPS\nLOCK", CAPS, 1.75f), k("A", 36), k("S", 27), k("D", 38), k("F", 28),
            k("G", 30), k("H", 34), k("J", 39), k("K", 26), k("L", 32), k(";", 31, ":"), k("'", 23, "\""),
            s("ENTER", ENTER, 2.25f)),
        listOf(f("F4", F4), KeyDef.gap(0.5f), s("SHIFT", SHIFT, 2.25f, true), k("Z", 17), k("X", 59), k("C", 19),
            k("V", 60), k("B", 20), k("N", 62), k("M", 22), k(",", 63, "<"), k(".", 18, ">"), k("/", 61, "?"),
            s("SHIFT", SHIFT, 2.75f, true)),
        listOf(f("F5", F5), KeyDef.gap(0.5f), s("CTRL", CTRL, 1.75f, true), s("⇦", LEFT), s("⇨", RIGHT),
            KeyDef("", SPACE, weight = 7.5f), s("⇧", UP), s("⇩", DOWN), s("ALT", ALT, 1.75f, true)),
    ), theme = Themes.QL)

    fun joystickKeys(type: JoystickType, bits: Int): List<Int> {
        val keys = ArrayList<Int>(5)
        val ctl1 = type == JoystickType.QL_CTL1
        if (bits and NativeMachine.JOY_UP != 0) keys += if (ctl1) F4 else UP
        if (bits and NativeMachine.JOY_DOWN != 0) keys += if (ctl1) F2 else DOWN
        if (bits and NativeMachine.JOY_LEFT != 0) keys += if (ctl1) F1 else LEFT
        if (bits and NativeMachine.JOY_RIGHT != 0) keys += if (ctl1) F3 else RIGHT
        if (bits and NativeMachine.JOY_FIRE != 0) keys += if (ctl1) F5 else SPACE
        return keys
    }
}

/** Apple Lisa 2 (US): keys send the Lisa keyboard codes; the keypad's + * / , double as the arrows. */
object LisaLayout {
    const val RETURN = 0x48
    const val ENTER = 0x46
    const val SPACE = 0x5C
    const val BACKSPACE = 0x45
    const val SHIFT = 0x7E
    const val CAPS = 0x7D
    const val OPTION = 0x7C
    const val APPLE = 0x7F
    const val LEFT = 0x22
    const val RIGHT = 0x23
    const val UP = 0x27
    const val DOWN = 0x2B

    private fun s(label: String, code: Int, w: Float = 1f, mod: Boolean = false) =
        KeyDef(label, code, weight = w, modifier = mod, style = KeyDef.SPECIAL)
    private fun k(label: String, code: Int, sym: String = "") = KeyDef(label, code, symbol = sym)
    private fun kp(label: String, code: Int, w: Float = 1f) = KeyDef(label, code, weight = w)
    private val g = KeyDef.gap(0.3f)

    private fun rows(): List<List<KeyDef>> = listOf(
        listOf(k("`", 0x68, "~"), k("1", 0x74, "!"), k("2", 0x71, "@"), k("3", 0x72, "#"), k("4", 0x73, "$"),
            k("5", 0x64, "%"), k("6", 0x61, "^"), k("7", 0x62, "&"), k("8", 0x63, "*"), k("9", 0x50, "("),
            k("0", 0x51, ")"), k("-", 0x40, "_"), k("=", 0x41, "+"), s("⌫", BACKSPACE, 1.5f), g,
            s("Clear", 0x20), kp("−", 0x21), kp("+ ◀", LEFT), kp("× ▶", RIGHT)),
        listOf(s("Tab", 0x78, 1.5f), k("Q", 0x75), k("W", 0x77), k("E", 0x60), k("R", 0x65), k("T", 0x66),
            k("Y", 0x67), k("U", 0x52), k("I", 0x53), k("O", 0x5F), k("P", 0x44), k("[", 0x56, "{"),
            k("]", 0x57, "}"), k("\\", 0x42, "|"), g,
            kp("7", 0x24), kp("8", 0x25), kp("9", 0x26), kp("/ ▲", UP)),
        listOf(s("Caps", CAPS, 1.8f, true), k("A", 0x70), k("S", 0x76), k("D", 0x7B), k("F", 0x69), k("G", 0x6A),
            k("H", 0x6B), k("J", 0x54), k("K", 0x55), k("L", 0x59), k(";", 0x5A, ":"), k("'", 0x5B, "\""),
            s("Return", RETURN, 1.7f), g,
            kp("4", 0x28), kp("5", 0x29), kp("6", 0x2A), kp(", ▼", DOWN)),
        listOf(s("Shift", SHIFT, 2.3f, true), k("Z", 0x79), k("X", 0x7A), k("C", 0x6D), k("V", 0x6C), k("B", 0x6E),
            k("N", 0x6F), k("M", 0x58), k(",", 0x5D, "<"), k(".", 0x5E, ">"), k("/", 0x4C, "?"),
            s("Shift", SHIFT, 2.2f, true), g,
            kp("1", 0x4D), kp("2", 0x2D), kp("3", 0x2E), s("Enter", 0x2F)),
        listOf(s("Option", OPTION, 1.5f, true), s("Apple", APPLE, 1.5f, true), KeyDef("", SPACE, weight = 7f),
            s("Enter", ENTER, 1.5f), s("Option", 0x4E, 1.5f, true), g,
            kp("0", 0x49, 2f), kp(".", 0x2C), s("Enter", 0x2F)),
    )

    val layout = KeyboardLayout("Apple Lisa", rows(), theme = Themes.MAC_PLUS.copy(brand = "Apple ", brandAccent = "Lisa"))
}

/** Amiga 500 (UK): keys send the raw Amiga key codes. */
object AmigaLayout {
    const val SPACE = 0x40
    const val RETURN = 0x44
    const val ESC = 0x45
    const val F1 = 0x50
    const val UP = 0x4C
    const val DOWN = 0x4D
    const val RIGHT = 0x4E
    const val LEFT = 0x4F

    private fun f(n: Int, w: Float = 1.3f) = KeyDef("F$n", 0x4F + n, weight = w, style = KeyDef.FUNCTION)
    private fun s(label: String, code: Int, w: Float = 1f, mod: Boolean = false) =
        KeyDef(label, code, weight = w, modifier = mod, style = KeyDef.SPECIAL)
    private fun k(label: String, code: Int, sym: String = "") = KeyDef(label, code, symbol = sym)
    private fun letters(row: String, first: Int) = row.mapIndexed { i, ch -> KeyDef(ch.toString(), first + i) }
    private val g = KeyDef.gap(0.3f)
    private val numbers = listOf(k("`", 0x00, "~"), k("1", 0x01, "!"), k("2", 0x02, "\""), k("3", 0x03, "£"),
        k("4", 0x04, "$"), k("5", 0x05, "%"), k("6", 0x06, "^"), k("7", 0x07, "&"), k("8", 0x08, "*"),
        k("9", 0x09, "("), k("0", 0x0A, ")"), k("-", 0x0B, "_"), k("=", 0x0C, "+"), k("\\", 0x0D, "|"))

    private fun fullRows(): List<List<KeyDef>> = listOf(
        listOf(s("Esc", ESC, 1.5f), KeyDef.gap(0.5f)) + (1..10).map { f(it) } + listOf(KeyDef.gap(7.6f)),
        numbers + listOf(s("⌫", 0x41), g, s("Del", 0x46, 1.5f), s("Help", 0x5F, 1.5f), g,
            s("(", 0x5A), s(")", 0x5B), s("/", 0x5C), s("*", 0x5D)),
        listOf(s("Tab", 0x42, 1.5f)) + letters("QWERTYUIOP", 0x10) + listOf(k("[", 0x1A, "{"), k("]", 0x1B, "}"),
            s("Return", RETURN, 1.5f), g, KeyDef.gap(3f), g,
            KeyDef("7", 0x3D), KeyDef("8", 0x3E), KeyDef("9", 0x3F), s("−", 0x4A)),
        listOf(s("Ctrl", 0x63, 1f, true), s("Caps", 0x62, 1.2f)) + letters("ASDFGHJKL", 0x20) +
            listOf(k(";", 0x29, ":"), k("'", 0x2A, "@"), k("#", 0x2B, "~"), s("↵", RETURN, 0.8f), g,
            KeyDef.gap(1f), s("↑", UP), KeyDef.gap(1f), g,
            KeyDef("4", 0x2D), KeyDef("5", 0x2E), KeyDef("6", 0x2F), s("+", 0x5E)),
        listOf(s("Shift", 0x60, 1.3f, true), k("<", 0x30, ">")) + letters("ZXCVBNM", 0x31) +
            listOf(k(",", 0x38, "<"), k(".", 0x39, ">"), k("/", 0x3A, "?"), s("Shift", 0x61, 2.7f, true), g,
            s("←", LEFT), s("↓", DOWN), s("→", RIGHT), g,
            KeyDef("1", 0x1D), KeyDef("2", 0x1E), KeyDef("3", 0x1F), s("Enter", 0x43)),
        listOf(s("Alt", 0x64, 1.3f, true), s("A", 0x66, 1.2f, true), KeyDef("", SPACE, weight = 10f),
            s("A", 0x67, 1.2f, true), s("Alt", 0x65, 1.3f, true), g, KeyDef.gap(3f), g,
            KeyDef("0", 0x0F, weight = 2f), KeyDef(".", 0x3C), s("Enter", 0x43)),
    )

    /** Bigger keys: the main block only, with the arrows along the bottom. */
    private fun compactRows(): List<List<KeyDef>> = listOf(
        listOf(s("Esc", ESC, 1.2f)) + (1..10).map { f(it, 1.1f) } + listOf(s("Del", 0x46, 1.5f), s("Help", 0x5F, 1.5f)),
        numbers + listOf(s("⌫", 0x41, 1.2f)),
        listOf(s("Tab", 0x42, 1.5f)) + letters("QWERTYUIOP", 0x10) + listOf(k("[", 0x1A, "{"), k("]", 0x1B, "}"),
            s("Return", RETURN, 1.7f)),
        listOf(s("Ctrl", 0x63, 1.2f, true), s("Caps", 0x62, 1.2f)) + letters("ASDFGHJKL", 0x20) +
            listOf(k(";", 0x29, ":"), k("'", 0x2A, "@"), k("#", 0x2B, "~"), s("↵", RETURN, 0.8f)),
        listOf(s("Shift", 0x60, 1.5f, true), k("<", 0x30, ">")) + letters("ZXCVBNM", 0x31) +
            listOf(k(",", 0x38, "<"), k(".", 0x39, ">"), k("/", 0x3A, "?"), s("Shift", 0x61, 2.7f, true)),
        listOf(s("Alt", 0x64, 1.2f, true), s("A", 0x66, 1.1f, true), KeyDef("", SPACE, weight = 7.8f),
            s("A", 0x67, 1.1f, true), s("←", LEFT), s("↑", UP), s("↓", DOWN), s("→", RIGHT)),
    )

    val a500 = KeyboardLayout("Amiga 500", compactRows(), theme = Themes.AMIGA500)
    val a500Full = KeyboardLayout("Amiga 500", fullRows(), theme = Themes.AMIGA500)
}

/** MSX international keyboard: keys send their matrix position, row * 8 + bit. */
object MsxLayout {
    const val SHIFT = 48
    const val F1 = 53
    const val RETURN = 63
    const val SPACE = 64

    private fun s(label: String, code: Int, w: Float = 1f, mod: Boolean = false) =
        KeyDef(label, code, weight = w, modifier = mod, style = KeyDef.SPECIAL)
    private fun f(label: String, code: Int) = KeyDef(label, code, weight = 1.4f, style = KeyDef.FUNCTION)
    private fun k(label: String, code: Int, sym: String = "") = KeyDef(label, code, symbol = sym)
    private fun letter(c: Char) = KeyDef(c.toString(), 22 + (c - 'A'))

    val layout = KeyboardLayout(
        "MSX",
        listOf(
            listOf(f("F1", 53), f("F2", 54), f("F3", 55), f("F4", 56), f("F5", 57), KeyDef.gap(1f),
                f("HOME", 65), f("INS", 66), f("DEL", 67), f("STOP", 60), f("SELECT", 62)),
            listOf(s("ESC", 58), k("1", 1, "!"), k("2", 2, "@"), k("3", 3, "#"), k("4", 4, "$"), k("5", 5, "%"),
                k("6", 6, "^"), k("7", 7, "&"), k("8", 8, "*"), k("9", 9, "("), k("0", 0, ")"), k("-", 10, "_"),
                k("=", 11, "+"), k("\\", 12, "|"), s("BS", 61)),
            listOf(s("TAB", 59, 1.5f)) + "QWERTYUIOP".map { letter(it) } + listOf(k("[", 13, "{"), k("]", 14, "}"), s("RETURN", RETURN, 1.5f)),
            listOf(s("CTRL", 49, 1.7f, true)) + "ASDFGHJKL".map { letter(it) } +
                listOf(k(";", 15, ":"), k("'", 16, "\""), k("`", 17, "~"), s("↵", RETURN, 1.3f)),
            listOf(s("SHIFT", SHIFT, 2.2f, true)) + "ZXCVBNM".map { letter(it) } +
                listOf(k(",", 18, "<"), k(".", 19, ">"), k("/", 20, "?"), s("SHIFT", SHIFT, 2.8f, true)),
            listOf(s("CAPS", 51, 1.2f), s("GRAPH", 50, 1.2f, true), KeyDef("", SPACE, weight = 7.6f), s("CODE", 52, 1f, true),
                s("←", 68), s("↑", 69), s("↓", 70), s("→", 71)),
        ),
        theme = Themes.MSX,
    )
}

/** Acorn Atom: keys send their matrix position, row * 8 + column (rows 0-9), plus CTRL/SHIFT/REPT/BREAK. */
object AtomLayout {
    private fun k(row: Int, bit: Int) = row * 8 + bit
    const val CTRL = 86
    const val SHIFT = 87
    const val REPT = 94
    const val BREAK = 0x80
    val RETURN = 6 * 8 + 1
    val SPACE = 9 * 8 + 0
    val ESC = 0 * 8 + 5
    val UPDOWN = 2 * 8 + 0
    val LEFTRIGHT = 3 * 8 + 0
    val COPY = 5 * 8 + 1
    val DELETE = 4 * 8 + 1

    private fun s(label: String, code: Int, w: Float = 1f, mod: Boolean = false) =
        KeyDef(label, code, weight = w, modifier = mod, style = KeyDef.SPECIAL)
    private fun n(label: String, code: Int, sym: String = "") = KeyDef(label, code, symbol = sym)

    val layout = KeyboardLayout(
        "Acorn Atom",
        listOf(
            listOf(s("ESC", ESC, 1.2f), n("1", k(2, 1), "!"), n("2", k(1, 1), "\""), n("3", k(0, 1), "#"), n("4", k(9, 2), "$"),
                n("5", k(8, 2), "%"), n("6", k(7, 2), "&"), n("7", k(6, 2), "'"), n("8", k(5, 2), "("), n("9", k(4, 2), ")"),
                n("0", k(3, 1)), n("-", k(0, 2), "="), n(":", k(3, 2), "*"), n("^", k(5, 0)),
                KeyDef("BREAK", BREAK, weight = 1.2f, style = KeyDef.FUNCTION)),
            listOf(s("↕", UPDOWN, 1.4f), n("Q", k(0, 4)), n("W", k(4, 5)), n("E", k(2, 3)), n("R", k(9, 5)), n("T", k(7, 5)),
                n("Y", k(2, 5)), n("U", k(6, 5)), n("I", k(8, 4)), n("O", k(2, 4)), n("P", k(1, 4)), n("@", k(7, 3)),
                n("\\", k(7, 0)), s("DELETE", DELETE, 1.4f)),
            listOf(s("CTRL", CTRL, 1.7f, true), n("A", k(6, 3)), n("S", k(8, 5)), n("D", k(3, 3)), n("F", k(1, 3)), n("G", k(0, 3)),
                n("H", k(9, 4)), n("J", k(7, 4)), n("K", k(6, 4)), n("L", k(5, 4)), n(";", k(2, 2), "+"), n("[", k(8, 0)),
                n("]", k(6, 0)), s("RETURN", RETURN, 1.8f)),
            listOf(s("SHIFT", SHIFT, 2.0f, true), n("Z", k(1, 5)), n("X", k(3, 5)), n("C", k(4, 3)), n("V", k(5, 5)), n("B", k(5, 3)),
                n("N", k(3, 4)), n("M", k(4, 4)), n(",", k(1, 2), "<"), n(".", k(9, 3), ">"), n("/", k(8, 3), "?"),
                s("SHIFT", SHIFT, 1.6f, true), s("↔", LEFTRIGHT, 1.2f)),
            listOf(s("LOCK", k(4, 0), 1.4f), s("RPT", REPT, 1.2f, true), KeyDef("", SPACE, weight = 8f), s("COPY", COPY, 1.4f)),
        ),
        theme = Themes.ATOM,
    )
}

/**
 * Acorn System keyboard: it sends ASCII, so a key's code is its character on its own, the cursor
 * and COPY keys are CTRL codes plus 0xC0, and SHIFT and the rest are above them.
 */
object AcornSystemLayout {
    const val RETURN = 0x0D
    const val SPACE = 0x20
    const val ESC = 0x1B
    const val TAB = 0x09
    const val DELETE = 0x7F
    const val BREAK = 0x80
    const val SHIFT = 0xE0
    const val CTRL = 0xE1
    const val CAPS = 0xE2
    const val REPT = 0xE3
    const val COPY = 0xC0 + 0x11
    const val LEFT = 0xC0 + 0x01
    const val RIGHT = 0xC0 + 0x13
    const val UP = 0xC0 + 0x17
    const val DOWN = 0xC0 + 0x1A

    private fun s(label: String, code: Int, w: Float = 1f, mod: Boolean = false) =
        KeyDef(label, code, weight = w, modifier = mod, style = KeyDef.SPECIAL)
    private fun n(c: Char, sym: String = "") = KeyDef(c.toString(), c.code, symbol = sym)

    val layout = KeyboardLayout(
        "Acorn System",
        listOf(
            listOf(s("ESC", ESC, 1.2f), n('1', "!"), n('2', "\""), n('3', "#"), n('4', "$"), n('5', "%"), n('6', "&"), n('7', "'"),
                n('8', "("), n('9', ")"), n('0'), n('-', "="), n(':', "*"), n('^', "~"),
                KeyDef("BREAK", BREAK, weight = 1.2f, style = KeyDef.FUNCTION)),
            listOf(s("TAB", TAB, 1.4f), n('Q'), n('W'), n('E'), n('R'), n('T'), n('Y'), n('U'), n('I'), n('O'), n('P'),
                n('@'), n('\\', "|"), s("DELETE", DELETE, 1.4f)),
            listOf(s("CTRL", CTRL, 1.7f, true), n('A'), n('S'), n('D'), n('F'), n('G'), n('H'), n('J'), n('K'), n('L'),
                n(';', "+"), n('['), n(']'), s("RETURN", RETURN, 1.8f)),
            listOf(s("SHIFT", SHIFT, 2.0f, true), n('Z'), n('X'), n('C'), n('V'), n('B'), n('N'), n('M'), n(',', "<"), n('.', ">"),
                n('/', "?"), s("SHIFT", SHIFT, 1.6f, true), s("▲", UP), s("COPY", COPY, 1.2f)),
            listOf(s("CAPS", CAPS, 1.4f), s("RPT", REPT, 1.2f, true), KeyDef("", SPACE, weight = 8f), s("◀", LEFT), s("▼", DOWN), s("▶", RIGHT)),
        ),
        theme = Themes.ACORN_SYSTEM,
    )
}

/** Commodore 16 / Plus/4: keys send column * 8 + row of the matrix ($FD30 column, $FF08 row). */
object Plus4Layout {
    const val RETURN = 1
    const val SHIFT = 15
    const val SPACE = 60
    const val CTRL = 58
    const val CBM = 61
    const val STOP = 63
    const val ESC = 52
    const val F1 = 4
    const val UP = 43
    const val DOWN = 40
    const val LEFT = 48
    const val RIGHT = 51
    const val RESET = 0x80

    private fun s(label: String, code: Int, w: Float = 1f, mod: Boolean = false) =
        KeyDef(label, code, weight = w, modifier = mod, style = KeyDef.SPECIAL)
    private fun f(label: String, code: Int) = KeyDef(label, code, weight = 1.75f, style = KeyDef.FUNCTION)
    private fun n(label: String, code: Int, sym: String = "") = KeyDef(label, code, symbol = sym)

    // As on the Plus/4: the four flat function keys over the number row, CONTROL at
    // both ends of the Q row, RUN/STOP and SHIFT LOCK side by side, and the cursor
    // keys in a diamond at the right (RESET, on the real one's side, beside them).
    private fun make(name: String, theme: KeyTheme) = KeyboardLayout(
        name,
        listOf(
            listOf(KeyDef.gap(1f), f("F1/F4", 4), KeyDef.gap(0.25f), f("F2/F5", 5), KeyDef.gap(0.25f), f("F3/F6", 6),
                KeyDef.gap(0.25f), f("HELP/F7", 3), KeyDef.gap(6.25f), KeyDef("RESET", RESET, style = KeyDef.FUNCTION)),
            listOf(s("Esc", ESC), n("1", 56, "!"), n("2", 59, "\""), n("3", 8, "#"), n("4", 11, "$"), n("5", 16, "%"),
                n("6", 19, "&"), n("7", 24, "'"), n("8", 27, "("), n("9", 32, ")"), n("Ø", 35, "↑"), n("+", 54), n("-", 46),
                n("=", 53), s("Clear\nHome", 57), s("Inst\nDel", 0)),
            listOf(s("Control", CTRL, 1.5f, true), n("Q", 62), n("W", 9), n("E", 14), n("R", 17), n("T", 22), n("Y", 25), n("U", 30),
                n("I", 33), n("O", 38), n("P", 41), n("@", 7), n("£", 2), n("*", 49), s("Control", CTRL, 1.5f, true)),
            listOf(s("Run\nStop", STOP), KeyDef("Shift\nLock", SHIFT, modifier = true, style = KeyDef.SPECIAL),
                n("A", 10), n("S", 13), n("D", 18), n("F", 21), n("G", 26), n("H", 29), n("J", 34),
                n("K", 37), n("L", 42), n(":", 45, "["), n(";", 50, "]"), s("Return", RETURN, 2f), s("↑", UP)),
            listOf(s("C=", CBM, 1f, true), s("Shift", SHIFT, 1.5f, true), n("Z", 12), n("X", 23), n("C", 20), n("V", 31), n("B", 28),
                n("N", 39), n("M", 36), n(",", 47, "<"), n(".", 44, ">"), n("/", 55, "?"), s("Shift", SHIFT, 1.5f, true),
                s("←", LEFT), s("→", RIGHT)),
            listOf(KeyDef.gap(3.5f), KeyDef("", SPACE, weight = 8.8f), KeyDef.gap(2.7f), s("↓", DOWN)),
        ),
        theme = theme,
    )
    val plus4 = make("Commodore Plus/4", Themes.PLUS4)
    val c16 = make("Commodore 16", Themes.C16)
}

/**
 * ACT Apricot PC / Xi, as the real keyboard: the eight dark command keys at the
 * top left, the MicroScreen in its grey panel over the six blank function keys,
 * and the calculator-style keypad on the right. Keys send the keyboard's make
 * codes (row * 8 + column).
 */
object ApricotLayout {
    const val RETURN = 64
    const val SPACE = 89
    const val LSHIFT = 70
    const val RSHIFT = 81
    const val CTRL = 88
    const val ESC = 87
    const val UP = 82
    const val DOWN = 92
    const val LEFT = 91
    const val RIGHT = 93
    const val DEL = 66
    const val BACKSPACE = 28
    const val STOP = 90
    const val F1 = 9

    private fun s(label: String, code: Int, w: Float = 1f, mod: Boolean = false) =
        KeyDef(label, code, weight = w, modifier = mod, style = KeyDef.SPECIAL)
    private fun f(label: String, code: Int, w: Float = 1f) = KeyDef(label, code, weight = w, style = KeyDef.FUNCTION)
    private fun n(label: String, code: Int, sym: String = "", w: Float = 1f) = KeyDef(label, code, symbol = sym, weight = w)

    /**
     * Big keys: the MicroScreen across the whole width with the six function keys
     * evenly under it, then the main keys; the keypad and the rarer command keys
     * are on the classic layout.
     */
    val big = KeyboardLayout(
        "Apricot PC",
        listOf(
            listOf(KeyDef.gap(3f), KeyDef.lcd(9f), KeyDef.gap(3f)),
            listOf(f("HELP", 1, 1.5f), f("UNDO", 2, 1.5f), f("", 9, 1.5f), f("", 10, 1.5f), f("", 11, 1.5f), f("", 12, 1.5f),
                f("", 13, 1.5f), f("", 14, 1.5f), f("MENU", 7, 1.5f), f("FINISH", 8, 1.5f)),
            listOf(s("ESC", ESC), n("1", 16, "!"), n("2", 17, "@"), n("3", 18, "#"), n("4", 19, "£"), n("5", 20, "%"), n("6", 21, "$"),
                n("7", 22, "&"), n("8", 23, "*"), n("9", 24, "("), n("0", 25, ")"), n("-", 26, "_"), n("=", 27, "+"), n("|←", BACKSPACE, w = 2f)),
            listOf(n("⇤⇥", 34, w = 1.5f), n("Q", 35), n("W", 36), n("E", 37), n("R", 38), n("T", 39), n("Y", 40), n("U", 41), n("I", 42),
                n("O", 43), n("P", 44), n("[", 45, "{"), n("]", 46, "}"), n("\\", 15, "^", w = 1.5f)),
            listOf(s("CTRL", CTRL, 1.75f, true), n("A", 53), n("S", 54), n("D", 55), n("F", 56), n("G", 57), n("H", 58), n("J", 59),
                n("K", 60), n("L", 61), n(";", 62, ":"), n("'", 63, "\""), n("↵", RETURN, w = 2.25f)),
            listOf(s("SHIFT", LSHIFT, 2f, true), n("Z", 71), n("X", 72), n("C", 73), n("V", 74), n("B", 75), n("N", 76), n("M", 77),
                n(",", 78, "<"), n(".", 79, ">"), n("/", 80, "?"), n("↑", UP), s("SHIFT", RSHIFT, 2f, true)),
            listOf(s("STOP", STOP, 1.5f), KeyDef("", SPACE, weight = 9f), n("←", LEFT), n("↓", DOWN), n("→", RIGHT), s("DEL", DEL, 1.5f)),
        ),
        theme = Themes.APRICOT,
        aligned = true,
        rowHeights = listOf(1.5f, 1.2f, 1f, 1f, 1f, 1f, 1f),
    )

    val layout = KeyboardLayout(
        "Apricot PC",
        listOf(
            listOf(KeyDef.gap(8.6f), KeyDef.lcd(11.2f)),
            listOf(f("HELP", 1), f("UNDO", 2), f("REPEAT", 3), f("CALC", 4), f("PRINT", 5), f("INTR", 6), f("MENU", 7), f("FINISH", 8),
                KeyDef.gap(0.6f), f("", 9, 1.5f), KeyDef.gap(0.35f), f("", 10, 1.5f), KeyDef.gap(0.35f), f("", 11, 1.5f), KeyDef.gap(0.35f),
                f("", 12, 1.5f), KeyDef.gap(0.35f), f("", 13, 1.5f), KeyDef.gap(0.35f), f("", 14, 1.5f), KeyDef.gap(0.45f)),
            listOf(n("\\", 15, "^"), n("1", 16, "!"), n("2", 17, "@"), n("3", 18, "#"), n("4", 19, "£"), n("5", 20, "%"), n("6", 21, "$"),
                n("7", 22, "&"), n("8", 23, "*"), n("9", 24, "("), n("0", 25, ")"), n("-", 26, "_"), n("=", 27, "+"),
                n("|←", BACKSPACE, w = 1.5f), KeyDef.gap(0.3f), n("%", 29), n("×", 30), n("÷", 31), n("−", 32), n("+", 33)),
            listOf(n("⇤⇥", 34, w = 1.5f), n("Q", 35), n("W", 36), n("E", 37), n("R", 38), n("T", 39), n("Y", 40), n("U", 41), n("I", 42),
                n("O", 43), n("P", 44), n("[", 45, "{"), n("]", 46, "}"), n("", RETURN), KeyDef.gap(0.3f),
                s("HOME", 47), s("CLEAR", 48), n("7", 49), n("8", 50), n("9", 51)),
            listOf(s("CAPS\nLOCK", 52, 1.75f), n("A", 53), n("S", 54), n("D", 55), n("F", 56), n("G", 57), n("H", 58), n("J", 59),
                n("K", 60), n("L", 61), n(";", 62, ":"), n("'", 63, "\""), n("↵", RETURN, w = 1.75f), KeyDef.gap(0.3f),
                s("LINE\nINSERT\nCHAR", 65), s("LINE\nDELETE\nCHAR", DEL), n("4", 67), n("5", 68), n("6", 69)),
            listOf(s("SHIFT", LSHIFT, 2.25f, true), n("Z", 71), n("X", 72), n("C", 73), n("V", 74), n("B", 75), n("N", 76), n("M", 77),
                n(",", 78, "<"), n(".", 79, ">"), n("/", 80, "?"), s("SHIFT", RSHIFT, 2.25f, true), KeyDef.gap(0.3f),
                n("↑", UP), s("↑\nSCROLL\n↓", 83), n("1", 84), n("2", 85), n("3", 86)),
            listOf(s("ESC", ESC), s("CONTROL", CTRL, 1.75f, true), KeyDef("", SPACE, weight = 8.5f), s("STOP", STOP, 1.5f),
                n("←", LEFT, w = 1.75f), KeyDef.gap(0.3f), n("↓", DOWN), n("→", RIGHT), n("0", 94), n(".", 95), s("ENTER", 96)),
        ),
        theme = Themes.APRICOT,
        aligned = true,
    )
}

/** LOBO MAX-80: keys send row * 8 + bit of the TRS-80 style matrix (rows 0-7). */
object Max80Layout {
    const val ENTER = 48
    const val CLEAR = 49
    const val BREAK = 50
    const val UP = 51
    const val DOWN = 52
    const val LEFT = 53
    const val RIGHT = 54
    const val SPACE = 55
    const val SHIFT = 56
    const val F1 = 57
    const val ESC = 61
    const val CTRL = 63

    private fun s(label: String, code: Int, w: Float = 1f, mod: Boolean = false) =
        KeyDef(label, code, weight = w, modifier = mod, style = KeyDef.SPECIAL)
    private fun f(label: String, code: Int, w: Float = 1f) = KeyDef(label, code, weight = w, style = KeyDef.FUNCTION)
    private fun n(label: String, code: Int, sym: String = "") = KeyDef(label, code, symbol = sym)

    val layout = KeyboardLayout(
        "LOBO MAX-80",
        listOf(
            listOf(f("ESC", ESC), f("F1", F1), f("F2", 58), f("F3", 59), f("F4", 60), KeyDef.gap(3f),
                f("BREAK", BREAK, 1.4f), s("CLEAR", CLEAR, 1.4f)),
            listOf(n("1", 33, "!"), n("2", 34, "\""), n("3", 35, "#"), n("4", 36, "$"), n("5", 37, "%"), n("6", 38, "&"),
                n("7", 39, "'"), n("8", 40, "("), n("9", 41, ")"), n("0", 32), n(":", 42, "*"), n("-", 45, "="),
                n("^", 30, "~"), s("↑", UP)),
            listOf(s("CTRL", CTRL, 1.3f, true), n("Q", 17), n("W", 23), n("E", 5), n("R", 18), n("T", 20), n("Y", 25), n("U", 21),
                n("I", 9), n("O", 15), n("P", 16), n("@", 0, "`"), n("[", 27, "{"), s("↓", DOWN)),
            listOf(KeyDef.gap(0.4f), n("A", 1), n("S", 19), n("D", 4), n("F", 6), n("G", 7), n("H", 8), n("J", 10), n("K", 11),
                n("L", 12), n(";", 43, "+"), n("]", 29, "}"), s("ENTER", ENTER, 1.8f), s("←", LEFT)),
            listOf(s("SHIFT", SHIFT, 1.8f, true), n("Z", 26), n("X", 24), n("C", 3), n("V", 22), n("B", 2), n("N", 14), n("M", 13),
                n(",", 44, "<"), n(".", 46, ">"), n("/", 47, "?"), n("\\", 28, "|"), n("_", 31), s("→", RIGHT)),
            listOf(KeyDef.gap(2.5f), KeyDef("", SPACE, weight = 9f), KeyDef.gap(2.5f)),
        ),
        theme = Themes.MAX80,
    )
}

/** Victor 9000 / Sirius 1: keys send row * 8 + bit of the keyboard matrix (rows Y0-Y12). */
object Victor9kLayout {
    const val RETURN = 60
    const val SPACE = 95
    const val LSHIFT = 7
    const val RSHIFT = 55
    const val ESC = 4
    const val ALT = 103
    const val UP = 62
    const val DOWN = 63
    const val LEFT = 93
    const val RIGHT = 92

    private fun s(label: String, code: Int, w: Float = 1f, mod: Boolean = false) =
        KeyDef(label, code, weight = w, modifier = mod, style = KeyDef.SPECIAL)
    private fun f(label: String, code: Int) = KeyDef(label, code, style = KeyDef.FUNCTION)
    private fun n(label: String, code: Int, sym: String = "") = KeyDef(label, code, symbol = sym)

    val layout = KeyboardLayout(
        "Victor 9000",
        listOf(
            listOf(f("1", 100), f("2", 99), f("3", 98), f("4", 97), f("5", 96), f("6", 87), f("7", 86), f("8", 101),
                f("9", 83), f("10", 81), KeyDef.gap(0.4f), s("MODE", 65), s("%", 72), s("÷", 73), s("×", 80)),
            listOf(s("CLR\nHOME", 0), n("±", 1), n("1", 8, "!"), n("2", 9, "@"), n("3", 16, "#"), n("4", 17, "$"), n("5", 24, "%"),
                n("6", 25, "¢"), n("7", 32, "&"), n("8", 33, "*"), n("9", 40, "("), n("0", 41, ")"), n("-", 48, "_"), n("=", 49, "+"),
                s("BACK\nSPACE", 56, 1.4f), s("INS", 57), s("DEL", 64), KeyDef.gap(0.4f), n("7", 67), n("8", 74), n("9", 75), s("−", 82)),
            listOf(s("SCRL", 2), s("TAB", 3, 1.3f), n("Q", 10), n("W", 11), n("E", 18), n("R", 19), n("T", 26), n("Y", 27), n("U", 34),
                n("I", 35), n("O", 42), n("P", 43), n("½", 50, "¼"), n("]", 51, "["), s("ERASE", 59, 1.3f), s("REQ", 66),
                KeyDef.gap(0.4f), n("4", 69), n("5", 76), n("6", 77), s("+", 84)),
            listOf(s("ESC", ESC), s("LOCK", 5, 1.4f), n("A", 12), n("S", 13), n("D", 20), n("F", 21), n("G", 28), n("H", 29), n("J", 36),
                n("K", 37), n("L", 44), n(";", 45, ":"), n("'", 52, "\""), s("RETURN", RETURN, 1.8f), s("◀W", 61),
                KeyDef.gap(0.4f), n("1", 70), n("2", 71), n("3", 78), s("ENT", 79)),
            listOf(s("UNDL", 6), s("SHIFT", LSHIFT, 2.0f, true), n("Z", 15), n("X", 22), n("C", 23), n("V", 30), n("B", 31), n("N", 38),
                n("M", 39), n(",", 46), n(".", 47), n("/", 54, "?"), s("SHIFT", RSHIFT, 1.6f, true), s("↑", UP), s("W▶", 68),
                KeyDef.gap(0.4f), n("0", 91), n("00", 90), n(".", 89)),
            listOf(s("RPT", 102, 1.2f, true), s("ALT", ALT, 1.2f, true), KeyDef("", SPACE, weight = 8f), s("PAUSE", 94, 1.3f),
                s("←", LEFT), s("↓", DOWN), s("→", RIGHT)),
        ),
        theme = Themes.VICTOR,
    )
}

/**
 * Plexus P/20: the console is a VT100-style terminal. Keys send ASCII (letters
 * as capitals; the machine applies SHIFT, CTRL and CAPS LOCK) or the codes below.
 */
object PlexusLayout {
    const val SHIFT = 0x100
    const val CTRL = 0x101
    const val CAPS = 0x102
    const val UP = 0x110
    const val DOWN = 0x111
    const val RIGHT = 0x112
    const val LEFT = 0x113
    const val PF1 = 0x120
    const val ESC = 27
    const val TAB = 9
    const val RETURN = 13
    const val BACKSPACE = 8
    const val DELETE = 127
    const val LINEFEED = 10
    const val SPACE = 32
    const val CTRL_C = 3
    const val CTRL_D = 4

    private fun s(label: String, code: Int, w: Float = 1f, mod: Boolean = false) =
        KeyDef(label, code, weight = w, modifier = mod, style = KeyDef.SPECIAL)
    private fun f(label: String, code: Int, w: Float = 1f) = KeyDef(label, code, weight = w, style = KeyDef.FUNCTION)
    private fun n(label: String, sym: String = "") = KeyDef(label, label[0].code, symbol = sym)

    val layout = KeyboardLayout(
        "Plexus P/20",
        listOf(
            listOf(f("ESC", ESC, 1.5f), KeyDef.gap(0.5f), f("PF1", PF1), f("PF2", PF1 + 1), f("PF3", PF1 + 2), f("PF4", PF1 + 3),
                KeyDef.gap(0.5f), f("^C", CTRL_C, 1.25f), f("^D", CTRL_D, 1.25f), KeyDef.gap(0.5f),
                s("←", LEFT), s("↑", UP), s("↓", DOWN), s("→", RIGHT), KeyDef.gap(1.5f)),
            listOf(n("1", "!"), n("2", "@"), n("3", "#"), n("4", "$"), n("5", "%"), n("6", "^"), n("7", "&"), n("8", "*"),
                n("9", "("), n("0", ")"), n("-", "_"), n("=", "+"), n("`", "~"), s("BACK SPACE", BACKSPACE, 2f)),
            listOf(s("TAB", TAB, 1.5f), n("Q"), n("W"), n("E"), n("R"), n("T"), n("Y"), n("U"), n("I"), n("O"), n("P"),
                n("[", "{"), n("]", "}"), s("DELETE", DELETE, 1.5f)),
            listOf(s("CTRL", CTRL, 1.75f, true), n("A"), n("S"), n("D"), n("F"), n("G"), n("H"), n("J"), n("K"), n("L"),
                n(";", ":"), n("'", "\""), s("RETURN", RETURN, 2.25f)),
            listOf(s("SHIFT", SHIFT, 2.25f, true), n("Z"), n("X"), n("C"), n("V"), n("B"), n("N"), n("M"),
                n(",", "<"), n(".", ">"), n("/", "?"), n("\\", "|"), s("SHIFT", SHIFT, 1.75f, true)),
            listOf(s("CAPS LOCK", CAPS, 2f), KeyDef("", SPACE, weight = 10f), s("LINE FEED", LINEFEED, 1.5f), KeyDef.gap(1.5f)),
        ),
        theme = Themes.PLEXUS,
    )
}

/**
 * Altair 8800 and IMSAI 8080: the terminal's keyboard (ASCII; letters as
 * capitals, the machine applies SHIFT, CTRL and CAPS LOCK) and the front
 * panel's switches. Codes as S100 in machines/s100/s100.h.
 */
object AltairLayout {
    const val SHIFT = 0x100
    const val CTRL = 0x101
    const val CAPS = 0x102
    const val UP = 0x110
    const val DOWN = 0x111
    const val RIGHT = 0x112
    const val LEFT = 0x113
    const val SW_ADDR = 0x200
    const val SW_RUN = 0x210
    const val SW_STOP = 0x211
    const val SW_STEP = 0x212
    const val SW_EXAMINE = 0x213
    const val SW_EXAMINE_NEXT = 0x214
    const val SW_DEPOSIT = 0x215
    const val SW_DEPOSIT_NEXT = 0x216
    const val SW_RESET = 0x217
    const val SW_CLEAR_ALL = 0x218
    const val ESC = 27
    const val TAB = 9
    const val RETURN = 13
    const val LINEFEED = 10
    const val BACKSPACE = 8
    const val DELETE = 127
    const val SPACE = 32
    const val CTRL_C = 3

    private fun s(label: String, code: Int, w: Float = 1f, mod: Boolean = false) =
        KeyDef(label, code, weight = w, modifier = mod, style = KeyDef.SPECIAL)
    private fun n(label: String, sym: String = "") = KeyDef(label, label[0].code, symbol = sym)

    private fun terminal(name: String, theme: KeyTheme) = KeyboardLayout(
        name,
        listOf(
            listOf(s("ESC", ESC, 1.25f), n("1", "!"), n("2", "@"), n("3", "#"), n("4", "$"), n("5", "%"), n("6", "^"), n("7", "&"),
                n("8", "*"), n("9", "("), n("0", ")"), n("-", "_"), n("=", "+"), n("`", "~"), s("BACK SPACE", BACKSPACE, 1.75f)),
            listOf(s("TAB", TAB, 1.5f), n("Q"), n("W"), n("E"), n("R"), n("T"), n("Y"), n("U"), n("I"), n("O"), n("P"),
                n("[", "{"), n("]", "}"), s("LINE FEED", LINEFEED, 1.25f), s("RUB OUT", DELETE, 1.25f)),
            listOf(s("CTRL", CTRL, 1.75f, true), n("A"), n("S"), n("D"), n("F"), n("G"), n("H"), n("J"), n("K"), n("L"),
                n(";", ":"), n("'", "\""), s("RETURN", RETURN, 2.25f)),
            listOf(s("SHIFT", SHIFT, 2.25f, true), n("Z"), n("X"), n("C"), n("V"), n("B"), n("N"), n("M"),
                n(",", "<"), n(".", ">"), n("/", "?"), n("\\", "|"), s("SHIFT", SHIFT, 1.75f, true)),
            listOf(s("CAPS LOCK", CAPS, 2f), KeyDef("", SPACE, weight = 9f), s("←", LEFT), s("↑", UP), s("↓", DOWN), s("→", RIGHT)),
        ),
        theme = theme,
    )
    val altairTerminal = terminal("Altair 8800 terminal", Themes.ALTAIR_TERMINAL)
    val imsaiTerminal = terminal("IMSAI 8080 terminal", Themes.IMSAI_TERMINAL)

    // The front panel: the address switches (A15-A8 are the sense switches), then the controls.
    private fun sw(bit: Int) = KeyDef("$bit", SW_ADDR + bit, keyword = if (bit >= 8) "SENSE" else "", style = KeyDef.NORMAL)
    private fun c(label: String, code: Int, w: Float = 1.5f) = KeyDef(label, code, weight = w, style = KeyDef.SPECIAL)
    private fun panel(name: String, theme: KeyTheme) = KeyboardLayout(
        name,
        listOf(
            (15 downTo 8).map { sw(it) },
            (7 downTo 0).map { sw(it) },
            listOf(c("STOP", SW_STOP), c("RUN", SW_RUN), c("SINGLE STEP", SW_STEP), c("RESET", SW_RESET), KeyDef("ALL DOWN", SW_CLEAR_ALL, weight = 1.5f, style = KeyDef.FUNCTION)),
            listOf(c("EXAMINE", SW_EXAMINE, 2f), c("EXAMINE NEXT", SW_EXAMINE_NEXT, 2f), c("DEPOSIT", SW_DEPOSIT, 2f), c("DEPOSIT NEXT", SW_DEPOSIT_NEXT, 2f)),
        ),
        theme = theme,
    )
    val altairPanel = panel("Altair 8800 front panel", Themes.ALTAIR_PANEL)
    val imsaiPanel = panel("IMSAI 8080 front panel", Themes.IMSAI_PANEL)
}

/** Sol-20: ASCII keys (letters as capitals) and its own: codes as Sol20 in machines/s100/sol20.h. */
object Sol20Layout {
    const val SHIFT = 0x100
    const val CTRL = 0x101
    const val UPPER = 0x102
    const val UP = 0x110
    const val DOWN = 0x111
    const val RIGHT = 0x112
    const val LEFT = 0x113
    const val MODE = 0x120
    const val CLEAR = 0x121
    const val HOME = 0x122
    const val ESC = 27
    const val TAB = 9
    const val RETURN = 13
    const val LINEFEED = 10
    const val BACKSPACE = 8
    const val DELETE = 127
    const val SPACE = 32

    private fun s(label: String, code: Int, w: Float = 1f, mod: Boolean = false) =
        KeyDef(label, code, weight = w, modifier = mod, style = KeyDef.SPECIAL)
    private fun f(label: String, code: Int, w: Float = 1f) = KeyDef(label, code, weight = w, style = KeyDef.FUNCTION)
    private fun n(label: String, sym: String = "") = KeyDef(label, label[0].code, symbol = sym)

    val layout = KeyboardLayout(
        "Sol-20",
        listOf(
            listOf(f("MODE SELECT", MODE, 1.5f), s("CLEAR", CLEAR, 1.25f), s("HOME CURSOR", HOME, 1.25f), KeyDef.gap(0.5f),
                s("←", LEFT), s("↑", UP), s("↓", DOWN), s("→", RIGHT), KeyDef.gap(0.5f), s("DEL", DELETE, 1.25f), KeyDef.gap(5f)),
            listOf(s("ESC", ESC, 1.25f), n("1", "!"), n("2", "\""), n("3", "#"), n("4", "$"), n("5", "%"), n("6", "&"), n("7", "'"),
                n("8", "("), n("9", ")"), n("0", "_"), n(":", "*"), n("-", "="), n("^", "~"), s("BACK SPACE", BACKSPACE, 1.75f)),
            listOf(s("TAB", TAB, 1.5f), n("Q"), n("W"), n("E"), n("R"), n("T"), n("Y"), n("U"), n("I"), n("O"), n("P"),
                n("@", "`"), n("[", "{"), n("]", "}"), s("LINE FEED", LINEFEED, 1.5f)),
            listOf(s("CTRL", CTRL, 1.75f, true), n("A"), n("S"), n("D"), n("F"), n("G"), n("H"), n("J"), n("K"), n("L"),
                n(";", "+"), n("\\", "|"), s("RETURN", RETURN, 2.25f)),
            listOf(s("SHIFT", SHIFT, 2.25f, true), n("Z"), n("X"), n("C"), n("V"), n("B"), n("N"), n("M"),
                n(",", "<"), n(".", ">"), n("/", "?"), s("SHIFT", SHIFT, 2.75f, true)),
            listOf(s("UPPER CASE", UPPER, 2.25f), KeyDef("", SPACE, weight = 10.75f), KeyDef.gap(2f)),
        ),
        theme = Themes.SOL20,
    )
}

/** Commodore 900: a key's code is the keyboard's own, 1 to 98 (an IBM PC's, with more after 83). */
object C900Layout {
    const val ESC = 1
    const val BACKSPACE = 14
    const val TAB = 15
    const val RETURN = 28
    const val CTRL = 29
    const val LSHIFT = 42
    const val RSHIFT = 54
    const val ALT = 56
    const val SPACE = 57
    const val CAPS = 58
    const val F1 = 59
    const val HELP = 84
    const val DEL = 85
    const val F12 = 86
    const val ENTER = 94
    const val UP = 95
    const val LEFT = 96
    const val RIGHT = 97
    const val DOWN = 98

    private fun s(label: String, code: Int, w: Float = 1f, mod: Boolean = false) =
        KeyDef(label, code, weight = w, modifier = mod, style = KeyDef.SPECIAL)
    private fun f(label: String, code: Int, w: Float = 1f) = KeyDef(label, code, weight = w, style = KeyDef.FUNCTION)
    private fun n(label: String, code: Int, sym: String = "") = KeyDef(label, code, symbol = sym)
    private fun letters(text: String, first: Int) = text.mapIndexed { i, c -> n(c.toString(), first + i) }

    val layout = KeyboardLayout(
        "Commodore 900",
        listOf(
            (0 until 10).map { f("F${it + 1}", F1 + it, 1.35f) } + listOf(f("HELP", HELP, 1.5f), KeyDef.gap(0.5f), s("↑", UP), s("↓", DOWN), s("←", LEFT), s("→", RIGHT)),
            listOf(s("ESC", ESC), n("1", 2, "!"), n("2", 3, "@"), n("3", 4, "#"), n("4", 5, "$"), n("5", 6, "%"), n("6", 7, "^"), n("7", 8, "&"),
                n("8", 9, "*"), n("9", 10, "("), n("0", 11, ")"), n("-", 12, "_"), n("=", 13, "+"), s("BACK SPACE", BACKSPACE, 2f), KeyDef.gap(0.5f),
                s("7", 71), s("8", 72), s("9", 73), s("-", 74)),
            listOf(s("TAB", TAB, 1.5f)) + letters("QWERTYUIOP", 16) + listOf(n("[", 26, "{"), n("]", 27, "}"), n("\\", 43, "|"), s("DEL", DEL),
                s("4", 75), s("5", 76), s("6", 77), s("+", 78)),
            listOf(s("CTRL", CTRL, 1.75f, true)) + letters("ASDFGHJKL", 30) + listOf(n(";", 39, ":"), n("'", 40, "\""), n("`", 41, "~"),
                s("RETURN", RETURN, 1.25f), KeyDef.gap(0.5f), s("1", 79), s("2", 80), s("3", 81), s("*", 55)),
            listOf(s("SHIFT", LSHIFT, 2.25f, true)) + letters("ZXCVBNM", 44) + listOf(n(",", 51, "<"), n(".", 52, ">"), n("/", 53, "?"),
                s("SHIFT", RSHIFT, 2.75f, true), KeyDef.gap(0.5f), s("0", 82), s(".", 89), s("ENTER", ENTER), s("/", 90)),
            listOf(s("CAPS", CAPS, 1.5f), s("ALT", ALT, 1.5f, true), KeyDef("", SPACE, weight = 9f), KeyDef.gap(7.5f)),
        ),
        theme = Themes.C900,
    )
}

/** Olivetti M20 (British): a key's code is the M20's own number for it; the keys that shift it are 72 to 74. */
object M20Layout {
    const val RESET = 0
    const val BACKSLASH = 1
    const val SPACE = 48
    const val RETURN = 49
    const val S1 = 50
    const val S2 = 51
    const val SHIFT = 72
    const val CTRL = 73
    const val COMMAND = 74

    private fun s(label: String, code: Int, w: Float = 1f, mod: Boolean = false) =
        KeyDef(label, code, weight = w, modifier = mod, style = KeyDef.SPECIAL)
    private fun n(label: String, code: Int, sym: String = "") = KeyDef(label, code, symbol = sym)
    fun letter(c: Char) = 2 + (c - 'A')
    fun digit(d: Int) = 28 + d
    fun pad(d: Int) = if (d == 0) 53 else 54 + d
    private fun letters(text: String) = text.map { n(it.toString(), letter(it)) }

    val layout = KeyboardLayout(
        "Olivetti M20",
        listOf(
            listOf(s("RESET", RESET, 1.25f)) + (1..9).map { n("$it", digit(it), "!\"£\$%&'()"[it - 1].toString()) } +
                listOf(n("0", digit(0), "_"), n("-", 38, "="), n("^", 39, "~"), s("S2", S2, 1.5f), KeyDef.gap(0.5f),
                    s("7", pad(7)), s("8", pad(8)), s("9", pad(9)), s("+", 64)),
            listOf(KeyDef("COMMAND", COMMAND, weight = 1.75f, modifier = true, style = KeyDef.FUNCTION)) + letters("QWERTYUIOP") +
                listOf(n("@", 40, "`"), n("[", 41, "{"), s("S1", S1), KeyDef.gap(0.5f), s("4", pad(4)), s("5", pad(5)), s("6", pad(6)), s("-", 65)),
            listOf(s("CTRL", CTRL, 1.25f, true)) + letters("ASDFGHJKL") + listOf(n(";", 42, "+"), n(":", 43, "*"), n("]", 44, "}"),
                s("⏎", RETURN, 1.5f), KeyDef.gap(0.5f), s("1", pad(1)), s("2", pad(2)), s("3", pad(3)), s("*", 66)),
            listOf(s("SHIFT", SHIFT, 1.75f, true), n("\\", BACKSLASH, "|")) + letters("ZXCVBNM") + listOf(n(",", 45, "<"), n(".", 46, ">"), n("/", 47, "?"),
                s("SHIFT", SHIFT, 2f, true), KeyDef.gap(0.5f), s("0", pad(0)), s(".", 52), s("00", 54), s("/", 67)),
            listOf(KeyDef.gap(3.25f), KeyDef("", SPACE, weight = 8.5f), KeyDef.gap(7.5f)),
        ),
        theme = Themes.M20,
    )
}

/** Torch Triple X: a key's code is the keyboard's own, 1 to 90 (near enough an IBM PC's). */
object TriplexLayout {
    const val ESC = 1
    const val BACKSPACE = 14
    const val TAB = 15
    const val RETURN = 28
    const val CTRL = 29
    const val LSHIFT = 42
    const val RSHIFT = 54
    const val HELP = 55
    const val SPACE = 57
    const val CAPS = 58
    const val F1 = 59
    const val DIAMOND = 70
    const val UP = 87
    const val DOWN = 88
    const val LEFT = 89
    const val RIGHT = 90

    private fun s(label: String, code: Int, w: Float = 1f, mod: Boolean = false) =
        KeyDef(label, code, weight = w, modifier = mod, style = KeyDef.SPECIAL)
    private fun f(label: String, code: Int, w: Float = 1f) = KeyDef(label, code, weight = w, style = KeyDef.FUNCTION)
    private fun n(label: String, code: Int, sym: String = "") = KeyDef(label, code, symbol = sym)
    private fun letters(text: String, first: Int) = text.mapIndexed { i, c -> n(c.toString(), first + i) }

    val layout = KeyboardLayout(
        "Torch Triple X",
        listOf(
            (0 until 10).map { f("F${it + 1}", F1 + it, 1.35f) } + listOf(f("HELP", HELP, 1.5f), KeyDef.gap(0.5f), s("↑", UP), s("↓", DOWN), s("←", LEFT), s("→", RIGHT)),
            listOf(s("ESC", ESC), n("1", 2, "!"), n("2", 3, "@"), n("3", 4, "#"), n("4", 5, "$"), n("5", 6, "%"), n("6", 7, "^"), n("7", 8, "&"),
                n("8", 9, "*"), n("9", 10, "("), n("0", 11, ")"), n("-", 12, "_"), n("=", 13, "+"), s("BACK SPACE", BACKSPACE, 2f), KeyDef.gap(0.5f),
                s("7", 71), s("8", 72), s("9", 73), s("-", 74)),
            listOf(s("TAB", TAB, 1.5f)) + letters("QWERTYUIOP", 16) + listOf(n("[", 26, "{"), n("]", 27, "}"), n("\\", 43, "|"), KeyDef.gap(0.5f), KeyDef.gap(0.5f),
                s("4", 75), s("5", 76), s("6", 77), s("+", 78)),
            listOf(s("CTRL", CTRL, 1.75f, true)) + letters("ASDFGHJKL", 30) + listOf(n(";", 39, ":"), n("'", 40, "\""), n("`", 41, "~"),
                s("RETURN", RETURN, 1.25f), KeyDef.gap(0.5f), s("1", 79), s("2", 80), s("3", 81), s("*", 85)),
            listOf(s("SHIFT", LSHIFT, 2.25f, true)) + letters("ZXCVBNM", 44) + listOf(n(",", 51, "<"), n(".", 52, ">"), n("/", 53, "?"),
                s("SHIFT", RSHIFT, 2.75f, true), KeyDef.gap(0.5f), s("0", 83), s(".", 82), s("ENTER", 84), s("/", 86)),
            listOf(s("CAPS", CAPS, 1.75f), s("◆", DIAMOND, 1.25f, true), KeyDef("", SPACE, weight = 9f), KeyDef.gap(7.5f)),
        ),
        theme = Themes.TRIPLEX,
    )
}

/** Exidy Sorcerer: a key's code is its row x 8 + its bit, as Sorcerer in machines/sorcerer/sorcerer.h. */
object SorcererLayout {
    const val SHIFT = 4
    const val LOCK = 3
    const val CTRL = 2
    const val GRAPHIC = 1
    const val STOP = 0
    const val SEL = 12
    const val TAB = 11
    const val SPACE = 10
    const val REPEAT = 9
    const val CLEAR = 8
    const val LINEFEED = 90
    const val RETURN = 89
    const val RUB = 88
    const val RESET = 0x80
    private fun k(row: Int, bit: Int) = row * 8 + bit

    private fun s(label: String, code: Int, w: Float = 1f, mod: Boolean = false) =
        KeyDef(label, code, weight = w, modifier = mod, style = KeyDef.SPECIAL)
    private fun n(label: String, code: Int, sym: String = "") = KeyDef(label, code, symbol = sym)

    val layout = KeyboardLayout(
        "Exidy Sorcerer",
        listOf(
            listOf(s("ESC (SEL)", SEL, 1.25f), n("1", k(2, 4), "!"), n("2", k(3, 4), "\""), n("3", k(4, 4), "#"), n("4", k(4, 3), "$"),
                n("5", k(5, 4), "%"), n("6", k(6, 4), "&"), n("7", k(7, 4), "'"), n("8", k(8, 4), "("), n("9", k(8, 3), ")"), n("0", k(9, 4)),
                n(":", k(10, 4), "*"), n("-", k(11, 4), "="), n("^", k(11, 3), "~"), s("RUB _", RUB, 1.25f), KeyDef.gap(0.5f),
                s("7", k(13, 4)), s("8", k(13, 3)), s("9", k(14, 4)), s("-", k(12, 3))),
            listOf(s("TAB (SKIP)", TAB, 1.5f), n("Q", k(2, 3)), n("W", k(3, 3)), n("E", k(4, 2)), n("R", k(4, 1)), n("T", k(5, 3)), n("Y", k(6, 3)),
                n("U", k(7, 3)), n("I", k(7, 1)), n("O", k(8, 2)), n("P", k(9, 3)), n("[", k(10, 3), "{"), n("]", k(10, 2), "}"),
                n("\\", k(10, 0), "|"), s("LINE\nFEED", LINEFEED), KeyDef.gap(0.5f),
                s("4", k(13, 2)), s("5", k(14, 2)), s("6", k(14, 3)), s("÷", k(12, 2))),
            listOf(s("CTRL", CTRL, 1f, true), s("SHIFT\nLOCK", LOCK), n("A", k(2, 2)), n("S", k(3, 2)), n("D", k(3, 1)), n("F", k(4, 0)),
                n("G", k(5, 2)), n("H", k(6, 2)), n("J", k(7, 2)), n("K", k(7, 0)), n("L", k(8, 1)), n(";", k(9, 2), "+"), n("@", k(10, 1), "`"),
                s("RETURN", RETURN, 2.5f), KeyDef.gap(0.5f),
                s("1", k(13, 1)), s("2", k(14, 1)), s("3", k(15, 4)), s("×", k(12, 1))),
            listOf(s("SHIFT", SHIFT, 2.25f, true), n("Z", k(2, 1)), n("X", k(2, 0)), n("C", k(3, 0)), n("V", k(5, 1)), n("B", k(5, 0)),
                n("N", k(6, 1)), n("M", k(6, 0)), n(",", k(8, 0), "<"), n(".", k(9, 1), ">"), n("/", k(9, 0), "?"),
                s("SHIFT", SHIFT, 1.75f, true), s("REPEAT", REPEAT, 1.5f), KeyDef.gap(0.5f),
                s("0", k(13, 0)), s(".", k(14, 0)), s("=", k(15, 3)), s("+", k(12, 0))),
            listOf(s("GRAPHIC", GRAPHIC, 1.75f, true), s("CLEAR", CLEAR, 1.25f), KeyDef("", SPACE, weight = 8.5f),
                KeyDef("STOP", STOP, weight = 1.5f, style = KeyDef.FUNCTION), KeyDef.gap(0.75f), KeyDef("RESET", RESET, weight = 1.75f, style = KeyDef.FUNCTION),
                KeyDef.gap(4.5f)),
        ),
        theme = Themes.SORCERER,
    )
}

/**
 * RM 380Z: the keyboard sends ASCII through a latch. Keys are ASCII (letters
 * as capitals; the machine applies SHIFT, CTRL and CAPS LOCK) or the codes below.
 */
object Rm380zLayout {
    const val SHIFT = 0x100
    const val CTRL = 0x101
    const val CAPS = 0x102
    const val UP = 0x110
    const val DOWN = 0x111
    const val RIGHT = 0x112
    const val LEFT = 0x113
    const val ESC = 27
    const val TAB = 9
    const val RETURN = 13
    const val LINEFEED = 10
    const val DELETE = 127
    const val SPACE = 32

    private fun s(label: String, code: Int, w: Float = 1f, mod: Boolean = false) =
        KeyDef(label, code, weight = w, modifier = mod, style = KeyDef.SPECIAL)
    private fun n(label: String, sym: String = "") = KeyDef(label, label[0].code, symbol = sym)

    val layout = KeyboardLayout(
        "RM 380Z",
        listOf(
            listOf(s("ESC", ESC, 1.25f), n("1", "!"), n("2", "\""), n("3", "#"), n("4", "$"), n("5", "%"), n("6", "^"), n("7", "&"),
                n("8", "*"), n("9", "("), n("0", ")"), n("-", "_"), n("=", "+"), s("DEL", DELETE, 1.25f)),
            listOf(s("TAB", TAB, 1.5f), n("Q"), n("W"), n("E"), n("R"), n("T"), n("Y"), n("U"), n("I"), n("O"), n("P"),
                n("[", "{"), n("]", "}"), s("LF", LINEFEED, 1.5f)),
            listOf(s("CTRL", CTRL, 1.75f, true), n("A"), n("S"), n("D"), n("F"), n("G"), n("H"), n("J"), n("K"), n("L"),
                n(";", ":"), n("'", "@"), s("RETURN", RETURN, 2.25f)),
            listOf(s("SHIFT", SHIFT, 2.25f, true), n("Z"), n("X"), n("C"), n("V"), n("B"), n("N"), n("M"),
                n(",", "<"), n(".", ">"), n("/", "?"), n("\\", "|"), s("SHIFT", SHIFT, 1.75f, true)),
            listOf(s("CAPS", CAPS, 1.75f), KeyDef("", SPACE, weight = 8f), s("←", LEFT), s("↑", UP), s("↓", DOWN), s("→", RIGHT)),
        ),
        theme = Themes.RM380Z,
    )
}

/** Osborne 1 and Executive: keys are the keyboard matrix position, row * 8 + bit (MAME's osborne1 rows). */
object OsborneLayout {
    const val ESC = 0
    const val TAB = 1
    const val CTRL = 2
    const val SHIFT = 4
    const val RETURN = 5
    const val UP = 16
    const val LEFT = 17
    const val SPACE = 19
    const val RIGHT = 48
    const val DOWN = 49
    const val ALPHA_LOCK = 59
    const val RESET = 64

    private fun s(label: String, code: Int, w: Float = 1f, mod: Boolean = false) =
        KeyDef(label, code, weight = w, modifier = mod, style = KeyDef.SPECIAL)
    private fun k(label: String, code: Int, sym: String = "") = KeyDef(label, code, symbol = sym)

    private fun rows(exec: Boolean) = listOf(
        listOf(s("ESC", ESC), k("1", 8, "!"), k("2", 9, "@"), k("3", 10, "#"), k("4", 11, "$"), k("5", 12, "%"), k("6", 13, "^"),
            k("7", 14, "&"), k("8", 15, "*"), k("9", 23, "("), k("0", 18, ")"), k("-", 50, "_"), k("=", 55, "+"), s("←", LEFT)),
        listOf(s("TAB", TAB, 1.5f), k("Q", 24), k("W", 25), k("E", 26), k("R", 27), k("T", 28), k("Y", 29), k("U", 30),
            k("I", 31), k("O", 22), k("P", 21), k("[", 7, "]"), k("\\", 53, "|"), s("→", RIGHT)),
        listOf(s("CTRL", CTRL, 1.75f, true), k("A", 32), k("S", 33), k("D", 34), k("F", 35), k("G", 36), k("H", 37), k("J", 38),
            k("K", 39), k("L", 54), k(";", 52, ":"), k("'", 6, "\""), s("RETURN", RETURN, 1.75f)),
        listOf(s("SHIFT", SHIFT, 2.25f, true), k("Z", 40), k("X", 41), k("C", 42), k("V", 43), k("B", 44), k("N", 45), k("M", 46),
            k(",", 47, "<"), k(".", 20, ">"), k("/", 51, "?"), s("SHIFT", SHIFT, 1.25f, true), s("↑", UP)),
        if (exec) listOf(s("ALPHA LOCK", ALPHA_LOCK, 2f), KeyDef("", SPACE, weight = 9f), s("↓", DOWN))
        else listOf(s("RESET", RESET, 1.5f), s("ALPHA LOCK", ALPHA_LOCK, 2f), KeyDef("", SPACE, weight = 7.5f), s("↓", DOWN)),
    )

    val layout = KeyboardLayout("Osborne 1", rows(false), theme = Themes.OSBORNE1)
    val execLayout = KeyboardLayout("Osborne Executive", rows(true), theme = Themes.OSBEXEC)
}

/** Kaypro II: keys are ASCII (letters as capitals) or the codes below; the keyboard sends a code per key. */
object KayproLayout {
    const val SHIFT = 0x200
    const val CTRL = 0x201
    const val CAPS = 0x202
    const val UP = 0x210
    const val DOWN = 0x211
    const val LEFT = 0x212
    const val RIGHT = 0x213
    const val ESC = 27
    const val TAB = 9
    const val BACKSPACE = 8
    const val LINEFEED = 10
    const val RETURN = 13
    const val DELETE = 127
    const val SPACE = 32

    private fun s(label: String, code: Int, w: Float = 1f, mod: Boolean = false) =
        KeyDef(label, code, weight = w, modifier = mod, style = KeyDef.SPECIAL)
    private fun n(label: String, sym: String = "") = KeyDef(label, label[0].code, symbol = sym)

    val layout = KeyboardLayout(
        "Kaypro II",
        listOf(
            listOf(s("ESC", ESC), n("1", "!"), n("2", "@"), n("3", "#"), n("4", "$"), n("5", "%"), n("6", "^"), n("7", "&"),
                n("8", "*"), n("9", "("), n("0", ")"), n("-", "_"), n("=", "+"), n("`", "~"), s("BACK SPACE", BACKSPACE, 1.5f)),
            listOf(s("TAB", TAB, 1.5f), n("Q"), n("W"), n("E"), n("R"), n("T"), n("Y"), n("U"), n("I"), n("O"), n("P"),
                n("[", "{"), n("]", "}"), s("LINE FEED", LINEFEED, 1.25f), s("DELETE", DELETE, 1.25f)),
            listOf(s("CTRL", CTRL, 1.75f, true), n("A"), n("S"), n("D"), n("F"), n("G"), n("H"), n("J"), n("K"), n("L"),
                n(";", ":"), n("'", "\""), s("RETURN", RETURN, 1.75f), n("\\", "|")),
            listOf(s("SHIFT", SHIFT, 2.25f, true), n("Z"), n("X"), n("C"), n("V"), n("B"), n("N"), n("M"),
                n(",", "<"), n(".", ">"), n("/", "?"), s("SHIFT", SHIFT, 1.75f, true), s("↑", UP)),
            listOf(s("CAPS LOCK", CAPS, 2f), KeyDef("", SPACE, weight = 8.5f), s("←", LEFT), s("↓", DOWN), s("→", RIGHT)),
        ),
        theme = Themes.KAYPRO,
    )
}

/** RM LINK 480Z: keys are the keyboard matrix position, row * 8 + bit. */
object Rm480zLayout {
    const val SHIFT = 24
    const val REPEAT = 25
    const val LINEFEED = 29
    const val DELETE = 30
    const val RETURN = 31
    const val SPACE = 32
    const val CTRL = 40
    const val CAPS = 44
    const val ESC = 47
    const val DOWN = 49
    const val RIGHT = 50
    const val UP = 51
    const val LEFT = 53
    const val F1 = 55
    const val F2 = 54
    const val F3 = 48
    const val F4 = 52

    private fun s(label: String, code: Int, w: Float = 1f, mod: Boolean = false) =
        KeyDef(label, code, weight = w, modifier = mod, style = KeyDef.SPECIAL)
    private fun f(label: String, code: Int, w: Float = 1f) = KeyDef(label, code, weight = w, style = KeyDef.FUNCTION)
    private fun k(label: String, code: Int, sym: String = "") = KeyDef(label, code, symbol = sym)

    val layout = KeyboardLayout(
        "RM LINK 480Z",
        listOf(
            listOf(s("ESC", ESC), k("1", 43, "!"), k("2", 46, "\""), k("3", 11, "#"), k("4", 14, "$"), k("5", 19, "%"), k("6", 22, "&"),
                k("7", 35, "'"), k("8", 38, "("), k("9", 3, ")"), k("0", 6, "_"), k("-", 59, "="), k("^", 62, "~"), k("\\", 27, "|"), s("DEL", DELETE)),
            listOf(s("CTRL", CTRL, 1.5f, true), k("Q", 42), k("W", 10), k("E", 15), k("R", 18), k("T", 23), k("Y", 34), k("U", 39),
                k("I", 2), k("O", 7), k("P", 58), k("@", 63, "`"), k("[", 26, "{"), s("LF", LINEFEED, 1.5f)),
            listOf(s("CAPS", CAPS, 1.75f), k("A", 45), k("S", 12), k("D", 13), k("F", 20), k("G", 21), k("H", 36), k("J", 37),
                k("K", 4), k("L", 5), k(";", 60, "+"), k(":", 61, "*"), k("]", 28, "}"), s("RETURN", RETURN, 1.25f)),
            listOf(s("SHIFT", SHIFT, 2f, true), k("Z", 41), k("X", 8), k("C", 9), k("V", 16), k("B", 17), k("N", 33), k("M", 0),
                k(",", 1, "<"), k(".", 56, ">"), k("/", 57, "?"), s("SHIFT", SHIFT, 1.5f, true), s("RPT", REPEAT, 1.5f)),
            listOf(f("F1", F1), f("F2", F2), f("F3", F3), f("F4", F4), KeyDef("", SPACE, weight = 7f),
                s("←", LEFT), s("↑", UP), s("↓", DOWN), s("→", RIGHT)),
        ),
        theme = Themes.RM480Z,
    )
}

/** RM Nimbus PC-186: keys are the keyboard's scan codes. */
object NimbusLayout {
    const val ESC = 0x01
    const val BACKSPACE = 0x0E
    const val TAB = 0x0F
    const val RETURN = 0x1C
    const val CTRL = 0x1D
    const val LSHIFT = 0x2A
    const val RSHIFT = 0x36
    const val ALT = 0x38
    const val SPACE = 0x39
    const val CAPS = 0x3A
    const val F1 = 0x3B
    const val F6 = 0x40
    const val UP = 0x48
    const val LEFT = 0x4B
    const val RIGHT = 0x4D
    const val DOWN = 0x50

    private fun s(label: String, code: Int, w: Float = 1f, mod: Boolean = false) =
        KeyDef(label, code, weight = w, modifier = mod, style = KeyDef.SPECIAL)
    private fun f(label: String, code: Int, w: Float = 1f) = KeyDef(label, code, weight = w, style = KeyDef.FUNCTION)
    private fun k(label: String, code: Int, sym: String = "") = KeyDef(label, code, symbol = sym)

    val layout = KeyboardLayout(
        "RM Nimbus",
        listOf(
            listOf(f("F1", F1), f("F2", F1 + 1), f("F3", F1 + 2), f("F4", F1 + 3), f("F5", F1 + 4),
                f("F6", F6), f("F7", F6 + 1), f("F8", F6 + 2), f("F9", F6 + 3), f("F10", F6 + 4)),
            listOf(s("ESC", ESC), k("1", 0x02, "!"), k("2", 0x03, "\""), k("3", 0x04, "£"), k("4", 0x05, "$"), k("5", 0x06, "%"), k("6", 0x07, "^"),
                k("7", 0x08, "&"), k("8", 0x09, "*"), k("9", 0x0A, "("), k("0", 0x0B, ")"), k("-", 0x0C, "_"), k("=", 0x0D, "+"), s("⌫", BACKSPACE, 1.5f)),
            listOf(s("TAB", TAB, 1.5f), k("Q", 0x10), k("W", 0x11), k("E", 0x12), k("R", 0x13), k("T", 0x14), k("Y", 0x15), k("U", 0x16),
                k("I", 0x17), k("O", 0x18), k("P", 0x19), k("[", 0x1A, "{"), k("]", 0x1B, "}"), s("ENTER", RETURN, 1.5f)),
            listOf(s("CTRL", CTRL, 1.75f, true), k("A", 0x1E), k("S", 0x1F), k("D", 0x20), k("F", 0x21), k("G", 0x22), k("H", 0x23),
                k("J", 0x24), k("K", 0x25), k("L", 0x26), k(";", 0x27, ":"), k("'", 0x28, "@"), k("#", 0x29, "~"), s("↑", UP, 1.25f)),
            listOf(s("SHIFT", LSHIFT, 1.25f, true), k("\\", 0x2B, "|"), k("Z", 0x2C), k("X", 0x2D), k("C", 0x2E), k("V", 0x2F), k("B", 0x30),
                k("N", 0x31), k("M", 0x32), k(",", 0x33, "<"), k(".", 0x34, ">"), k("/", 0x35, "?"), s("SHIFT", RSHIFT, 1.25f, true), s("↓", DOWN, 1.25f)),
            listOf(s("CAPS", CAPS, 1.5f), s("ALT", ALT, 1.5f, true), KeyDef("", SPACE, weight = 8f), s("←", LEFT), s("→", RIGHT)),
        ),
        theme = Themes.NIMBUS,
    )
}

/**
 * Apple IIGS ADB keyboard: keys send ADB key codes. Reset (top right) is 0x7F:
 * Control-Reset resets, Control-Command-Reset restarts from cold.
 */
object Apple2gsLayout {
    const val ESC = 0x35
    const val RETURN = 0x24
    const val SPACE = 0x31
    const val CTRL = 0x36
    const val COMMAND = 0x37
    const val SHIFT = 0x38
    const val CAPS = 0x39
    const val OPTION = 0x3A
    const val LEFT = 0x3B
    const val RIGHT = 0x3C
    const val DOWN = 0x3D
    const val UP = 0x3E
    const val RESET = 0x7F

    private fun s(label: String, code: Int, w: Float = 1f, mod: Boolean = false) =
        KeyDef(label, code, weight = w, modifier = mod, style = KeyDef.SPECIAL)
    private fun k(label: String, code: Int, sym: String = "") = KeyDef(label, code, symbol = sym)
    private fun kp(label: String, code: Int, w: Float = 1f) = KeyDef(label, code, weight = w)
    private val g = KeyDef.gap(0.3f)

    private fun rows(): List<List<KeyDef>> = listOf(
        listOf(s("esc", ESC), k("1", 0x12, "!"), k("2", 0x13, "@"), k("3", 0x14, "#"), k("4", 0x15, "$"),
            k("5", 0x17, "%"), k("6", 0x16, "^"), k("7", 0x1A, "&"), k("8", 0x1C, "*"), k("9", 0x19, "("),
            k("0", 0x1D, ")"), k("-", 0x1B, "_"), k("=", 0x18, "+"), s("delete", 0x33, 1.5f), g,
            s("clear", 0x47), kp("=", 0x51), kp("/", 0x4B), s("reset", RESET)),
        listOf(s("tab", 0x30, 1.5f), k("Q", 0x0C), k("W", 0x0D), k("E", 0x0E), k("R", 0x0F), k("T", 0x11),
            k("Y", 0x10), k("U", 0x20), k("I", 0x22), k("O", 0x1F), k("P", 0x23), k("[", 0x21, "{"),
            k("]", 0x1E, "}"), s("return", RETURN, 1f), g,
            kp("7", 0x59), kp("8", 0x5B), kp("9", 0x5C), kp("*", 0x43)),
        listOf(s("control", CTRL, 1.8f, true), k("A", 0x00), k("S", 0x01), k("D", 0x02), k("F", 0x03), k("G", 0x05),
            k("H", 0x04), k("J", 0x26), k("K", 0x28), k("L", 0x25), k(";", 0x29, ":"), k("'", 0x27, "\""),
            s("return", RETURN, 1.7f), g,
            kp("4", 0x56), kp("5", 0x57), kp("6", 0x58), kp("+", 0x45)),
        listOf(s("shift", SHIFT, 2.3f, true), k("Z", 0x06), k("X", 0x07), k("C", 0x08), k("V", 0x09), k("B", 0x0B),
            k("N", 0x2D), k("M", 0x2E), k(",", 0x2B, "<"), k(".", 0x2F, ">"), k("/", 0x2C, "?"),
            s("shift", SHIFT, 2.2f, true), g,
            kp("1", 0x53), kp("2", 0x54), kp("3", 0x55), kp("−", 0x4E)),
        listOf(s("caps", CAPS, 1.2f), s("option", OPTION, 1.2f, true), s("⌘", COMMAND, 1.2f, true), k("`", 0x32, "~"),
            KeyDef("", SPACE, weight = 5f), k("\\", 0x2A, "|"), s("←", LEFT), s("→", RIGHT), s("↓", DOWN), s("↑", UP), g,
            kp("0", 0x52, 1f), kp(".", 0x41), s("enter", 0x4C, 2f)),
    )

    val layout = KeyboardLayout("Apple IIGS", rows(), theme = Themes.APPLE2GS)
}

/**
 * Acorn Archimedes A3000: keys send the Archimedes key numbers (row in the high
 * nibble). The numeric keypad is left off to keep the keys a usable size.
 */
object ArchimedesLayout {
    const val ESC = 0x00
    const val F1 = 0x01
    const val PRINT = 0x0D
    const val BREAK = 0x0F
    const val BACKSPACE = 0x1E
    const val INSERT = 0x1F
    const val HOME = 0x20
    const val PAGE_UP = 0x21
    const val TAB = 0x26
    const val DELETE = 0x34
    const val COPY = 0x35
    const val PAGE_DOWN = 0x36
    const val CTRL = 0x3B
    const val RETURN = 0x47
    const val SHIFT = 0x4C
    const val RSHIFT = 0x58
    const val UP = 0x59
    const val CAPS = 0x5D
    const val ALT = 0x5E
    const val SPACE = 0x5F
    const val RALT = 0x60
    const val RCTRL = 0x61
    const val LEFT = 0x62
    const val DOWN = 0x63
    const val RIGHT = 0x64

    private fun s(label: String, code: Int, w: Float = 1f, mod: Boolean = false) =
        KeyDef(label, code, weight = w, modifier = mod, style = KeyDef.SPECIAL)
    private fun f(label: String, code: Int, w: Float = 1f) = KeyDef(label, code, weight = w, style = KeyDef.FUNCTION)
    private fun n(label: String, code: Int, sym: String = "") = KeyDef(label, code, symbol = sym)

    val layout = KeyboardLayout(
        "Acorn A3000",
        listOf(
            listOf(s("Esc", ESC, 1.5f), KeyDef.gap(0.5f), f("F1", 0x01), f("F2", 0x02), f("F3", 0x03), f("F4", 0x04), KeyDef.gap(0.5f),
                f("F5", 0x05), f("F6", 0x06), f("F7", 0x07), f("F8", 0x08), KeyDef.gap(0.5f),
                f("F9", 0x09), f("F10", 0x0A), f("F11", 0x0B), f("F12", 0x0C), KeyDef.gap(0.5f),
                s("Print", PRINT), s("Scroll", 0x0E), s("Break", BREAK)),
            listOf(n("`", 0x10, "¬"), n("1", 0x11, "!"), n("2", 0x12, "\""), n("3", 0x13, "#"), n("4", 0x14, "$"), n("5", 0x15, "%"),
                n("6", 0x16, "^"), n("7", 0x17, "&"), n("8", 0x18, "*"), n("9", 0x19, "("), n("0", 0x1A, ")"), n("-", 0x1B, "_"),
                n("=", 0x1C, "+"), n("£", 0x1D, "¤"), s("⟵", BACKSPACE, 1.25f), KeyDef.gap(0.25f),
                s("Insert", INSERT), s("Home", HOME), s("Pg Up", PAGE_UP)),
            listOf(s("Tab", TAB, 1.5f), n("Q", 0x27), n("W", 0x28), n("E", 0x29), n("R", 0x2A), n("T", 0x2B), n("Y", 0x2C), n("U", 0x2D),
                n("I", 0x2E), n("O", 0x2F), n("P", 0x30), n("[", 0x31, "{"), n("]", 0x32, "}"), n("\\", 0x33, "|"), s("Delete", DELETE, 0.75f),
                KeyDef.gap(0.25f), s("Copy", COPY), KeyDef.gap(1f), s("Pg Dn", PAGE_DOWN)),
            listOf(s("Ctrl", CTRL, 1.75f, true), n("A", 0x3C), n("S", 0x3D), n("D", 0x3E), n("F", 0x3F), n("G", 0x40), n("H", 0x41),
                n("J", 0x42), n("K", 0x43), n("L", 0x44), n(";", 0x45, ":"), n("'", 0x46, "@"), s("Return", RETURN, 2.5f),
                KeyDef.gap(1.25f), s("↑", UP), KeyDef.gap(1f)),
            listOf(s("Shift", SHIFT, 2.25f, true), n("Z", 0x4E), n("X", 0x4F), n("C", 0x50), n("V", 0x51), n("B", 0x52), n("N", 0x53),
                n("M", 0x54), n(",", 0x55, "<"), n(".", 0x56, ">"), n("/", 0x57, "?"), s("Shift", RSHIFT, 3f, true),
                KeyDef.gap(0.25f), s("←", LEFT), s("↓", DOWN), s("→", RIGHT)),
            listOf(s("Caps", CAPS, 1.75f), s("Alt", ALT, 1.25f, true), KeyDef("", SPACE, weight = 8.5f), s("Alt", RALT, 1.25f, true),
                s("Ctrl", RCTRL, 1.5f, true), KeyDef.gap(4.25f)),
        ),
        theme = Themes.ARCHIMEDES,
    )
}
