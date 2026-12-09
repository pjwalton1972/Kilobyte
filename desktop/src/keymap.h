// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#pragma once
#include <SDL3/SDL.h>

// The Android key code for a host key, so the generated per-computer tables
// (made from the Android app's physicalKey) can be used; -1 if none.
int androidKeyFor(SDL_Keycode key, SDL_Scancode sc);
