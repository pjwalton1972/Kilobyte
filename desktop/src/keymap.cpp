// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "keymap.h"

int androidKeyFor(SDL_Keycode k, SDL_Scancode sc) {
    if (k >= SDLK_A && k <= SDLK_Z) return 29 + int(k - SDLK_A);
    if (k >= SDLK_0 && k <= SDLK_9) return 7 + int(k - SDLK_0);
    if (k >= SDLK_F1 && k <= SDLK_F12) return 131 + int(k - SDLK_F1);
    if (sc >= SDL_SCANCODE_KP_1 && sc <= SDL_SCANCODE_KP_9) return 145 + int(sc - SDL_SCANCODE_KP_1);
    switch (sc) {
        case SDL_SCANCODE_KP_0: return 144;
        case SDL_SCANCODE_KP_DIVIDE: return 154;
        case SDL_SCANCODE_KP_MULTIPLY: return 155;
        case SDL_SCANCODE_KP_MINUS: return 156;
        case SDL_SCANCODE_KP_PLUS: return 157;
        case SDL_SCANCODE_KP_PERIOD: return 158;
        case SDL_SCANCODE_KP_ENTER: return 160;
        case SDL_SCANCODE_KP_EQUALS: return 161;
        default: break;
    }
    switch (k) {
        case SDLK_SPACE: return 62;
        case SDLK_RETURN: return 66;
        case SDLK_BACKSPACE: return 67;
        case SDLK_DELETE: return 112;
        case SDLK_TAB: return 61;
        case SDLK_ESCAPE: return 111;
        case SDLK_LSHIFT: return 59;
        case SDLK_RSHIFT: return 60;
        case SDLK_LCTRL: return 113;
        case SDLK_RCTRL: return 114;
        case SDLK_LALT: return 57;
        case SDLK_RALT: return 58;
        case SDLK_LGUI: return 117;
        case SDLK_RGUI: return 118;
        case SDLK_CAPSLOCK: return 115;
        case SDLK_UP: return 19;
        case SDLK_DOWN: return 20;
        case SDLK_LEFT: return 21;
        case SDLK_RIGHT: return 22;
        case SDLK_COMMA: return 55;
        case SDLK_PERIOD: return 56;
        case SDLK_MINUS: return 69;
        case SDLK_EQUALS: return 70;
        case SDLK_LEFTBRACKET: return 71;
        case SDLK_RIGHTBRACKET: return 72;
        case SDLK_BACKSLASH: return 73;
        case SDLK_SEMICOLON: return 74;
        case SDLK_APOSTROPHE: return 75;
        case SDLK_SLASH: return 76;
        case SDLK_GRAVE: return 68;
        case SDLK_INSERT: return 124;
        case SDLK_HOME: return 122;
        case SDLK_END: return 123;
        case SDLK_PAGEUP: return 92;
        case SDLK_PAGEDOWN: return 93;
        case SDLK_PAUSE: return 121;
        case SDLK_SCROLLLOCK: return 116;
        case SDLK_NUMLOCKCLEAR: return 143;
        case SDLK_PRINTSCREEN: return 120;
        default: return -1;
    }
}
