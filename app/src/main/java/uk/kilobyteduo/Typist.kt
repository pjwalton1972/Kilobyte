// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
package uk.kilobyteduo

/**
 * Types text into the emulated computer by pressing its keys, one character at a
 * time, as a person would: the shift key down a frame before the key, the key
 * held for a few frames, then a pause (longer after RETURN, while BASIC takes
 * the line in). Which key gives which character comes from the machine's
 * on-screen keyboard, so it works the same way on every computer.
 */
class Typist private constructor(private val steps: ArrayDeque<Step>) {
    /** Keys for one character, pressed in order (shift first) and released together. */
    class Step(val keys: IntArray, val gap: Int)

    private var current: Step? = null
    private var frame = 0

    val done: Boolean get() = current == null && steps.isEmpty()
    val remaining: Int get() = steps.size + if (current != null) 1 else 0

    /** Called once before each emulated frame, with the emulator locked. */
    fun step(setKey: (Int, Boolean) -> Unit) {
        val s = current ?: steps.removeFirstOrNull()?.also { current = it; frame = 0 } ?: return
        val hold = s.keys.size + HOLD
        when {
            frame < s.keys.size -> setKey(s.keys[frame], true)
            frame == hold -> for (k in s.keys.reversed()) setKey(k, false)
            frame >= hold + s.gap -> { current = null; return }
        }
        frame++
    }

    /** Let go of anything still held (when typing is cancelled). */
    fun cancel(setKey: (Int, Boolean) -> Unit) {
        current?.let { for (k in it.keys) setKey(k, false) }
        current = null
        steps.clear()
    }

    companion object {
        private const val HOLD = 2
        private const val GAP = 2
        private const val LINE_GAP = 10

        /** Computers whose unshifted letter keys type lower case. */
        private val LOWERCASE = setOf("pc", "pc486", "pentium", "atarist", "mac", "imac", "amiga", "archimedes", "apple2gs", "lisa", "apricot",
            "victor9k", "plexus", "triplex", "m20", "c900", "rainbow", "ql", "msx", "cpc", "ti99", "max80", "spectrum")

        /**
         * Plan how to type [text] on [profile]'s keyboard. Characters the keyboard
         * has no key for are left out (their count comes back as the second value).
         */
        fun plan(text: String, profile: MachineProfile, model: Int): Pair<Typist?, Int> {
            val layouts = listOfNotNull(profile.layoutFor(model), profile.classicLayoutFor(model))
            val keys = layouts.flatMap { it.allKeys }.filter { it.label.isNotEmpty() || it.weight >= 3f }
            fun up(k: KeyDef) = k.label.uppercase().replace('\n', ' ')
            val shift = keys.firstOrNull { k -> val l = up(k); k.modifier && "SHIFT" in l && "LOCK" !in l && "SYMB" !in l }
                ?: keys.firstOrNull { k -> val l = up(k); "SHIFT" in l && "LOCK" !in l && "SYMB" !in l }
            val sinclair = layouts.first().theme.cornerSymbols || profile.family == "spectrum" || profile.family == "zx81"
            val symShift = if (sinclair) keys.firstOrNull { "SYMB" in up(it) } ?: shift else shift
            val lower = profile.family in LOWERCASE
            // The function key that gives the characters printed on key fronts (the TI-99's FCTN).
            val fn = keys.firstOrNull { up(it) == "FCTN" || up(it) == "FUNC" }

            fun press(k: KeyDef, extra: KeyDef? = null): IntArray {
                val out = ArrayList<Int>(3)
                if (extra != null) out += extra.code
                if (k.shift >= 0 && k.shift != extra?.code) out += k.shift
                out += k.code
                return out.toIntArray()
            }
            val enter = keys.firstOrNull { val l = up(it); l == "RETURN" || l == "ENTER" || l == "NEW LINE" || l == "↵" || l == "⏎" }
                ?: keys.firstOrNull { val l = up(it); "RETURN" in l || "ENTER" in l || "NEW LINE" in l }
            val space = keys.firstOrNull { up(it) == "SPACE" || up(it).startsWith("SPACE ") }
                ?: keys.filter { it.label.isEmpty() }.maxByOrNull { it.weight }
            val tab = keys.firstOrNull { up(it) == "TAB" || up(it) == "TABULATE" || up(it) == "⇥" }

            val cache = HashMap<Char, IntArray?>()
            fun keysFor(c: Char): IntArray? = cache.getOrPut(c) {
                when (c) {
                    '\n' -> return@getOrPut enter?.let { press(it) }
                    ' ' -> return@getOrPut space?.let { press(it) }
                    '\t' -> return@getOrPut tab?.let { press(it) }
                }
                if (c.isLetter() && c.code < 128) {
                    val k = keys.firstOrNull { it.label.length == 1 && it.label[0].uppercaseChar() == c.uppercaseChar() }
                        ?: return@getOrPut null
                    return@getOrPut if (lower && c.isUpperCase() && shift != null) press(k, shift) else press(k)
                }
                val s = c.toString()
                keys.firstOrNull { it.label == s }?.let { return@getOrPut press(it) }
                // the +3's CP/M: SYMBOL SHIFT with the letters these are printed under (+3 BASIC ignores them)
                if (profile.family == "spectrum" && model == 3) "[Y]U{F}G\\D|S~A".chunked(2).firstOrNull { it[0] == c }?.let { p ->
                    val k = keys.firstOrNull { it.label == p.substring(1) }
                    if (k != null && symShift != null) return@getOrPut press(k, symShift)
                }
                if (c == '0') keys.firstOrNull { it.label == "Ø" }?.let { return@getOrPut press(it) }
                keys.firstOrNull { it.symbol == s }?.let { k -> return@getOrPut symShift?.let { press(k, it) } }
                // the British M20's £ is every other M20's #
                if (c == '#' && profile.family == "m20") keys.firstOrNull { it.symbol == "£" }?.let { k -> return@getOrPut symShift?.let { press(k, it) } }
                // A single character on the key front, with the function key.
                if (fn != null) keys.firstOrNull { it.keyword == s }?.let { return@getOrPut press(it, fn) }
                null
            }

            val steps = ArrayDeque<Step>()
            var missing = 0
            val clean = text.replace("\r\n", "\n").replace('\r', '\n')
            for (c in clean) {
                val k = keysFor(c)
                if (k == null) { missing++; continue }
                steps += Step(k, if (c == '\n') LINE_GAP else GAP)
            }
            return Pair(if (steps.isEmpty()) null else Typist(steps), missing)
        }
    }
}
