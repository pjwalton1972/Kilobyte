// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Which app this build is: Kilobyte (every computer) or RetroBeeb (the BBC
// Micro and Acorn's other 8-bit computers, in BBC colours). Set by CMake (KILOBYTE_PRODUCT).
#pragma once

#ifdef KB_RETROBEEB
#define APP_NAME "RetroBeeb"
#define APP_ID "uk.retrobeeb.desktop"
#define APP_SITE "github.com/pjwalton1972/RetroBeeb"
#define APP_ONLY "bbc,electron,atom,acornsys"            // the families it shows
#define APP_FIRST_FAMILY "bbc"      // on the first start
#define APP_FIRST_LOOK 6            // LOOKS[6]: BBC Micro
#else
#define APP_NAME "Kilobyte"
#define APP_ID "uk.kilobyteduo.desktop"
#define APP_SITE "github.com/pjwalton1972/Kilobyte"
#define APP_ONLY ""
#define APP_FIRST_FAMILY "spectrum"
#define APP_FIRST_LOOK 0
#endif
