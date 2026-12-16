# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
# The admin page as a C++ string: cmake -DIN=page.html -DOUT=page.cpp -P embed.cmake
file(READ ${IN} PAGE)
file(WRITE ${OUT} "extern const char PANEL_HTML[];\nconst char PANEL_HTML[] = R\"PANEL(${PAGE})PANEL\";\n")
