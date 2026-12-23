# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
cmake_minimum_required(VERSION 3.22.1)
project(kilobyteduo C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

option(KB_RETROBEEB "RetroBeeb, not Kilobyte (app/build.gradle.kts says)" OFF)
if(KB_RETROBEEB)
    add_compile_definitions(KB_RETROBEEB)
endif()
include(${CMAKE_CURRENT_LIST_DIR}/sources.cmake)

add_library(kilobyteduo SHARED
    jni_bridge.cpp
    ${KILOBYTE_CORE_SOURCES}
)


target_include_directories(kilobyteduo PRIVATE ${CMAKE_CURRENT_LIST_DIR})
target_compile_options(kilobyteduo PRIVATE -O2 -Wall)
target_link_libraries(kilobyteduo z)
# 16 KB memory pages (Android 15 devices onward; Google Play requires it):
# the library's segments aligned to 16 KB, whichever NDK builds it
target_link_options(kilobyteduo PRIVATE "-Wl,-z,max-page-size=16384")
