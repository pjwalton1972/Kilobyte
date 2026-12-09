# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
# Kilobyte for desktop computers: macOS, Windows and Linux.
#   cmake -S desktop -B build -DCMAKE_BUILD_TYPE=Release && cmake --build build
# -DKILOBYTE_DEV_ROMS=ON also bundles app/src/personal/assets/roms (developer
# builds only).
cmake_minimum_required(VERSION 3.22)
project(Kilobyte C CXX)
if(APPLE)
    enable_language(OBJC OBJCXX)    # the Mac's menu bar (src/macmenu.mm)
endif()
if(WIN32)
    enable_language(RC)             # the icon and manifest (windows/kilobyte.rc)
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()
option(KILOBYTE_DEV_ROMS "Bundle the developer build's extra ROMs" OFF)

set(ROOT ${CMAKE_CURRENT_SOURCE_DIR}/..)
file(STRINGS ${ROOT}/app/build.gradle.kts VERSION_LINE REGEX "versionName = ")
string(REGEX MATCH "\"([^\"]+)\"" _ "${VERSION_LINE}")
set(KILOBYTE_VERSION ${CMAKE_MATCH_1})
message(STATUS "Kilobyte ${KILOBYTE_VERSION}")

include(FetchContent)
set(SDL_SHARED OFF CACHE BOOL "" FORCE)
set(SDL_STATIC ON CACHE BOOL "" FORCE)
set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
set(SDL_EXAMPLES OFF CACHE BOOL "" FORCE)
FetchContent_Declare(SDL3 GIT_REPOSITORY https://github.com/libsdl-org/SDL.git GIT_TAG release-3.4.22 GIT_SHALLOW TRUE)
FetchContent_Declare(imgui GIT_REPOSITORY https://github.com/ocornut/imgui.git GIT_TAG v1.93.1 GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(SDL3 imgui)
if(WIN32)
    # no system zlib to find on Windows: build it in
    set(ZLIB_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
    FetchContent_Declare(zlib GIT_REPOSITORY https://github.com/madler/zlib.git GIT_TAG v1.3.1 GIT_SHALLOW TRUE)
    FetchContent_MakeAvailable(zlib)
    target_include_directories(zlibstatic PUBLIC ${zlib_SOURCE_DIR} ${zlib_BINARY_DIR})
    add_library(ZLIB::ZLIB ALIAS zlibstatic)
    add_compile_definitions(NOMINMAX WIN32_LEAN_AND_MEAN _WIN32_WINNT=0x0601)
else()
    find_package(ZLIB REQUIRED)
endif()

# The emulated machines, the same sources as the Android app.
include(${ROOT}/app/src/main/cpp/sources.cmake)
add_library(kilobyte_core STATIC ${KILOBYTE_CORE_SOURCES})
target_include_directories(kilobyte_core PUBLIC ${ROOT}/app/src/main/cpp)
target_link_libraries(kilobyte_core PUBLIC ZLIB::ZLIB)
target_compile_options(kilobyte_core PRIVATE -O2 -w)
if(WIN32)
    target_link_libraries(kilobyte_core PUBLIC ws2_32)
    # localtime_r for the emulated clocks (core/hosttime.h), in every file
    target_compile_options(kilobyte_core PRIVATE $<$<COMPILE_LANGUAGE:CXX>:-include ${ROOT}/app/src/main/cpp/core/hosttime.h>)
endif()

set(IMGUI_SOURCES
    ${imgui_SOURCE_DIR}/imgui.cpp ${imgui_SOURCE_DIR}/imgui_draw.cpp ${imgui_SOURCE_DIR}/imgui_tables.cpp
    ${imgui_SOURCE_DIR}/imgui_widgets.cpp ${imgui_SOURCE_DIR}/imgui_demo.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_sdl3.cpp ${imgui_SOURCE_DIR}/backends/imgui_impl_sdlrenderer3.cpp)

# Files that go with the app: the ROMs that may be given away, and the notices.
set(ROM_DIRS ${ROOT}/app/src/main/assets/roms)
if(KILOBYTE_DEV_ROMS AND EXISTS ${ROOT}/app/src/personal/assets/roms)
    list(APPEND ROM_DIRS ${ROOT}/app/src/personal/assets/roms)
endif()
set(RESOURCES)
foreach(d ${ROM_DIRS})
    file(GLOB f ${d}/*)
    list(APPEND ROM_FILES ${f})
endforeach()
# Disks the app makes new ones from (the Oric's Sedoric system disk).
file(GLOB DISK_FILES ${ROOT}/app/src/main/assets/disks/*)
if(KILOBYTE_DEV_ROMS)
    file(GLOB f ${ROOT}/app/src/personal/assets/disks/*)
    list(APPEND DISK_FILES ${f})
endif()
file(GLOB LICENCE_FILES ${ROOT}/app/src/main/assets/licenses/*)
set(FONT_FILES ${CMAKE_CURRENT_SOURCE_DIR}/resources/fonts/DejaVuSans.ttf ${CMAKE_CURRENT_SOURCE_DIR}/resources/fonts/DejaVu-LICENSE.txt)
list(APPEND LICENCE_FILES ${ROOT}/LICENSE)

add_executable(Kilobyte MACOSX_BUNDLE
    src/main.cpp src/detect.cpp src/harddisk.cpp src/keymap.cpp src/modem.cpp src/zipread.cpp
    ${IMGUI_SOURCES} ${ROM_FILES} ${DISK_FILES} ${LICENCE_FILES} ${FONT_FILES} macos/Kilobyte.icns)
target_include_directories(Kilobyte PRIVATE src ${imgui_SOURCE_DIR} ${imgui_SOURCE_DIR}/backends)
target_compile_definitions(Kilobyte PRIVATE KILOBYTE_VERSION="${KILOBYTE_VERSION}")
target_link_libraries(Kilobyte PRIVATE kilobyte_core SDL3::SDL3-static)

if(WIN32)
    # a window, not a console; the icon and the manifest (UTF-8 file names, DPI); one .exe with no runtime DLLs
    set_target_properties(Kilobyte PROPERTIES WIN32_EXECUTABLE TRUE)
    target_sources(Kilobyte PRIVATE windows/kilobyte.rc)
    if(MINGW)
        target_link_options(Kilobyte PRIVATE -static -static-libgcc -static-libstdc++)
    endif()
endif()

if(APPLE)
    target_sources(Kilobyte PRIVATE src/macmenu.mm)
    set_source_files_properties(src/macmenu.mm PROPERTIES COMPILE_FLAGS -fobjc-arc)
    target_link_libraries(Kilobyte PRIVATE "-framework Cocoa")
    set_source_files_properties(${ROM_FILES} PROPERTIES MACOSX_PACKAGE_LOCATION Resources/roms)
    set_source_files_properties(${LICENCE_FILES} PROPERTIES MACOSX_PACKAGE_LOCATION Resources/licenses)
    set_source_files_properties(${FONT_FILES} PROPERTIES MACOSX_PACKAGE_LOCATION Resources/fonts)
    set_source_files_properties(macos/Kilobyte.icns PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
    if(DISK_FILES)
        set_source_files_properties(${DISK_FILES} PROPERTIES MACOSX_PACKAGE_LOCATION Resources/disks)
    endif()
    set_target_properties(Kilobyte PROPERTIES
        MACOSX_BUNDLE_BUNDLE_NAME Kilobyte
        MACOSX_BUNDLE_ICON_FILE Kilobyte.icns
        MACOSX_BUNDLE_GUI_IDENTIFIER uk.kilobyteduo.desktop
        MACOSX_BUNDLE_BUNDLE_VERSION ${KILOBYTE_VERSION}
        MACOSX_BUNDLE_SHORT_VERSION_STRING ${KILOBYTE_VERSION}
        MACOSX_BUNDLE_COPYRIGHT "(c) 2026 Pete Walton. GNU GPL v3 or later."
        MACOSX_BUNDLE_INFO_PLIST ${CMAKE_CURRENT_SOURCE_DIR}/macos/Info.plist.in)
else()
    # beside the program: roms/ and licenses/
    add_custom_command(TARGET Kilobyte POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory $<TARGET_FILE_DIR:Kilobyte>/roms $<TARGET_FILE_DIR:Kilobyte>/licenses $<TARGET_FILE_DIR:Kilobyte>/fonts
        COMMAND ${CMAKE_COMMAND} -E copy ${FONT_FILES} $<TARGET_FILE_DIR:Kilobyte>/fonts
        COMMAND ${CMAKE_COMMAND} -E copy ${ROM_FILES} $<TARGET_FILE_DIR:Kilobyte>/roms
        COMMAND ${CMAKE_COMMAND} -E copy ${LICENCE_FILES} $<TARGET_FILE_DIR:Kilobyte>/licenses)
    if(DISK_FILES)
        add_custom_command(TARGET Kilobyte POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E make_directory $<TARGET_FILE_DIR:Kilobyte>/disks
            COMMAND ${CMAKE_COMMAND} -E copy ${DISK_FILES} $<TARGET_FILE_DIR:Kilobyte>/disks)
    endif()
endif()
