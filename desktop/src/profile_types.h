// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// The shapes of the generated machine tables (gen/profiles_gen.h).
#pragma once

struct GenModel { int id; const char* name; const char* description; };
// A host key (Android key code) on one model: the machine key codes it presses.
struct GenKey { int model; int androidKey; int count; int codes[4]; };
// A key-based joystick interface: for each direction/fire bit (right, left,
// down, up, fire), the keys it presses. No keys at all: the machine's own port.
struct GenJoyBit { int count; int codes[3]; };
struct GenJoy { const char* label; GenJoyBit bits[5]; };
// On-screen keyboard (from KeyboardLayout.kt): keys in row order.
struct GenKeyDef {
    int row;                    // -1 ends the list
    const char* label;
    int code;                   // machine key code; <= -1000 is a gap
    const char* keyword;
    const char* symbol;
    float weight;
    bool modifier;              // latching shift-type key
    int shift;                  // extra key held with code, or -1
    int style;                  // 0 normal, 1 special, 2 function
};
struct GenTheme {
    unsigned caseColor, key, label, special, specialLabel, function, functionLabel, keyword, symbol;
    const char* brand; unsigned brandColor; const char* brandAccent; unsigned brandAccentColor;
    bool cornerSymbols;
};
struct GenLayout {
    const char* name;
    const GenKeyDef* keys;
    int rows;
    const float* rowHeights;    // 0-terminated; empty = all 1
    bool extendedMode, aligned;
    GenTheme theme;
};
// Typing a character (code 32-126, 10 = Return, 9 = Tab): keys pressed in
// order and released together, then a pause of `gap` frames.
struct GenTypeKey { int model; int ch; int gap; int count; int codes[4]; };
struct GenModelLayout { int model; const GenLayout* compact; const GenLayout* full; };

// A controller button (A, B, X, Y, L1, R1, L2, R2, L3, R3, Start, Select): "fire",
// "menu", "save", "load", "ff", "mouseL/R/M", "mouse", "kbd", "layout", "tape",
// "none", or "key:N" (a machine key code).
struct GenKeyName { int code; const char* name; };
struct GenProfile {
    const char* family;
    int nativeId;
    const char* familyName;
    const char* const* roms;        // nullptr-terminated, joined in this order
    const GenModel* models;         // name == nullptr ends
    const char* const* fileTypes;   // nullptr-terminated
    const GenKey* keys;             // androidKey == -1 ends
    const GenJoy* joysticks;        // label == nullptr ends
    const GenModelLayout* layouts;  // compact == nullptr && model == 0 ends
    const GenTypeKey* typing;       // ch == -1 ends
    bool hasMouse, stickMouseByDefault, hasTvStandard;
    const char* const* padDefaults;  // 12, in the button order above
    const GenKeyName* keyNames;     // code == -1 ends
};
struct GenMakerEntry { const char* family; int model; };
struct GenMaker { const char* name; const char* lineup; const GenMakerEntry* machines; };
