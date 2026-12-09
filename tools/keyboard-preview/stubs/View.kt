// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
@file:Suppress("unused", "UNUSED_PARAMETER")
package android.view

import android.content.Context

open class View(val context: Context) {
    class DisplayMetrics(val density: Float)
    class Resources(val displayMetrics: DisplayMetrics)
    val resources = Resources(DisplayMetrics(context.density))
    var width = 0; var height = 0
    var isHapticFeedbackEnabled = false
    private var mw = 0; private var mh = 0
    fun invalidate() {}
    fun requestLayout() {}
    fun performHapticFeedback(c: Int) = true
    fun postDelayed(r: Runnable, d: Long) = true
    fun postDelayed(r: () -> Unit, d: Long) = true
    protected fun setMeasuredDimension(w: Int, h: Int) { mw = w; mh = h }
    val measuredHeight get() = mh
    open fun onMeasure(widthMeasureSpec: Int, heightMeasureSpec: Int) {}
    open fun onSizeChanged(w: Int, h: Int, oldw: Int, oldh: Int) {}
    open fun onDraw(canvas: android.graphics.Canvas) {}
    open fun onTouchEvent(e: MotionEvent): Boolean = false
    fun measure(w: Int, h: Int) = onMeasure(w, h)
    fun layoutTo(w: Int, h: Int) { width = w; height = h; onSizeChanged(w, h, 0, 0) }
    object MeasureSpec { fun getSize(s: Int) = s and 0x3FFFFFFF; fun makeMeasureSpec(s: Int, m: Int) = s or m; const val EXACTLY = 0x40000000; const val UNSPECIFIED = 0; const val AT_MOST = Int.MIN_VALUE }
    companion object { fun resolveSize(size: Int, spec: Int) = if (spec and 0x40000000 != 0) spec and 0x3FFFFFFF else size }
}
object HapticFeedbackConstants { const val KEYBOARD_TAP = 3 }
class MotionEvent {
    val actionMasked = 0; val actionIndex = 0; val pointerCount = 0
    fun getX(i: Int) = 0f; fun getY(i: Int) = 0f; fun getPointerId(i: Int) = 0
    companion object { const val ACTION_DOWN = 0; const val ACTION_UP = 1; const val ACTION_MOVE = 2; const val ACTION_CANCEL = 3; const val ACTION_POINTER_DOWN = 5; const val ACTION_POINTER_UP = 6 }
}
class KeyEvent(val action: Int, val keyCode: Int) {
    fun getUnicodeChar(meta: Int = 0): Int = 0
    val unicodeChar: Int get() = 0
    // The US-keyboard label, as Android gives it for a hardware keyboard.
    val displayLabel: Char get() = when (keyCode) {
        in KEYCODE_0..KEYCODE_9 -> '0' + (keyCode - KEYCODE_0)
        in KEYCODE_A..KEYCODE_Z -> 'A' + (keyCode - KEYCODE_A)
        KEYCODE_COMMA -> ','; KEYCODE_PERIOD -> '.'; KEYCODE_MINUS -> '-'; KEYCODE_EQUALS -> '='
        KEYCODE_LEFT_BRACKET -> '['; KEYCODE_RIGHT_BRACKET -> ']'; KEYCODE_BACKSLASH -> '\\'
        KEYCODE_SEMICOLON -> ';'; KEYCODE_APOSTROPHE -> '\''; KEYCODE_SLASH -> '/'; KEYCODE_GRAVE -> '`'
        KEYCODE_SPACE -> ' '
        else -> 0.toChar()
    }
    val metaState: Int get() = 0
    val repeatCount: Int get() = 0
    fun isShiftPressed() = false
    fun isCtrlPressed() = false
    companion object {
        const val ACTION_DOWN = 0
        const val ACTION_MULTIPLE = 2
        const val ACTION_UP = 1
        const val KEYCODE_0 = 7
        const val KEYCODE_1 = 8
        const val KEYCODE_11 = 227
        const val KEYCODE_12 = 228
        const val KEYCODE_2 = 9
        const val KEYCODE_3 = 10
        const val KEYCODE_3D_MODE = 206
        const val KEYCODE_4 = 11
        const val KEYCODE_5 = 12
        const val KEYCODE_6 = 13
        const val KEYCODE_7 = 14
        const val KEYCODE_8 = 15
        const val KEYCODE_9 = 16
        const val KEYCODE_A = 29
        const val KEYCODE_ALL_APPS = 284
        const val KEYCODE_ALT_LEFT = 57
        const val KEYCODE_ALT_RIGHT = 58
        const val KEYCODE_APOSTROPHE = 75
        const val KEYCODE_APP_SWITCH = 187
        const val KEYCODE_ASSIST = 219
        const val KEYCODE_AT = 77
        const val KEYCODE_AVR_INPUT = 182
        const val KEYCODE_AVR_POWER = 181
        const val KEYCODE_B = 30
        const val KEYCODE_BACK = 4
        const val KEYCODE_BACKSLASH = 73
        const val KEYCODE_BOOKMARK = 174
        const val KEYCODE_BREAK = 121
        const val KEYCODE_BRIGHTNESS_DOWN = 220
        const val KEYCODE_BRIGHTNESS_UP = 221
        const val KEYCODE_BUTTON_1 = 188
        const val KEYCODE_BUTTON_10 = 197
        const val KEYCODE_BUTTON_11 = 198
        const val KEYCODE_BUTTON_12 = 199
        const val KEYCODE_BUTTON_13 = 200
        const val KEYCODE_BUTTON_14 = 201
        const val KEYCODE_BUTTON_15 = 202
        const val KEYCODE_BUTTON_16 = 203
        const val KEYCODE_BUTTON_2 = 189
        const val KEYCODE_BUTTON_3 = 190
        const val KEYCODE_BUTTON_4 = 191
        const val KEYCODE_BUTTON_5 = 192
        const val KEYCODE_BUTTON_6 = 193
        const val KEYCODE_BUTTON_7 = 194
        const val KEYCODE_BUTTON_8 = 195
        const val KEYCODE_BUTTON_9 = 196
        const val KEYCODE_BUTTON_A = 96
        const val KEYCODE_BUTTON_B = 97
        const val KEYCODE_BUTTON_C = 98
        const val KEYCODE_BUTTON_L1 = 102
        const val KEYCODE_BUTTON_L2 = 104
        const val KEYCODE_BUTTON_MODE = 110
        const val KEYCODE_BUTTON_R1 = 103
        const val KEYCODE_BUTTON_R2 = 105
        const val KEYCODE_BUTTON_SELECT = 109
        const val KEYCODE_BUTTON_START = 108
        const val KEYCODE_BUTTON_THUMBL = 106
        const val KEYCODE_BUTTON_THUMBR = 107
        const val KEYCODE_BUTTON_X = 99
        const val KEYCODE_BUTTON_Y = 100
        const val KEYCODE_BUTTON_Z = 101
        const val KEYCODE_C = 31
        const val KEYCODE_CALCULATOR = 210
        const val KEYCODE_CALENDAR = 208
        const val KEYCODE_CALL = 5
        const val KEYCODE_CAMERA = 27
        const val KEYCODE_CAPS_LOCK = 115
        const val KEYCODE_CAPTIONS = 175
        const val KEYCODE_CHANNEL_DOWN = 167
        const val KEYCODE_CHANNEL_UP = 166
        const val KEYCODE_CLEAR = 28
        const val KEYCODE_COMMA = 55
        const val KEYCODE_CONTACTS = 207
        const val KEYCODE_COPY = 278
        const val KEYCODE_CTRL_LEFT = 113
        const val KEYCODE_CTRL_RIGHT = 114
        const val KEYCODE_CUT = 277
        const val KEYCODE_D = 32
        const val KEYCODE_DEL = 67
        const val KEYCODE_DEMO_APP_1 = 301
        const val KEYCODE_DEMO_APP_2 = 302
        const val KEYCODE_DEMO_APP_3 = 303
        const val KEYCODE_DEMO_APP_4 = 304
        const val KEYCODE_DPAD_CENTER = 23
        const val KEYCODE_DPAD_DOWN = 20
        const val KEYCODE_DPAD_DOWN_LEFT = 269
        const val KEYCODE_DPAD_DOWN_RIGHT = 271
        const val KEYCODE_DPAD_LEFT = 21
        const val KEYCODE_DPAD_RIGHT = 22
        const val KEYCODE_DPAD_UP = 19
        const val KEYCODE_DPAD_UP_LEFT = 268
        const val KEYCODE_DPAD_UP_RIGHT = 270
        const val KEYCODE_DVR = 173
        const val KEYCODE_E = 33
        const val KEYCODE_EISU = 212
        const val KEYCODE_EMOJI_PICKER = 317
        const val KEYCODE_ENDCALL = 6
        const val KEYCODE_ENTER = 66
        const val KEYCODE_ENVELOPE = 65
        const val KEYCODE_EQUALS = 70
        const val KEYCODE_ESCAPE = 111
        const val KEYCODE_EXPLORER = 64
        const val KEYCODE_F = 34
        const val KEYCODE_F1 = 131
        const val KEYCODE_F10 = 140
        const val KEYCODE_F11 = 141
        const val KEYCODE_F12 = 142
        const val KEYCODE_F2 = 132
        const val KEYCODE_F3 = 133
        const val KEYCODE_F4 = 134
        const val KEYCODE_F5 = 135
        const val KEYCODE_F6 = 136
        const val KEYCODE_F7 = 137
        const val KEYCODE_F8 = 138
        const val KEYCODE_F9 = 139
        const val KEYCODE_FEATURED_APP_1 = 297
        const val KEYCODE_FEATURED_APP_2 = 298
        const val KEYCODE_FEATURED_APP_3 = 299
        const val KEYCODE_FEATURED_APP_4 = 300
        const val KEYCODE_FOCUS = 80
        const val KEYCODE_FORWARD = 125
        const val KEYCODE_FORWARD_DEL = 112
        const val KEYCODE_FUNCTION = 119
        const val KEYCODE_G = 35
        const val KEYCODE_GRAVE = 68
        const val KEYCODE_GUIDE = 172
        const val KEYCODE_H = 36
        const val KEYCODE_HEADSETHOOK = 79
        const val KEYCODE_HELP = 259
        const val KEYCODE_HENKAN = 214
        const val KEYCODE_HOME = 3
        const val KEYCODE_I = 37
        const val KEYCODE_INFO = 165
        const val KEYCODE_INSERT = 124
        const val KEYCODE_J = 38
        const val KEYCODE_K = 39
        const val KEYCODE_KANA = 218
        const val KEYCODE_KATAKANA_HIRAGANA = 215
        const val KEYCODE_KEYBOARD_BACKLIGHT_DOWN = 305
        const val KEYCODE_KEYBOARD_BACKLIGHT_TOGGLE = 307
        const val KEYCODE_KEYBOARD_BACKLIGHT_UP = 306
        const val KEYCODE_L = 40
        const val KEYCODE_LANGUAGE_SWITCH = 204
        const val KEYCODE_LAST_CHANNEL = 229
        const val KEYCODE_LEFT_BRACKET = 71
        const val KEYCODE_M = 41
        const val KEYCODE_MACRO_1 = 313
        const val KEYCODE_MACRO_2 = 314
        const val KEYCODE_MACRO_3 = 315
        const val KEYCODE_MACRO_4 = 316
        const val KEYCODE_MANNER_MODE = 205
        const val KEYCODE_MEDIA_AUDIO_TRACK = 222
        const val KEYCODE_MEDIA_CLOSE = 128
        const val KEYCODE_MEDIA_EJECT = 129
        const val KEYCODE_MEDIA_FAST_FORWARD = 90
        const val KEYCODE_MEDIA_NEXT = 87
        const val KEYCODE_MEDIA_PAUSE = 127
        const val KEYCODE_MEDIA_PLAY = 126
        const val KEYCODE_MEDIA_PLAY_PAUSE = 85
        const val KEYCODE_MEDIA_PREVIOUS = 88
        const val KEYCODE_MEDIA_RECORD = 130
        const val KEYCODE_MEDIA_REWIND = 89
        const val KEYCODE_MEDIA_SKIP_BACKWARD = 273
        const val KEYCODE_MEDIA_SKIP_FORWARD = 272
        const val KEYCODE_MEDIA_STEP_BACKWARD = 275
        const val KEYCODE_MEDIA_STEP_FORWARD = 274
        const val KEYCODE_MEDIA_STOP = 86
        const val KEYCODE_MEDIA_TOP_MENU = 226
        const val KEYCODE_MENU = 82
        const val KEYCODE_META_LEFT = 117
        const val KEYCODE_META_RIGHT = 118
        const val KEYCODE_MINUS = 69
        const val KEYCODE_MOVE_END = 123
        const val KEYCODE_MOVE_HOME = 122
        const val KEYCODE_MUHENKAN = 213
        const val KEYCODE_MUSIC = 209
        const val KEYCODE_MUTE = 91
        const val KEYCODE_N = 42
        const val KEYCODE_NAVIGATE_IN = 262
        const val KEYCODE_NAVIGATE_NEXT = 261
        const val KEYCODE_NAVIGATE_OUT = 263
        const val KEYCODE_NAVIGATE_PREVIOUS = 260
        const val KEYCODE_NOTIFICATION = 83
        const val KEYCODE_NUM = 78
        const val KEYCODE_NUMPAD_0 = 144
        const val KEYCODE_NUMPAD_1 = 145
        const val KEYCODE_NUMPAD_2 = 146
        const val KEYCODE_NUMPAD_3 = 147
        const val KEYCODE_NUMPAD_4 = 148
        const val KEYCODE_NUMPAD_5 = 149
        const val KEYCODE_NUMPAD_6 = 150
        const val KEYCODE_NUMPAD_7 = 151
        const val KEYCODE_NUMPAD_8 = 152
        const val KEYCODE_NUMPAD_9 = 153
        const val KEYCODE_NUMPAD_ADD = 157
        const val KEYCODE_NUMPAD_COMMA = 159
        const val KEYCODE_NUMPAD_DIVIDE = 154
        const val KEYCODE_NUMPAD_DOT = 158
        const val KEYCODE_NUMPAD_ENTER = 160
        const val KEYCODE_NUMPAD_EQUALS = 161
        const val KEYCODE_NUMPAD_LEFT_PAREN = 162
        const val KEYCODE_NUMPAD_MULTIPLY = 155
        const val KEYCODE_NUMPAD_RIGHT_PAREN = 163
        const val KEYCODE_NUMPAD_SUBTRACT = 156
        const val KEYCODE_NUM_LOCK = 143
        const val KEYCODE_O = 43
        const val KEYCODE_P = 44
        const val KEYCODE_PAGE_DOWN = 93
        const val KEYCODE_PAGE_UP = 92
        const val KEYCODE_PAIRING = 225
        const val KEYCODE_PASTE = 279
        const val KEYCODE_PERIOD = 56
        const val KEYCODE_PICTSYMBOLS = 94
        const val KEYCODE_PLUS = 81
        const val KEYCODE_POUND = 18
        const val KEYCODE_POWER = 26
        const val KEYCODE_PROFILE_SWITCH = 288
        const val KEYCODE_PROG_BLUE = 186
        const val KEYCODE_PROG_GREEN = 184
        const val KEYCODE_PROG_RED = 183
        const val KEYCODE_PROG_YELLOW = 185
        const val KEYCODE_Q = 45
        const val KEYCODE_R = 46
        const val KEYCODE_RECENT_APPS = 312
        const val KEYCODE_REFRESH = 285
        const val KEYCODE_RIGHT_BRACKET = 72
        const val KEYCODE_RO = 217
        const val KEYCODE_S = 47
        const val KEYCODE_SCREENSHOT = 318
        const val KEYCODE_SCROLL_LOCK = 116
        const val KEYCODE_SEARCH = 84
        const val KEYCODE_SEMICOLON = 74
        const val KEYCODE_SETTINGS = 176
        const val KEYCODE_SHIFT_LEFT = 59
        const val KEYCODE_SHIFT_RIGHT = 60
        const val KEYCODE_SLASH = 76
        const val KEYCODE_SLEEP = 223
        const val KEYCODE_SOFT_LEFT = 1
        const val KEYCODE_SOFT_RIGHT = 2
        const val KEYCODE_SOFT_SLEEP = 276
        const val KEYCODE_SPACE = 62
        const val KEYCODE_STAR = 17
        const val KEYCODE_STB_INPUT = 180
        const val KEYCODE_STB_POWER = 179
        const val KEYCODE_STEM_1 = 265
        const val KEYCODE_STEM_2 = 266
        const val KEYCODE_STEM_3 = 267
        const val KEYCODE_STEM_PRIMARY = 264
        const val KEYCODE_STYLUS_BUTTON_PRIMARY = 308
        const val KEYCODE_STYLUS_BUTTON_SECONDARY = 309
        const val KEYCODE_STYLUS_BUTTON_TAIL = 311
        const val KEYCODE_STYLUS_BUTTON_TERTIARY = 310
        const val KEYCODE_SWITCH_CHARSET = 95
        const val KEYCODE_SYM = 63
        const val KEYCODE_SYSRQ = 120
        const val KEYCODE_SYSTEM_NAVIGATION_DOWN = 281
        const val KEYCODE_SYSTEM_NAVIGATION_LEFT = 282
        const val KEYCODE_SYSTEM_NAVIGATION_RIGHT = 283
        const val KEYCODE_SYSTEM_NAVIGATION_UP = 280
        const val KEYCODE_T = 48
        const val KEYCODE_TAB = 61
        const val KEYCODE_THUMBS_DOWN = 287
        const val KEYCODE_THUMBS_UP = 286
        const val KEYCODE_TV = 170
        const val KEYCODE_TV_ANTENNA_CABLE = 242
        const val KEYCODE_TV_AUDIO_DESCRIPTION = 252
        const val KEYCODE_TV_AUDIO_DESCRIPTION_MIX_DOWN = 254
        const val KEYCODE_TV_AUDIO_DESCRIPTION_MIX_UP = 253
        const val KEYCODE_TV_CONTENTS_MENU = 256
        const val KEYCODE_TV_DATA_SERVICE = 230
        const val KEYCODE_TV_INPUT = 178
        const val KEYCODE_TV_INPUT_COMPONENT_1 = 249
        const val KEYCODE_TV_INPUT_COMPONENT_2 = 250
        const val KEYCODE_TV_INPUT_COMPOSITE_1 = 247
        const val KEYCODE_TV_INPUT_COMPOSITE_2 = 248
        const val KEYCODE_TV_INPUT_HDMI_1 = 243
        const val KEYCODE_TV_INPUT_HDMI_2 = 244
        const val KEYCODE_TV_INPUT_HDMI_3 = 245
        const val KEYCODE_TV_INPUT_HDMI_4 = 246
        const val KEYCODE_TV_INPUT_VGA_1 = 251
        const val KEYCODE_TV_MEDIA_CONTEXT_MENU = 257
        const val KEYCODE_TV_NETWORK = 241
        const val KEYCODE_TV_NUMBER_ENTRY = 234
        const val KEYCODE_TV_POWER = 177
        const val KEYCODE_TV_RADIO_SERVICE = 232
        const val KEYCODE_TV_SATELLITE = 237
        const val KEYCODE_TV_SATELLITE_BS = 238
        const val KEYCODE_TV_SATELLITE_CS = 239
        const val KEYCODE_TV_SATELLITE_SERVICE = 240
        const val KEYCODE_TV_TELETEXT = 233
        const val KEYCODE_TV_TERRESTRIAL_ANALOG = 235
        const val KEYCODE_TV_TERRESTRIAL_DIGITAL = 236
        const val KEYCODE_TV_TIMER_PROGRAMMING = 258
        const val KEYCODE_TV_ZOOM_MODE = 255
        const val KEYCODE_U = 49
        const val KEYCODE_UNKNOWN = 0
        const val KEYCODE_V = 50
        const val KEYCODE_VIDEO_APP_1 = 289
        const val KEYCODE_VIDEO_APP_2 = 290
        const val KEYCODE_VIDEO_APP_3 = 291
        const val KEYCODE_VIDEO_APP_4 = 292
        const val KEYCODE_VIDEO_APP_5 = 293
        const val KEYCODE_VIDEO_APP_6 = 294
        const val KEYCODE_VIDEO_APP_7 = 295
        const val KEYCODE_VIDEO_APP_8 = 296
        const val KEYCODE_VOICE_ASSIST = 231
        const val KEYCODE_VOLUME_DOWN = 25
        const val KEYCODE_VOLUME_MUTE = 164
        const val KEYCODE_VOLUME_UP = 24
        const val KEYCODE_W = 51
        const val KEYCODE_WAKEUP = 224
        const val KEYCODE_WINDOW = 171
        const val KEYCODE_X = 52
        const val KEYCODE_Y = 53
        const val KEYCODE_YEN = 216
        const val KEYCODE_Z = 54
        const val KEYCODE_ZENKAKU_HANKAKU = 211
        const val KEYCODE_ZOOM_IN = 168
        const val KEYCODE_ZOOM_OUT = 169
        const val META_ALT_LEFT_ON = 16
        const val META_ALT_MASK = 50
        const val META_ALT_ON = 2
        const val META_ALT_RIGHT_ON = 32
        const val META_CAPS_LOCK_ON = 1048576
        const val META_CTRL_LEFT_ON = 8192
        const val META_CTRL_MASK = 28672
        const val META_CTRL_ON = 4096
        const val META_CTRL_RIGHT_ON = 16384
        const val META_FUNCTION_ON = 8
        const val META_META_LEFT_ON = 131072
        const val META_META_MASK = 458752
        const val META_META_ON = 65536
        const val META_META_RIGHT_ON = 262144
        const val META_NUM_LOCK_ON = 2097152
        const val META_SCROLL_LOCK_ON = 4194304
        const val META_SHIFT_LEFT_ON = 64
        const val META_SHIFT_MASK = 193
        const val META_SHIFT_ON = 1
        const val META_SHIFT_RIGHT_ON = 128
        const val META_SYM_ON = 4
    }
}
